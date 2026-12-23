/*
 * ping-guard: Kalman Filter + CUSUM Closed-Loop Latency Protection Daemon
 * Built for MT7621 / Padavan 4.4.
 *
 * Continuously probes WAN RTT via raw ICMP Echo (zero fork overhead),
 * estimates clean baseline latency with a 1D Kalman Filter, detects
 * bufferbloat latency spikes in milliseconds via CUSUM (Cumulative Sum),
 * and immediately clamps tc HTB bulk download/upload ceilings while
 * allowing full line speed (e.g. 70+ MB/s) when latency is clean.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>

static volatile sig_atomic_t g_running = 1;

static void on_sig(int sig) { (void)sig; g_running = 0; }

static double now_ms_f(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static uint16_t icmp_cksum(const void *buf, int len)
{
	const uint16_t *p = (const uint16_t *)buf;
	uint32_t sum = 0;
	while (len > 1) { sum += *p++; len -= 2; }
	if (len == 1) sum += *(const uint8_t *)p;
	sum = (sum >> 16) + (sum & 0xffff);
	sum += (sum >> 16);
	return (uint16_t)(~sum);
}

static double icmp_probe(int sock, const char *target_ip, uint16_t id, uint16_t seq, int timeout_ms)
{
	struct sockaddr_in dst;
	uint8_t pkt[64];
	uint8_t rbuf[512];
	struct icmphdr *ih = (struct icmphdr *)pkt;

	memset(&dst, 0, sizeof(dst));
	dst.sin_family = AF_INET;
	if (inet_pton(AF_INET, target_ip, &dst.sin_addr) != 1)
		return -1.0;

	memset(pkt, 0, sizeof(pkt));
	ih->type = ICMP_ECHO;
	ih->code = 0;
	ih->un.echo.id = htons(id);
	ih->un.echo.sequence = htons(seq);
	ih->checksum = icmp_cksum(pkt, sizeof(pkt));

	struct timeval tv;
	tv.tv_sec = timeout_ms / 1000;
	tv.tv_usec = (timeout_ms % 1000) * 1000;
	setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	double t0 = now_ms_f();
	if (sendto(sock, pkt, sizeof(pkt), 0, (struct sockaddr *)&dst, sizeof(dst)) < 0)
		return -1.0;

	while (now_ms_f() - t0 < (double)timeout_ms) {
		struct sockaddr_in from;
		socklen_t flen = sizeof(from);
		int n = recvfrom(sock, rbuf, sizeof(rbuf), 0, (struct sockaddr *)&from, &flen);
		if (n <= 0)
			return -1.0;
		double t1 = now_ms_f();
		if (n >= (int)(sizeof(struct iphdr) + sizeof(struct icmphdr))) {
			struct iphdr *ip = (struct iphdr *)rbuf;
			int ihl = ip->ihl * 4;
			if (ihl + (int)sizeof(struct icmphdr) <= n) {
				struct icmphdr *rh = (struct icmphdr *)(rbuf + ihl);
				if (rh->type == ICMP_ECHOREPLY &&
				    ntohs(rh->un.echo.id) == id &&
				    ntohs(rh->un.echo.sequence) == seq) {
					return t1 - t0;
				}
			}
		}
	}
	return -1.0;
}

static void apply_bulk_ceil(const char *wan_if, const char *ifb_if,
			    int ul_kbps, int dl_kbps)
{
	char cmd[256];
	if (wan_if && wan_if[0] && ul_kbps >= 500) {
		snprintf(cmd, sizeof(cmd),
			 "tc class change dev %s parent 1:1 classid 1:40 htb rate %dkbit ceil %dkbit prio 4 2>/dev/null",
			 wan_if, ul_kbps / 4 > 256 ? ul_kbps / 4 : 256, ul_kbps);
		if (system(cmd) != 0) { /* ignore if qdisc not yet attached */ }
	}
	if (ifb_if && ifb_if[0] && dl_kbps >= 1000) {
		snprintf(cmd, sizeof(cmd),
			 "tc class change dev %s parent 1:1 classid 1:40 htb rate %dkbit ceil %dkbit prio 4 2>/dev/null",
			 ifb_if, dl_kbps / 4 > 512 ? dl_kbps / 4 : 512, dl_kbps);
		if (system(cmd) != 0) { /* ignore */ }
	}
}

