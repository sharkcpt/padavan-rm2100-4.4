/*
 * wifi-ai-guard v2: Spectral Overlap Matrix + Contextual Thompson Sampling
 * Built for MT7615 DBDC (ra0 = 2.4G, rax0 = 5G) on Padavan 4.4.
 *
 * Solves evening-peak Wi-Fi interference without blind trial-and-error hopping:
 *  1) Triggers MT7615 SiteSurvey and computes exact spectral overlap
 *     interference energy across all candidate channels:
 *       - 2.4GHz (Ch 1..11 US): 802.11 partial-overlap kernel [1.0, 0.72, 0.45, 0.22, 0.08]
 *       - 5GHz   (US non-DFS 36,40,44,48,149,153,157,161): 80MHz bonded block overlap
 *  2) Maintains 4 time-of-day contexts (Morning, Afternoon, Evening Peak, Late Night)
 *     with persistent Beta(alpha, beta) posteriors per (band, context, channel).
 *  3) Uses Contextual Thompson Sampling (Gamma-derived Beta sampling) combined
 *     with live spectral overlap penalty to jump directly to the cleanest channel,
 *     enforcing hysteresis to prevent flapping.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <math.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

#define SIOCGIWFREQ_WEXT 0x8B05

struct wext_freq {
	int32_t m;
	int16_t e;
	uint8_t i;
	uint8_t flags;
};

struct wext_iwreq {
	char ifr_name[16];
	union {
		struct wext_freq freq;
		char pad[16];
	} u;
};

#define NUM_CTX      4
#define CH2G_COUNT   11
#define CH5G_COUNT   8
#define PRIOR_FILE   "/etc/storage/wifi_ai_priors.dat"

static const int ch2g_list[CH2G_COUNT] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const int ch5g_list[CH5G_COUNT] = { 36, 40, 44, 48, 149, 153, 157, 161 };

/* 2.4GHz IEEE 802.11n/20MHz spectral overlap interference kernel by |delta_ch| */
static const double overlap_2g[5] = { 1.00, 0.72, 0.45, 0.22, 0.08 };

struct arm_prior {
	double alpha;
	double beta;
};

struct prior_db {
	uint32_t magic;
	struct arm_prior band2g[NUM_CTX][CH2G_COUNT];
	struct arm_prior band5g[NUM_CTX][CH5G_COUNT];
};

static struct prior_db g_db;
static volatile sig_atomic_t g_running = 1;
static int g_cur_2g = 6, g_cur_5g = 149;
static int g_switches_2g = 0, g_switches_5g = 0;

static void on_sig(int sig) { (void)sig; g_running = 0; }

/* Uniform (0,1) RNG */
static double urand(void)
{
	return ((double)rand() + 1.0) / ((double)RAND_MAX + 2.0);
}

/* Standard normal via Box-Muller */
static double rand_normal(void)
{
	double u1 = urand(), u2 = urand();
	return sqrt(-2.0 * log(u1)) * cos(6.283185307179586 * u2);
}

/* Marsaglia-Tsang Gamma(shape, 1) sampler for exact Beta Thompson sampling */
static double rand_gamma(double shape)
{
	if (shape < 1.0)
		return rand_gamma(shape + 1.0) * pow(urand(), 1.0 / shape);
	double d = shape - 1.0 / 3.0;
	double c = 1.0 / sqrt(9.0 * d);
	for (;;) {
		double x, v, u;
		do {
			x = rand_normal();
			v = 1.0 + c * x;
		} while (v <= 0.0);
		v = v * v * v;
		u = urand();
		if (u < 1.0 - 0.0331 * x * x * x * x)
			return d * v;
		if (log(u) < 0.5 * x * x + d * (1.0 - v + log(v)))
			return d * v;
	}
}

static double sample_beta(double a, double b)
{
	double x = rand_gamma(a > 0.1 ? a : 0.1);
	double y = rand_gamma(b > 0.1 ? b : 0.1);
	return x / (x + y);
}

static int get_time_context(void)
{
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	int h = tm ? tm->tm_hour : 20;
	if (h >= 6 && h < 12)  return 0; /* Morning */
	if (h >= 12 && h < 18) return 1; /* Afternoon */
	if (h >= 18 && h < 23) return 2; /* Evening Peak */
	return 3;                        /* Late Night */
}

static const char *ctx_name(int c)
{
	static const char *names[NUM_CTX] = { "Morning(06-12)", "Daytime(12-18)", "EveningPeak(18-23)", "LateNight(23-06)" };
	return names[c & 3];
}

