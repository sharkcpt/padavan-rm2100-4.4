/*
 * ml-qosd v2: JA3 Fingerprint + Sliding-Window Dynamic Traffic Reclassifier
 * Built for MT7621 / Padavan 4.4 (MIPS32, low RAM/CPU footprint).
 *
 * Uses NFQUEUE (libnetfilter_queue) to:
 *  1) Parse TLS ClientHello packets and compute canonical JA3 MD5 fingerprints
 *     to distinguish encrypted proxies/tunnels, browsers, games, and bulk tools.
 *  2) Track per-flow sliding-window traffic features (8 x 500ms buckets:
 *     PPS, BPS, packet-size distribution, up/down asymmetry) to dynamically
 *     reclassify long-lived encrypted connections when they morph between
 *     gaming/interactive and bulk download/upload.
 *  3) Return packet mark via nfq_set_verdict2() -> iptables CONNMARK -> tc HTB.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <arpa/inet.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>
#include <netinet/udp.h>
#include <linux/netfilter.h>
#include <libnetfilter_queue/libnetfilter_queue.h>

#define FLOW_BUCKETS     4096
#define FLOW_MASK        (FLOW_BUCKETS - 1)
#define WIN_SLOTS        8
#define WIN_SLOT_MS      500
#define FLOW_IDLE_SEC    45

/* Traffic classes mapped to packet marks / tc HTB classids */
#define CLASS_UNSET       0
#define CLASS_GAME        1   /* mark 0x10 - Highest priority */
#define CLASS_INTERACTIVE 2   /* mark 0x20 - High priority (web/ssh/dns/voip) */
#define CLASS_VIDEO       3   /* mark 0x30 - Medium priority (streaming) */
#define CLASS_BULK        4   /* mark 0x40 - Lowest priority (bulk/P2P/proxy DL) */

static const uint32_t class_marks[5] = { 0x20, 0x10, 0x20, 0x30, 0x40 };

struct win_slot {
	uint32_t pkts;
	uint32_t bytes;
	uint32_t small_pkts; /* < 220 bytes */
	uint32_t large_pkts; /* >= 1100 bytes */
	uint32_t up_pkts;
	uint32_t down_pkts;
};

struct flow_entry {
	uint8_t  in_use;
	uint8_t  proto;
	uint8_t  cur_class;
	uint8_t  ja3_class;
	uint32_t ip_a;
	uint32_t ip_b;
	uint16_t port_a;
	uint16_t port_b;
	uint64_t last_ms;
	uint64_t slot_ms;
	uint8_t  slot_idx;
	uint8_t  bulk_streak;
	uint8_t  game_streak;
	uint8_t  ja3_parsed;
	uint32_t total_pkts;
	char     ja3_md5[33];
	struct win_slot win[WIN_SLOTS];
};

static struct flow_entry flows[FLOW_BUCKETS];
static volatile sig_atomic_t g_running = 1;
static uint64_t g_total_pkts = 0;
static uint64_t g_ja3_hits = 0;
static uint64_t g_reclass_cnt = 0;
static uint32_t g_class_cnt[5];
static int g_queue_num = 10;
static int g_ja3_enable = 1;
static int g_win_enable = 1;
static uint32_t g_lan_net = 0;
static uint32_t g_lan_mask = 0;

/* Compact built-in MD5 for JA3 hashing (zero external OpenSSL link overhead) */
struct md5_ctx {
	uint32_t state[4];
	uint32_t count[2];
	uint8_t  buf[64];
};

static const uint32_t md5_k[64] = {
	0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
	0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
	0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
	0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
	0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
	0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
	0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
	0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391
};
static const uint8_t md5_s[64] = {
	7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
	5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
	4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
	6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
};

static inline uint32_t rotl32(uint32_t x, uint8_t n) { return (x << n) | (x >> (32 - n)); }