int main(int argc, char **argv)
{
	const char *targets[3] = { "223.5.5.5", "119.29.29.29", "223.6.6.6" };
	char custom_target[64] = "";
	char wan_if[32] = "eth3";
	char ifb_if[32] = "ifb0";
	int max_dl_mbps = 600;   /* ~75 MB/s default */
	int max_ul_mbps = 100;
	double spike_thresh_ms = 12.0;  /* CUSUM trigger threshold (ms above baseline) */
	double cusum_drift_ms  = 3.0;   /* Allowance slack k */
	double cusum_h_ms      = 15.0;  /* Decision threshold H */
	int interval_ms = 250;
	int opt;

	while ((opt = getopt(argc, argv, "t:w:i:d:u:s:p:")) != -1) {
		switch (opt) {
		case 't': strncpy(custom_target, optarg, sizeof(custom_target) - 1); break;
		case 'w': strncpy(wan_if, optarg, sizeof(wan_if) - 1); break;
		case 'i': strncpy(ifb_if, optarg, sizeof(ifb_if) - 1); break;
		case 'd': max_dl_mbps = atoi(optarg); break;
		case 'u': max_ul_mbps = atoi(optarg); break;
		case 's': spike_thresh_ms = atof(optarg); cusum_h_ms = spike_thresh_ms * 1.25; break;
		case 'p': interval_ms = atoi(optarg); break;
		}
	}
	if (max_dl_mbps < 10) max_dl_mbps = 10;
	if (max_ul_mbps < 5)  max_ul_mbps = 5;
	if (interval_ms < 100) interval_ms = 100;

	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);

	int sock = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
	if (sock < 0) { perror("socket(ICMP)"); return 1; }

	/* 1D Kalman Filter state */
	double kf_x = 0.0;      /* estimated clean RTT baseline */
	double kf_p = 10.0;     /* estimate variance */
	double kf_q = 0.05;     /* process noise */
	double kf_r = 4.0;      /* measurement noise */
	double min_rtt = 9999.0;
	int    kf_init = 0;

	/* CUSUM detector state */
	double cusum_pos = 0.0;
	int    clean_streak = 0;
	int    throttled = 0;
	uint32_t throttle_events = 0;

	int max_dl_kbps = max_dl_mbps * 1000;
	int max_ul_kbps = max_ul_mbps * 1000;
	int cur_dl_kbps = max_dl_kbps;
	int cur_ul_kbps = max_ul_kbps;
	int min_dl_kbps = max_dl_kbps / 6;
	int min_ul_kbps = max_ul_kbps / 6;

	uint16_t pid_id = (uint16_t)(getpid() & 0xffff);
	uint16_t seq = 1;
	int active_tidx = 0;
	int consec_fail = 0;
	int warmup = 0;
	time_t last_stat = 0;

	while (g_running) {
		/* Pin one stable target to keep Kalman/CUSUM baseline consistent; failover only on consecutive timeouts */
		const char *tgt = custom_target[0] ? custom_target : targets[active_tidx % 3];

		double rtt = icmp_probe(sock, tgt, pid_id, seq++, 400);
		if (rtt > 0.0 && rtt < 500.0) {
			consec_fail = 0;
			if (!kf_init) {
				kf_x = rtt;
				min_rtt = rtt;
				kf_p = 10.0;
				kf_init = 1;
				warmup = 1;
			} else if (warmup < 4) {
				if (rtt < min_rtt) min_rtt = rtt;
				double p_pred = kf_p + kf_q;
				double k_gain = p_pred / (p_pred + kf_r);
				kf_x = kf_x + k_gain * (rtt - kf_x);
				kf_p = (1.0 - k_gain) * p_pred;
				cusum_pos = 0.0;
				warmup++;
			} else {
				if (rtt < min_rtt)
					min_rtt = rtt;
				else
					min_rtt = min_rtt * 0.9995 + rtt * 0.0005; /* very slow drift */

				/* Innovation relative to clean Kalman baseline */
				double delta = rtt - kf_x;

				/* Upper CUSUM accumulation */
				cusum_pos += (delta - cusum_drift_ms);
				if (cusum_pos < 0.0)
					cusum_pos = 0.0;

				/* Only update Kalman baseline strongly when NOT in spike/congestion */
				double q_eff = (delta > spike_thresh_ms) ? (kf_q * 0.05) : kf_q;
				double r_eff = (delta > spike_thresh_ms) ? (kf_r * 25.0) : kf_r;
				double p_pred = kf_p + q_eff;
				double k_gain = p_pred / (p_pred + r_eff);
				kf_x = kf_x + k_gain * (rtt - kf_x);
				kf_p = (1.0 - k_gain) * p_pred;

				/* Closed-loop congestion reaction */
				if (cusum_pos >= cusum_h_ms || delta >= spike_thresh_ms * 1.5) {
					/* Multiplicative decrease: instantaneously clamp background download */
					int new_dl = (int)(cur_dl_kbps * 0.55);
					int new_ul = (int)(cur_ul_kbps * 0.65);
					if (new_dl < min_dl_kbps) new_dl = min_dl_kbps;
					if (new_ul < min_ul_kbps) new_ul = min_ul_kbps;
					if (new_dl != cur_dl_kbps || new_ul != cur_ul_kbps) {
						cur_dl_kbps = new_dl;
						cur_ul_kbps = new_ul;
						apply_bulk_ceil(wan_if, ifb_if, cur_ul_kbps, cur_dl_kbps);
					}
					if (!throttled) throttle_events++;
					throttled = 1;
					clean_streak = 0;
					cusum_pos *= 0.5; /* damp after action to track persistent bloat */
				} else if (cusum_pos <= 0.5 && delta < cusum_drift_ms) {
					clean_streak++;
					/* Smooth AIMD recovery back to full line speed */
					if (throttled && clean_streak >= 6) {
						int step_dl = max_dl_kbps / 12;
						int step_ul = max_ul_kbps / 12;
						cur_dl_kbps += step_dl;
						cur_ul_kbps += step_ul;
						if (cur_dl_kbps >= max_dl_kbps) {
							cur_dl_kbps = max_dl_kbps;
							throttled = 0;
						}
						if (cur_ul_kbps >= max_ul_kbps)
							cur_ul_kbps = max_ul_kbps;
						apply_bulk_ceil(wan_if, ifb_if, cur_ul_kbps, cur_dl_kbps);
						clean_streak = 0;
					}
				}
			}

			time_t now = time(NULL);
			if (now - last_stat >= 2) {
				FILE *fp = fopen("/tmp/aiguard_pingguard.status.tmp", "w");
				if (fp) {
					fprintf(fp,
						"running=1\n"
						"target=%s\n"
						"rtt_ms=%.2f\n"
						"kalman_ms=%.2f\n"
						"min_rtt_ms=%.2f\n"
						"cusum=%.2f\n"
						"state=%s\n"
						"dl_ceil_mbps=%.1f\n"
						"ul_ceil_mbps=%.1f\n"
						"throttle_events=%u\n",
						tgt, rtt, kf_x, min_rtt, cusum_pos,
						throttled ? "THROTTLED" : "FULL_SPEED",
						cur_dl_kbps / 1000.0,
						cur_ul_kbps / 1000.0,
						throttle_events);
					fclose(fp);
					rename("/tmp/aiguard_pingguard.status.tmp", "/tmp/aiguard_pingguard.status");
				}
				last_stat = now;
			}
		} else {
			consec_fail++;
			if (!custom_target[0] && consec_fail >= 4) {
				active_tidx = (active_tidx + 1) % 3;
				consec_fail = 0;
				kf_init = 0;
				warmup = 0;
				cusum_pos = 0.0;
				clean_streak = 0;
			}
		}

		usleep((useconds_t)interval_ms * 1000U);
	}

	/* Restore full ceiling on exit */
	apply_bulk_ceil(wan_if, ifb_if, max_ul_kbps, max_dl_kbps);
	close(sock);
	unlink("/tmp/aiguard_pingguard.status");
	return 0;
}