static void init_or_load_priors(void)
{
	FILE *fp = fopen(PRIOR_FILE, "rb");
	if (fp) {
		if (fread(&g_db, sizeof(g_db), 1, fp) == 1 && g_db.magic == 0x57414932U) {
			fclose(fp);
			return;
		}
		fclose(fp);
	}
	memset(&g_db, 0, sizeof(g_db));
	g_db.magic = 0x57414932U;
	for (int c = 0; c < NUM_CTX; c++) {
		for (int i = 0; i < CH2G_COUNT; i++) {
			/* Slight prior boost for non-overlapping 1/6/11 on 2.4G */
			int ch = ch2g_list[i];
			g_db.band2g[c][i].alpha = (ch == 1 || ch == 6 || ch == 11) ? 2.5 : 1.5;
			g_db.band2g[c][i].beta  = 1.5;
		}
		for (int i = 0; i < CH5G_COUNT; i++) {
			g_db.band5g[c][i].alpha = 2.0;
			g_db.band5g[c][i].beta  = 1.5;
		}
	}
}

static void save_priors(void)
{
	FILE *fp = fopen(PRIOR_FILE ".tmp", "wb");
	if (!fp) return;
	fwrite(&g_db, sizeof(g_db), 1, fp);
	fclose(fp);
	rename(PRIOR_FILE ".tmp", PRIOR_FILE);
}

struct ap_entry {
	int ch;
	int rssi; /* -100 .. -20 dBm */
	int is_40m;
};

static int scan_mt7615(const char *ifname, struct ap_entry *aps, int max_aps)
{
	char cmd[128], line[512];
	int cnt = 0;

	snprintf(cmd, sizeof(cmd), "iwpriv %s set SiteSurvey=1 2>/dev/null", ifname);
	if (system(cmd) != 0)
		return 0;
	sleep(2);

	snprintf(cmd, sizeof(cmd), "iwpriv %s get_site_survey 2>/dev/null", ifname);
	FILE *pp = popen(cmd, "r");
	if (!pp) return 0;

	while (fgets(line, sizeof(line), pp) && cnt < max_aps) {
		int ch = 0, sig = 0;
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (*p < '0' || *p > '9') continue;
		ch = atoi(p);
		if (ch <= 0 || ch > 177) continue;

		/* MT7615 get_site_survey includes signal % or dBm; locate percentage/RSSI token */
		char *tok, *save = NULL;
		int col = 0, rssi = -80, is40 = 0;
		char copy[512];
		strncpy(copy, line, sizeof(copy) - 1);
		copy[sizeof(copy) - 1] = '\0';
		if (strstr(copy, "40M") || strstr(copy, "80M") || strstr(copy, "ABOVE") || strstr(copy, "BELOW"))
			is40 = 1;
		for (tok = strtok_r(copy, " \t\r\n", &save); tok; tok = strtok_r(NULL, " \t\r\n", &save)) {
			col++;
			/* Heuristic: find signal column (0..100 or negative dBm) after BSSID */
			if (col >= 4) {
				char *endp = NULL;
				long v = strtol(tok, &endp, 10);
				if (endp && *endp == '\0') {
					if (v < -10 && v >= -100) {
						rssi = (int)v;
						break;
					} else if (v >= 0 && v <= 100 && col >= 5) {
						sig = (int)v;
						rssi = -100 + (sig * 60) / 100;
						break;
					}
				}
			}
		}
		aps[cnt].ch = ch;
		aps[cnt].rssi = rssi;
		aps[cnt].is_40m = is40;
		cnt++;
	}
	pclose(pp);
	return cnt;
}

static int get_current_channel(const char *ifname, int fallback)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return fallback;

	struct wext_iwreq wrq;
	memset(&wrq, 0, sizeof(wrq));
	strncpy(wrq.ifr_name, ifname, sizeof(wrq.ifr_name) - 1);

	int ch = fallback;
	if (ioctl(fd, SIOCGIWFREQ_WEXT, &wrq) == 0) {
		double freq = (double)wrq.u.freq.m * pow(10.0, (double)wrq.u.freq.e);
		if (freq >= 1.0 && freq < 1000.0) {
			int v = (int)(freq + 0.5);
			if (v > 0 && v <= 200)
				ch = v;
		} else if (freq >= 1000.0) {
			double mhz = (freq >= 1e6) ? (freq / 1e6) : (freq / 1e3);
			if (mhz >= 2410.0 && mhz <= 2475.0)
				ch = (int)((mhz - 2407.0) / 5.0 + 0.5);
			else if (mhz >= 2480.0 && mhz <= 2488.0)
				ch = 14;
			else if (mhz >= 5000.0 && mhz <= 5900.0)
				ch = (int)((mhz - 5000.0) / 5.0 + 0.5);
		}
	}
	close(fd);
	return ch;
}