static void md5_transform(uint32_t st[4], const uint8_t blk[64])
{
	uint32_t m[16], a = st[0], b = st[1], c = st[2], d = st[3], f, g;
	int i;
	for (i = 0; i < 16; i++)
		m[i] = (uint32_t)blk[i*4] | ((uint32_t)blk[i*4+1] << 8) |
		       ((uint32_t)blk[i*4+2] << 16) | ((uint32_t)blk[i*4+3] << 24);
	for (i = 0; i < 64; i++) {
		if (i < 16) { f = (b & c) | ((~b) & d); g = i; }
		else if (i < 32) { f = (d & b) | ((~d) & c); g = (5*i + 1) & 15; }
		else if (i < 48) { f = b ^ c ^ d; g = (3*i + 5) & 15; }
		else { f = c ^ (b | (~d)); g = (7*i) & 15; }
		f = f + a + md5_k[i] + m[g];
		a = d; d = c; c = b;
		b = b + rotl32(f, md5_s[i]);
	}
	st[0] += a; st[1] += b; st[2] += c; st[3] += d;
}

static void md5_hex(const uint8_t *data, size_t len, char out[33])
{
	struct md5_ctx ctx;
	uint8_t digest[16], pad[64];
	uint64_t bits = (uint64_t)len * 8;
	size_t idx = 0, i;

	ctx.state[0] = 0x67452301; ctx.state[1] = 0xefcdab89;
	ctx.state[2] = 0x98badcfe; ctx.state[3] = 0x10325476;

	while (len >= 64) {
		md5_transform(ctx.state, data);
		data += 64;
		len -= 64;
	}
	memset(pad, 0, sizeof(pad));
	memcpy(pad, data, len);
	pad[len] = 0x80;
	if (len >= 56) {
		md5_transform(ctx.state, pad);
		memset(pad, 0, sizeof(pad));
	}
	for (i = 0; i < 8; i++)
		pad[56 + i] = (uint8_t)((bits >> (i * 8)) & 0xff);
	md5_transform(ctx.state, pad);
	for (i = 0; i < 4; i++) {
		digest[idx++] = (uint8_t)(ctx.state[i] & 0xff);
		digest[idx++] = (uint8_t)((ctx.state[i] >> 8) & 0xff);
		digest[idx++] = (uint8_t)((ctx.state[i] >> 16) & 0xff);
		digest[idx++] = (uint8_t)((ctx.state[i] >> 24) & 0xff);
	}
	for (i = 0; i < 16; i++)
		sprintf(out + i * 2, "%02x", digest[i]);
	out[32] = '\0';
}

/* Built-in JA3 fingerprint rules for common encrypted proxies, downloaders & browsers */
struct ja3_rule {
	const char *hash;
	uint8_t     cls;
	const char *tag;
};

static const struct ja3_rule builtin_ja3[] = {
	/* Go crypto/tls (v2ray / xray / sing-box / clash / trojan-go) -> start interactive, let sliding window reclassify */
	{ "473cd7cb9faa642487833865d516e578", CLASS_INTERACTIVE, "go-tls-proxy" },
	{ "c12f54a3f91dc7bafd92cb59fe009a35", CLASS_INTERACTIVE, "go-tls-1.3" },
	{ "b32309a26951912be7dba376398abc3b", CLASS_INTERACTIVE, "chrome-utls" },
	{ "773906b0efdefa24a7f2b8eb6985bf37", CLASS_INTERACTIVE, "safari-utls" },
	{ "cd08e31494f9531f560d64c695473da9", CLASS_INTERACTIVE, "curl-openssl" },
	{ "3b5074b1b5d032e5620f69f9f700ff0e", CLASS_BULK,        "aria2-curl-dl" },
	{ "e7d705a3286e19ea42f587b344ee6865", CLASS_BULK,        "python-dl" },
	{ NULL, 0, NULL }
};

static inline int is_grease(uint16_t v)
{
	return ((v & 0x0f0f) == 0x0a0a) && ((v >> 8) == (v & 0xff));
}

static uint64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

