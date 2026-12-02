/* metrics (RF-11, L-07, MASTER §8): resources and network of the Pi, read from
 * /proc and /sys only (no external tool, no cgroups: cgroup_disable=memory).
 * The parsers take the text of a file, so U-08 tests them with fixed samples;
 * ap_metrics_sample() reads the real files and fills a snapshot.
 */
#ifndef APISENS_METRICS_H_
#define APISENS_METRICS_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct ap_cpu_times {
	uint64_t user, nice, system, idle, iowait, irq, softirq, steal;
};

struct ap_mem {
	uint64_t total_kb, avail_kb, swap_total_kb, swap_free_kb;
};

struct ap_netdev {
	uint64_t rx_bytes, rx_packets, rx_errs, rx_drop;
	uint64_t tx_bytes, tx_packets, tx_errs, tx_drop;
};

struct ap_sock {
	int proto;       /* 6 = TCP, 17 = UDP */
	bool v6;
	uint16_t port;
	uint64_t inode;
};

/* ---- parsers (pure) ---- */
int ap_parse_proc_stat(const char *text, struct ap_cpu_times *t);       /* first "cpu " line */
double ap_cpu_busy_pct(const struct ap_cpu_times *before, const struct ap_cpu_times *after);
int ap_parse_self_stat(const char *text, uint64_t *utime, uint64_t *stime); /* clock ticks */
int ap_parse_meminfo(const char *text, struct ap_mem *m);
int ap_parse_vmrss(const char *status_text, uint64_t *rss_kb, uint64_t *hwm_kb, unsigned *threads);
int ap_parse_net_dev(const char *text, const char *ifname, struct ap_netdev *d);
/* Listening TCP sockets (state 0A) or bound UDP sockets (state 07, port != 0).
 * Returns how many were written to out (at most cap), or -1.
 */
int ap_parse_net_sockets(const char *text, int proto, bool v6, struct ap_sock *out, size_t cap);

/* ---- snapshot ---- */
#define AP_MAX_IFS   3
#define AP_MAX_SOCKS 24

struct ap_if_snapshot {
	char name[16];
	bool present;
	char operstate[16];
	struct ap_netdev dev;
	double rx_bps, tx_bps; /* bytes per second since the previous sample */
};

struct ap_metrics {
	bool valid;
	int64_t wall_ms;
	double cpu_pct;          /* whole system, since the previous sample */
	double proc_cpu_pct;     /* apisensd itself */
	unsigned ncpu;
	double load1, load5, load15;
	double uptime_s;
	double soc_temp_c;       /* NAN if not available */
	struct ap_mem mem;
	uint64_t rss_kb, rss_peak_kb;
	unsigned threads;
	uint64_t disk_total_b, disk_free_b;
	uint64_t db_bytes;       /* database + WAL */
	struct ap_if_snapshot ifs[AP_MAX_IFS];
	int n_socks;
	struct ap_sock socks[AP_MAX_SOCKS];
	bool sock_mine[AP_MAX_SOCKS]; /* belongs to apisensd */
	bool otbr_running;
	double sample_ms;        /* how long this sample took (TBD-06) */
	/* raw values kept for the next sample's deltas */
	double mono_s;
	struct ap_cpu_times cpu_raw;
	uint64_t self_ticks;
};

/* Take a new snapshot; prev (may be invalid) gives the deltas for rates.
 * db_path is used for the disk and the database size.
 */
void ap_metrics_sample(struct ap_metrics *out, const struct ap_metrics *prev, const char *db_path);

#endif