/* Detect 160 MHz (VHT_BW=2) in MT7615 profile so 5G stays in Ch 36..48 (never 149..161) */
static int is_5g_160mhz_enabled(void)
{
	static const char *paths[] = {
		"/etc/Wireless/iNIC/iNIC_ap.dat",
		"/etc/Wireless/RT2860/RT2860AP.dat",
		NULL
	};
	char line[256];
	for (int i = 0; paths[i]; i++) {
		FILE *fp = fopen(paths[i], "r");
		if (!fp) continue;
		while (fgets(line, sizeof(line), fp)) {
			if (strncmp(line, "VHT_BW=", 7) == 0) {
				int bw = atoi(line + 7);
				fclose(fp);
				return (bw == 2) ? 1 : 0;
			}
		}
		fclose(fp);
	}
	return 0;
}

/* Evaluate 2.4G / 5G band with Spectral Overlap Matrix + Contextual Thompson Sampling */
static int optimize_band(const char *ifname, int is_5g, int ctx, int cur_ch,
			 double *best_clean_out, double *cur_clean_out, int *ap_cnt_out)
{
	struct ap_entry aps[128];
	int n_aps = scan_mt7615(ifname, aps, 128);
	*ap_cnt_out = n_aps;

	int lock_160m = (is_5g && is_5g_160mhz_enabled()) ? 1 : 0;
	int n_ch = is_5g ? (lock_160m ? 4 : CH5G_COUNT) : CH2G_COUNT;
	const int *ch_list = is_5g ? ch5g_list : ch2g_list;
	struct arm_prior *priors = is_5g ? g_db.band5g[ctx] : g_db.band2g[ctx];

	double interf[16];
	double clean_score[16];
	int cur_idx = -1;

	for (int i = 0; i < n_ch; i++) {
		int c = ch_list[i];
		if (c == cur_ch) cur_idx = i;
		double energy = 0.0;
		for (int a = 0; a < n_aps; a++) {
			double w = 0.0;
			if (!is_5g) {
				int d = abs(c - aps[a].ch);
				if (d <= 4) w = overlap_2g[d];
				if (aps[a].is_40m && d > 0 && d <= 6)
					w = fmax(w, 0.35);
			} else {
				if (aps[a].ch == c) {
					w = 1.00;
				} else {
					/* Same 80MHz bonded block (36..48 or 149..161) */
					int blk_c = (c <= 48) ? 1 : 2;
					int blk_a = (aps[a].ch <= 48) ? 1 : (aps[a].ch >= 149 && aps[a].ch <= 161 ? 2 : 0);
					if (blk_c == blk_a)
						w = 0.65;
				}
			}
			if (w > 0.0) {
				/* Convert dBm to normalized linear interference power */
				double pwr = pow(10.0, (aps[a].rssi + 95.0) / 10.0);
				energy += w * pwr;
			}
		}
		interf[i] = energy;
		/* Normalize cleanliness reward in [0, 1] */
		clean_score[i] = 1.0 / (1.0 + log1p(energy) * 0.25);

		/* Bayesian contextual posterior update with exponential forgetting */
		priors[i].alpha = priors[i].alpha * 0.92 + clean_score[i];
		priors[i].beta  = priors[i].beta  * 0.92 + (1.0 - clean_score[i]);
	}

	/* Contextual Thompson Sampling + live spectral overlap blend */
	int best_idx = (cur_idx >= 0) ? cur_idx : 0;
	double best_val = -1.0;
	for (int i = 0; i < n_ch; i++) {
		/* On 2.4G prefer non-overlapping channels 1, 6, 11 slightly unless very congested */
		double ch_bonus = (!is_5g && (ch_list[i] == 1 || ch_list[i] == 6 || ch_list[i] == 11)) ? 0.04 : 0.0;
		double ts = sample_beta(priors[i].alpha, priors[i].beta);
		double score = 0.55 * clean_score[i] + 0.45 * ts + ch_bonus;
		if (score > best_val) {
			best_val = score;
			best_idx = i;
		}
	}

	*best_clean_out = clean_score[best_idx] * 100.0;
	*cur_clean_out  = (cur_idx >= 0) ? (clean_score[cur_idx] * 100.0) : 0.0;

	/* Force-switch immediately if current channel is outside allowed set (e.g. 160MHz on Ch 149-161);
	 * otherwise apply hysteresis: only switch if candidate is meaningfully cleaner (>12% improvement) */
	if (cur_idx < 0 || (best_idx != cur_idx && (clean_score[best_idx] - clean_score[cur_idx]) > 0.12)) {
		char cmd[128];
		snprintf(cmd, sizeof(cmd), "iwpriv %s set Channel=%d 2>/dev/null", ifname, ch_list[best_idx]);
		if (system(cmd) == 0)
			return ch_list[best_idx];
	}
	return cur_ch;
}