/* Parse TLS ClientHello and compute JA3 MD5 string */
static int extract_ja3(const uint8_t *p, int len, char md5_out[33])
{
	char ja3[1024];
	int pos = 0, off = 0, first, ext_end;
	uint16_t tls_ver, cs_len, ext_len;
	char curves[256] = "", fmts[64] = "";

	if (len < 48 || p[0] != 0x16 || p[5] != 0x01)
		return 0;

	tls_ver = ((uint16_t)p[9] << 8) | p[10];
	off = 11 + 32; /* skip random */
	if (off >= len) return 0;
	off += 1 + p[off]; /* skip session_id */
	if (off + 2 > len) return 0;

	cs_len = ((uint16_t)p[off] << 8) | p[off + 1];
	off += 2;
	if (off + cs_len > len) return 0;

	pos += snprintf(ja3 + pos, sizeof(ja3) - pos, "%u,", tls_ver);
	first = 1;
	for (int i = 0; i + 1 < cs_len && pos < (int)sizeof(ja3) - 16; i += 2) {
		uint16_t cs = ((uint16_t)p[off + i] << 8) | p[off + i + 1];
		if (is_grease(cs)) continue;
		pos += snprintf(ja3 + pos, sizeof(ja3) - pos, "%s%u", first ? "" : "-", cs);
		first = 0;
	}
	off += cs_len;
	if (off >= len) return 0;
	off += 1 + p[off]; /* compression methods */

	pos += snprintf(ja3 + pos, sizeof(ja3) - pos, ",");
	if (off + 2 <= len) {
		ext_len = ((uint16_t)p[off] << 8) | p[off + 1];
		off += 2;
		ext_end = off + ext_len;
		if (ext_end > len) ext_end = len;

		first = 1;
		while (off + 4 <= ext_end && pos < (int)sizeof(ja3) - 16) {
			uint16_t et = ((uint16_t)p[off] << 8) | p[off + 1];
			uint16_t el = ((uint16_t)p[off + 2] << 8) | p[off + 3];
			off += 4;
			if (off + el > ext_end) break;
			if (!is_grease(et)) {
				pos += snprintf(ja3 + pos, sizeof(ja3) - pos, "%s%u", first ? "" : "-", et);
				first = 0;
			}
			if (et == 10 && el >= 2) { /* supported_groups */
				uint16_t gl = ((uint16_t)p[off] << 8) | p[off + 1];
				int cpos = 0, cf = 1;
				for (int j = 2; j + 1 < el && j < 2 + gl && cpos < (int)sizeof(curves) - 8; j += 2) {
					uint16_t g = ((uint16_t)p[off + j] << 8) | p[off + j + 1];
					if (is_grease(g)) continue;
					cpos += snprintf(curves + cpos, sizeof(curves) - cpos, "%s%u", cf ? "" : "-", g);
					cf = 0;
				}
			} else if (et == 11 && el >= 1) { /* ec_point_formats */
				uint8_t fl = p[off];
				int fpos = 0, ff = 1;
				for (int j = 1; j < el && j <= fl && fpos < (int)sizeof(fmts) - 8; j++) {
					fpos += snprintf(fmts + fpos, sizeof(fmts) - fpos, "%s%u", ff ? "" : "-", p[off + j]);
					ff = 0;
				}
			}
			off += el;
		}
	}
	pos += snprintf(ja3 + pos, sizeof(ja3) - pos, ",%s,%s", curves, fmts);
	md5_hex((const uint8_t *)ja3, (size_t)pos, md5_out);
	return 1;
}

static uint8_t lookup_ja3_class(const char *md5)
{
	for (int i = 0; builtin_ja3[i].hash; i++) {
		if (strcmp(builtin_ja3[i].hash, md5) == 0)
			return builtin_ja3[i].cls;
	}
	return CLASS_INTERACTIVE;
}

static uint32_t flow_hash(uint32_t a, uint32_t b, uint16_t pa, uint16_t pb, uint8_t proto)
{
	uint32_t h = a ^ (b * 2654435761U) ^ ((uint32_t)pa << 16) ^ pb ^ ((uint32_t)proto << 24);
	h ^= h >> 16;
	h *= 0x85ebca6bU;
	h ^= h >> 13;
	return h & FLOW_MASK;
}

static struct flow_entry *get_flow(uint32_t src, uint32_t dst, uint16_t sp, uint16_t dp,
				   uint8_t proto, uint64_t tms, int *is_up)
{
	uint32_t a, b;
	uint16_t pa, pb;
	if (src < dst || (src == dst && sp <= dp)) {
		a = src; b = dst; pa = sp; pb = dp;
	} else {
		a = dst; b = src; pa = dp; pb = sp;
	}
	if (g_lan_mask && ((src & g_lan_mask) == g_lan_net))
		*is_up = 1;
	else
		*is_up = 0;

	uint32_t idx = flow_hash(a, b, pa, pb, proto);
	struct flow_entry *fe = &flows[idx];

	if (fe->in_use && fe->ip_a == a && fe->ip_b == b &&
	    fe->port_a == pa && fe->port_b == pb && fe->proto == proto &&
	    (tms - fe->last_ms) < (FLOW_IDLE_SEC * 1000ULL)) {
		return fe;
	}

	memset(fe, 0, sizeof(*fe));
	fe->in_use = 1;
	fe->proto = proto;
	fe->ip_a = a; fe->ip_b = b;
	fe->port_a = pa; fe->port_b = pb;
	fe->last_ms = tms;
	fe->slot_ms = tms;
	fe->cur_class = CLASS_INTERACTIVE;

	/* Fast initial hint for well-known interactive/DNS/SSH ports */
	if (dp == 53 || sp == 53 || dp == 22 || sp == 22 || dp == 123 || sp == 123)
		fe->cur_class = CLASS_GAME;
	else if (proto == IPPROTO_UDP && (dp == 3478 || sp == 3478 || dp == 4500 || sp == 4500))
		fe->cur_class = CLASS_GAME;

	return fe;
}

static void reclassify_sliding_window(struct flow_entry *fe)
{
	uint32_t tot_pkts = 0, tot_bytes = 0, small = 0, large = 0, up = 0, down = 0;
	for (int i = 0; i < WIN_SLOTS; i++) {
		tot_pkts  += fe->win[i].pkts;
		tot_bytes += fe->win[i].bytes;
		small     += fe->win[i].small_pkts;
		large     += fe->win[i].large_pkts;
		up        += fe->win[i].up_pkts;
		down      += fe->win[i].down_pkts;
	}
	if (tot_pkts < 8)
		return;

	/* Window spans WIN_SLOTS * WIN_SLOT_MS = 4.0 seconds */
	uint32_t bps = tot_bytes / 4;          /* bytes/sec */
	uint32_t pps = tot_pkts / 4;           /* pkts/sec */
	uint32_t avg_sz = tot_bytes / tot_pkts;
	uint32_t small_pct = (small * 100) / tot_pkts;
	uint32_t large_pct = (large * 100) / tot_pkts;
	uint8_t  new_cls = fe->cur_class;

	/* Rule 1: Bulk download/upload (catches encrypted proxies morphing into bulk downloads!) */
	if ((bps > 1200000 && large_pct >= 65) || (bps > 2500000)) {
		if (fe->bulk_streak < 10) fe->bulk_streak++;
		fe->game_streak = 0;
		if (fe->bulk_streak >= 2)
			new_cls = CLASS_BULK;
	}
	/* Rule 2: Gaming / real-time voice (steady small packets, bidirectional, low bandwidth) */
	else if (avg_sz <= 320 && small_pct >= 65 && pps >= 5 && pps <= 220 && bps < 260000 &&
		 up > 0 && down > 0) {
		if (fe->game_streak < 10) fe->game_streak++;
		fe->bulk_streak = 0;
		if (fe->game_streak >= 2)
			new_cls = CLASS_GAME;
	}
	/* Rule 3: Video streaming (moderate steady download, medium-large packets) */
	else if (bps >= 250000 && bps <= 1200000 && large_pct >= 50) {
		fe->bulk_streak = 0;
		fe->game_streak = 0;
		new_cls = CLASS_VIDEO;
	}
	/* Rule 4: Otherwise interactive / browsing / JA3 default */
	else {
		if (fe->bulk_streak > 0) fe->bulk_streak--;
		if (fe->game_streak > 0) fe->game_streak--;
		if (fe->bulk_streak == 0 && fe->game_streak == 0)
			new_cls = fe->ja3_class ? fe->ja3_class : CLASS_INTERACTIVE;
	}

	if (new_cls != fe->cur_class) {
		fe->cur_class = new_cls;
		g_reclass_cnt++;
	}
}