int main(int argc, char **argv)
{
	char if_2g[16] = "ra0";
	char if_5g[16] = "rax0";
	int interval_sec = 1800; /* 30 minutes default */
	int enable_2g = 1, enable_5g = 1;
	int opt;

	while ((opt = getopt(argc, argv, "2:5:t:a:b:")) != -1) {
		switch (opt) {
		case '2': strncpy(if_2g, optarg, sizeof(if_2g) - 1); break;
		case '5': strncpy(if_5g, optarg, sizeof(if_5g) - 1); break;
		case 't': interval_sec = atoi(optarg); break;
		case 'a': enable_2g = atoi(optarg); break;
		case 'b': enable_5g = atoi(optarg); break;
		}
	}
	if (interval_sec < 120) interval_sec = 120;

	srand((unsigned int)(time(NULL) ^ getpid()));
	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);

	init_or_load_priors();
	{
		int det2 = get_current_channel(if_2g, 0);
		int det5 = get_current_channel(if_5g, 0);
		/* Auto-correct swapped DBDC interface mapping (e.g. K2P: ra0=5G, rax0=2.4G) */
		if ((det2 >= 36 && det5 > 0 && det5 <= 14) ||
		    (det2 >= 36 && det5 == 0) ||
		    (det2 == 0 && det5 > 0 && det5 <= 14)) {
			char tmp[16];
			memcpy(tmp, if_2g, sizeof(tmp));
			memcpy(if_2g, if_5g, sizeof(if_2g));
			memcpy(if_5g, tmp, sizeof(if_5g));
			int t = det2; det2 = det5; det5 = t;
		}
		g_cur_2g = (det2 > 0 && det2 <= 14) ? det2 : 6;
		g_cur_5g = (det5 >= 36) ? det5 : (is_5g_160mhz_enabled() ? 36 : 149);
	}

	while (g_running) {
		int ctx = get_time_context();
		double best2 = 100.0, cur2 = 100.0, best5 = 100.0, cur5 = 100.0;
		int aps2 = 0, aps5 = 0;

		if (enable_2g) {
			g_cur_2g = get_current_channel(if_2g, g_cur_2g);
			int next2 = optimize_band(if_2g, 0, ctx, g_cur_2g, &best2, &cur2, &aps2);
			if (next2 != g_cur_2g) {
				g_cur_2g = next2;
				g_switches_2g++;
			}
		}
		if (enable_5g) {
			g_cur_5g = get_current_channel(if_5g, g_cur_5g);
			int next5 = optimize_band(if_5g, 1, ctx, g_cur_5g, &best5, &cur5, &aps5);
			if (next5 != g_cur_5g) {
				g_cur_5g = next5;
				g_switches_5g++;
			}
		}

		save_priors();

		FILE *fp = fopen("/tmp/aiguard_wifiai.status.tmp", "w");
		if (fp) {
			fprintf(fp,
				"running=1\n"
				"context=%s\n"
				"if_2g=%s\n"
				"ch_2g=%d\n"
				"clean_2g=%.1f\n"
				"aps_2g=%d\n"
				"switches_2g=%d\n"
				"if_5g=%s\n"
				"ch_5g=%d\n"
				"clean_5g=%.1f\n"
				"aps_5g=%d\n"
				"switches_5g=%d\n",
				ctx_name(ctx),
				if_2g, g_cur_2g, best2, aps2, g_switches_2g,
				if_5g, g_cur_5g, best5, aps5, g_switches_5g);
			fclose(fp);
			rename("/tmp/aiguard_wifiai.status.tmp", "/tmp/aiguard_wifiai.status");
		}

		for (int s = 0; s < interval_sec && g_running; s++)
			sleep(1);
	}

	unlink("/tmp/aiguard_wifiai.status");
	return 0;
}