static void write_status(void)
{
	uint32_t active = 0;
	uint64_t tms = now_ms();
	memset(g_class_cnt, 0, sizeof(g_class_cnt));
	for (int i = 0; i < FLOW_BUCKETS; i++) {
		if (flows[i].in_use && (tms - flows[i].last_ms) < (FLOW_IDLE_SEC * 1000ULL)) {
			active++;
			if (flows[i].cur_class <= 4)
				g_class_cnt[flows[i].cur_class]++;
		}
	}
	FILE *fp = fopen("/tmp/aiguard_mlqosd.status.tmp", "w");
	if (!fp) return;
	fprintf(fp,
		"running=1\n"
		"queue=%d\n"
		"total_pkts=%llu\n"
		"active_flows=%u\n"
		"ja3_hits=%llu\n"
		"reclassifications=%llu\n"
		"class_game=%u\n"
		"class_interactive=%u\n"
		"class_video=%u\n"
		"class_bulk=%u\n",
		g_queue_num,
		(unsigned long long)g_total_pkts,
		active,
		(unsigned long long)g_ja3_hits,
		(unsigned long long)g_reclass_cnt,
		g_class_cnt[CLASS_GAME],
		g_class_cnt[CLASS_INTERACTIVE],
		g_class_cnt[CLASS_VIDEO],
		g_class_cnt[CLASS_BULK]);
	fclose(fp);
	rename("/tmp/aiguard_mlqosd.status.tmp", "/tmp/aiguard_mlqosd.status");
}

static int nfq_cb(struct nfq_q_handle *qh, struct nfgenmsg *nfmsg,
		  struct nfq_data *nfa, void *data)
{
	(void)nfmsg; (void)data;
	struct nfqnl_msg_packet_hdr *ph = nfq_get_msg_packet_hdr(nfa);
	uint32_t id = ph ? ntohl(ph->packet_id) : 0;
	unsigned char *pkt = NULL;
	int len = nfq_get_payload(nfa, &pkt);
	uint32_t mark = class_marks[CLASS_INTERACTIVE];

	g_total_pkts++;

	if (len >= (int)sizeof(struct iphdr) && pkt && (pkt[0] >> 4) == 4) {
		struct iphdr *iph = (struct iphdr *)pkt;
		int ihl = iph->ihl * 4;
		if (ihl >= 20 && ihl <= len) {
			uint16_t sp = 0, dp = 0;
			int payload_off = ihl;
			if (iph->protocol == IPPROTO_TCP && ihl + 20 <= len) {
				struct tcphdr *th = (struct tcphdr *)(pkt + ihl);
				sp = ntohs(th->source);
				dp = ntohs(th->dest);
				payload_off = ihl + th->doff * 4;
			} else if (iph->protocol == IPPROTO_UDP && ihl + 8 <= len) {
				struct udphdr *uh = (struct udphdr *)(pkt + ihl);
				sp = ntohs(uh->source);
				dp = ntohs(uh->dest);
				payload_off = ihl + 8;
			}

			uint64_t tms = now_ms();
			int is_up = 0;
			struct flow_entry *fe = get_flow(ntohl(iph->saddr), ntohl(iph->daddr),
							 sp, dp, iph->protocol, tms, &is_up);
			fe->last_ms = tms;
			fe->total_pkts++;

			/* Rotate sliding window buckets */
			if (g_win_enable && tms >= fe->slot_ms + WIN_SLOT_MS) {
				uint64_t steps = (tms - fe->slot_ms) / WIN_SLOT_MS;
				if (steps >= WIN_SLOTS) {
					memset(fe->win, 0, sizeof(fe->win));
					fe->slot_idx = 0;
				} else {
					for (uint64_t s = 0; s < steps; s++) {
						fe->slot_idx = (fe->slot_idx + 1) % WIN_SLOTS;
						memset(&fe->win[fe->slot_idx], 0, sizeof(struct win_slot));
					}
				}
				fe->slot_ms = tms;
				reclassify_sliding_window(fe);
			}

			struct win_slot *ws = &fe->win[fe->slot_idx];
			ws->pkts++;
			ws->bytes += (uint32_t)len;
			if (len < 220) ws->small_pkts++;
			else if (len >= 1100) ws->large_pkts++;
			if (is_up) ws->up_pkts++;
			else ws->down_pkts++;

			/* Extract JA3 fingerprint from TLS ClientHello on TCP */
			if (g_ja3_enable && iph->protocol == IPPROTO_TCP &&
			    !fe->ja3_parsed && payload_off < len && fe->total_pkts <= 8) {
				if (extract_ja3(pkt + payload_off, len - payload_off, fe->ja3_md5)) {
					fe->ja3_parsed = 1;
					fe->ja3_class = lookup_ja3_class(fe->ja3_md5);
					fe->cur_class = fe->ja3_class;
					g_ja3_hits++;
				}
			}

			if (g_win_enable && (fe->total_pkts & 31) == 0)
				reclassify_sliding_window(fe);

			mark = class_marks[fe->cur_class <= 4 ? fe->cur_class : CLASS_INTERACTIVE];
		}
	}

	return nfq_set_verdict2(qh, id, NF_ACCEPT, mark, 0, NULL);
}

static void on_sig(int sig) { (void)sig; g_running = 0; }

int main(int argc, char **argv)
{
	int opt, fd;
	struct nfq_handle *h;
	struct nfq_q_handle *qh;
	static char buf[8192] __attribute__((aligned(8)));
	time_t last_stat = 0;

	while ((opt = getopt(argc, argv, "q:l:m:j:w:")) != -1) {
		switch (opt) {
		case 'q': g_queue_num = atoi(optarg); break;
		case 'l': g_lan_net = ntohl(inet_addr(optarg)); break;
		case 'm': g_lan_mask = ntohl(inet_addr(optarg)); break;
		case 'j': g_ja3_enable = atoi(optarg); break;
		case 'w': g_win_enable = atoi(optarg); break;
		}
	}
	g_lan_net &= g_lan_mask;

	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);

	h = nfq_open();
	if (!h) { perror("nfq_open"); return 1; }
	nfq_unbind_pf(h, AF_INET);
	if (nfq_bind_pf(h, AF_INET) < 0) { perror("nfq_bind_pf"); nfq_close(h); return 1; }

	qh = nfq_create_queue(h, g_queue_num, &nfq_cb, NULL);
	if (!qh) { perror("nfq_create_queue"); nfq_close(h); return 1; }
	if (nfq_set_mode(qh, NFQNL_COPY_PACKET, 512) < 0) {
		perror("nfq_set_mode");
		nfq_destroy_queue(qh);
		nfq_close(h);
		return 1;
	}
	nfq_set_queue_maxlen(qh, 1024);

	fd = nfq_fd(h);
	struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	write_status();
	while (g_running) {
		int rv = recv(fd, buf, sizeof(buf), 0);
		if (rv > 0) {
			nfq_handle_packet(h, buf, rv);
		}
		time_t now = time(NULL);
		if (now - last_stat >= 3) {
			write_status();
			last_stat = now;
		}
	}

	nfq_destroy_queue(qh);
	nfq_close(h);
	unlink("/tmp/aiguard_mlqosd.status");
	return 0;
}
