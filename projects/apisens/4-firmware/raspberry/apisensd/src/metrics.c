#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include "apisens/metrics.h"

/* ---------- parsers ---------- */

int ap_parse_proc_stat(const char *text, struct ap_cpu_times *t)
{
	const char *p;

	if (text == NULL || t == NULL) {
		return -1;
	}
	memset(t, 0, sizeof(*t));
	p = strstr(text, "cpu ");
	if (p == NULL || (p != text && p[-1] != '\n')) {
		return -1;
	}
	/* older kernels may give fewer than 8 numbers: at least 4 are required */
	return sscanf(p + 4, "%" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64
			     " %" SCNu64 " %" SCNu64,
		      &t->user, &t->nice, &t->system, &t->idle, &t->iowait, &t->irq, &t->softirq,
		      &t->steal) >= 4 ? 0 : -1;
}

double ap_cpu_busy_pct(const struct ap_cpu_times *a, const struct ap_cpu_times *b)
{
	uint64_t idle_a, idle_b, tot_a, tot_b;

	if (a == NULL || b == NULL) {
		return NAN;
	}
	idle_a = a->idle + a->iowait;
	idle_b = b->idle + b->iowait;
	tot_a = idle_a + a->user + a->nice + a->system + a->irq + a->softirq + a->steal;
	tot_b = idle_b + b->user + b->nice + b->system + b->irq + b->softirq + b->steal;
	if (tot_b <= tot_a || idle_b < idle_a) {
		return NAN; /* no time passed, or counters went back */
	}
	return 100.0 * (double)((tot_b - tot_a) - (idle_b - idle_a)) / (double)(tot_b - tot_a);
}

int ap_parse_self_stat(const char *text, uint64_t *utime, uint64_t *stime)
{
	const char *p;
	int field = 3;

	if (text == NULL || utime == NULL || stime == NULL) {
		return -1;
	}
	p = strrchr(text, ')'); /* the command name may contain spaces or ')' */
	if (p == NULL || p[1] != ' ') {
		return -1;
	}
	p += 2; /* now at field 3 (state) */
	while (*p && field < 14) {
		p = strchr(p, ' ');
		if (p == NULL) {
			return -1;
		}
		p++;
		field++;
	}
	return sscanf(p, "%" SCNu64 " %" SCNu64, utime, stime) == 2 ? 0 : -1;
}

static int kv_kb(const char *text, const char *key, uint64_t *v)
{
	char pat[40];
	const char *p;

	snprintf(pat, sizeof(pat), "%s:", key);
	for (p = text; (p = strstr(p, pat)) != NULL; p++) {
		if (p == text || p[-1] == '\n') {
			return sscanf(p + strlen(pat), "%" SCNu64, v) == 1 ? 0 : -1;
		}
	}
	return -1;
}

int ap_parse_meminfo(const char *text, struct ap_mem *m)
{
	if (text == NULL || m == NULL) {
		return -1;
	}
	memset(m, 0, sizeof(*m));
	if (kv_kb(text, "MemTotal", &m->total_kb) != 0 || kv_kb(text, "MemAvailable", &m->avail_kb) != 0) {
		return -1;
	}
	(void)kv_kb(text, "SwapTotal", &m->swap_total_kb);
	(void)kv_kb(text, "SwapFree", &m->swap_free_kb);
	return m->avail_kb <= m->total_kb ? 0 : -1;
}

int ap_parse_vmrss(const char *text, uint64_t *rss_kb, uint64_t *hwm_kb, unsigned *threads)
{
	uint64_t th = 0;

	if (text == NULL || rss_kb == NULL || kv_kb(text, "VmRSS", rss_kb) != 0) {
		return -1;
	}
	if (hwm_kb && kv_kb(text, "VmHWM", hwm_kb) != 0) {
		*hwm_kb = *rss_kb;
	}
	if (threads) {
		*threads = kv_kb(text, "Threads", &th) == 0 ? (unsigned)th : 0;
	}
	return 0;
}

int ap_parse_net_dev(const char *text, const char *ifname, struct ap_netdev *d)
{
	char pat[24];
	const char *p;
	uint64_t v[16];

	if (text == NULL || ifname == NULL || d == NULL || strlen(ifname) > 15) {
		return -1;
	}
	memset(d, 0, sizeof(*d));
	snprintf(pat, sizeof(pat), "%s:", ifname);
	for (p = text; (p = strstr(p, pat)) != NULL; p++) {
		const char *q = p;

		while (q > text && q[-1] == ' ') { /* names are right-aligned with spaces */
			q--;
		}
		if (q != text && q[-1] != '\n') {
			continue;
		}
		if (sscanf(p + strlen(pat),
			   "%" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64
			   " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64,
			   &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10],
			   &v[11]) != 12) {
			return -1;
		}
		d->rx_bytes = v[0]; d->rx_packets = v[1]; d->rx_errs = v[2]; d->rx_drop = v[3];
		d->tx_bytes = v[8]; d->tx_packets = v[9]; d->tx_errs = v[10]; d->tx_drop = v[11];
		return 0;
	}
	return -1;
}

int ap_parse_net_sockets(const char *text, int proto, bool v6, struct ap_sock *out, size_t cap)
{
	const char *line;
	int n = 0;
	const char *want = proto == 6 ? "0A" : "07";

	if (text == NULL || out == NULL || (proto != 6 && proto != 17)) {
		return -1;
	}
	line = strchr(text, '\n'); /* skip the header */
	while (line != NULL && (size_t)n < cap) {
		char local[64], rem[64], st[4];
		unsigned long long inode;
		unsigned port;
		int sl;
		const char *colon;

		line++;
		if (*line == '\0') {
			break;
		}
		/* "  sl  local_address rem_address st tx:rx tr:tm retrnsmt uid timeout inode" */
		if (sscanf(line, "%d: %63s %63s %3s %*s %*s %*s %*s %*s %llu", &sl, local, rem, st,
			   &inode) == 5 &&
		    strcmp(st, want) == 0 && (colon = strrchr(local, ':')) != NULL &&
		    sscanf(colon + 1, "%x", &port) == 1 && port != 0 && port <= 0xFFFF) {
			out[n].proto = proto;
			out[n].v6 = v6;
			out[n].port = (uint16_t)port;
			out[n].inode = inode;
			n++;
		}
		line = strchr(line, '\n');
	}
	return n;
}

/* ---------- sampling ---------- */

static size_t read_file(const char *path, char *buf, size_t cap)
{
	FILE *f = fopen(path, "r");
	size_t n;

	if (f == NULL) {
		buf[0] = '\0';
		return 0;
	}
	n = fread(buf, 1, cap - 1, f);
	buf[n] = '\0';
	fclose(f);
	return n;
}

static double mono_now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static bool is_otbr(const char *pid)
{
	char path[64], comm[32];

	snprintf(path, sizeof(path), "/proc/%.20s/comm", pid);
	if (read_file(path, comm, sizeof(comm)) == 0) {
		return false;
	}
	comm[strcspn(comm, "\n")] = '\0';
	return strcmp(comm, "otbr-agent") == 0;
}

/* The last otbr-agent PID is remembered, so the whole of /proc is scanned only
 * when that process is gone (strace showed the full scan dominating the cost).
 */
static bool otbr_running(void)
{
	static char cached[24];
	DIR *d;
	struct dirent *e;

	if (cached[0] && is_otbr(cached)) {
		return true;
	}
	cached[0] = '\0';
	d = opendir("/proc");
	if (d == NULL) {
		return false;
	}
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] >= '1' && e->d_name[0] <= '9' && is_otbr(e->d_name)) {
			snprintf(cached, sizeof(cached), "%.20s", e->d_name);
			break;
		}
	}
	closedir(d);
	return cached[0] != '\0';
}

/* Inodes of apisensd's own sockets, read once per sample from /proc/self/fd */
static int own_socket_inodes(uint64_t *out, int cap)
{
	DIR *d = opendir("/proc/self/fd");
	struct dirent *e;
	int n = 0;

	if (d == NULL) {
		return 0;
	}
	while (n < cap && (e = readdir(d)) != NULL) {
		char path[300], link[64];
		ssize_t r;
		unsigned long long ino;

		if (e->d_name[0] == '.') {
			continue;
		}
		snprintf(path, sizeof(path), "/proc/self/fd/%.255s", e->d_name);
		r = readlink(path, link, sizeof(link) - 1);
		if (r > 0) {
			link[r] = '\0';
			if (sscanf(link, "socket:[%llu]", &ino) == 1) {
				out[n++] = ino;
			}
		}
	}
	closedir(d);
	return n;
}

void ap_metrics_sample(struct ap_metrics *m, const struct ap_metrics *prev, const char *db_path)
{
	static char buf[16384];
	static const char *const ifnames[AP_MAX_IFS] = { "wlan0", "wpan0", "lo" };
	static const struct { const char *path; int proto; bool v6; } socktabs[] = {
		{ "/proc/net/tcp", 6, false }, { "/proc/net/tcp6", 6, true },
		{ "/proc/net/udp", 17, false }, { "/proc/net/udp6", 17, true },
	};
	double t0 = mono_now();
	uint64_t ut = 0, stt = 0;
	struct statvfs vfs;
	struct timespec ts;
	long hz = sysconf(_SC_CLK_TCK);

	memset(m, 0, sizeof(*m));
	m->soc_temp_c = NAN;
	m->cpu_pct = NAN;
	m->proc_cpu_pct = NAN;
	m->mono_s = t0;
	clock_gettime(CLOCK_REALTIME, &ts);
	m->wall_ms = (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
	m->ncpu = (unsigned)sysconf(_SC_NPROCESSORS_ONLN);

	if (read_file("/proc/stat", buf, sizeof(buf)) && ap_parse_proc_stat(buf, &m->cpu_raw) == 0 &&
	    prev && prev->valid) {
		m->cpu_pct = ap_cpu_busy_pct(&prev->cpu_raw, &m->cpu_raw);
	}
	if (read_file("/proc/self/stat", buf, sizeof(buf)) && ap_parse_self_stat(buf, &ut, &stt) == 0) {
		m->self_ticks = ut + stt;
		if (prev && prev->valid && t0 > prev->mono_s && hz > 0 && m->self_ticks >= prev->self_ticks) {
			m->proc_cpu_pct = 100.0 * (double)(m->self_ticks - prev->self_ticks) / (double)hz /
					  (t0 - prev->mono_s);
		}
	}
	if (read_file("/proc/meminfo", buf, sizeof(buf))) {
		(void)ap_parse_meminfo(buf, &m->mem);
	}
	if (read_file("/proc/self/status", buf, sizeof(buf))) {
		(void)ap_parse_vmrss(buf, &m->rss_kb, &m->rss_peak_kb, &m->threads);
	}
	if (read_file("/proc/loadavg", buf, sizeof(buf))) {
		(void)sscanf(buf, "%lf %lf %lf", &m->load1, &m->load5, &m->load15);
	}
	if (read_file("/proc/uptime", buf, sizeof(buf))) {
		(void)sscanf(buf, "%lf", &m->uptime_s);
	}
	if (read_file("/sys/class/thermal/thermal_zone0/temp", buf, sizeof(buf))) {
		m->soc_temp_c = atof(buf) / 1000.0;
	}
	if (db_path != NULL) {
		char dir[512], wal[520];
		struct stat st;
		const char *slash = strrchr(db_path, '/');

		snprintf(dir, sizeof(dir), "%.*s", slash ? (int)(slash - db_path) : 1,
			 slash ? db_path : ".");
		if (statvfs(dir[0] ? dir : "/", &vfs) == 0) {
			m->disk_total_b = (uint64_t)vfs.f_blocks * vfs.f_frsize;
			m->disk_free_b = (uint64_t)vfs.f_bavail * vfs.f_frsize;
		}
		if (stat(db_path, &st) == 0) {
			m->db_bytes += (uint64_t)st.st_size;
		}
		snprintf(wal, sizeof(wal), "%s-wal", db_path);
		if (stat(wal, &st) == 0) {
			m->db_bytes += (uint64_t)st.st_size;
		}
	}
	read_file("/proc/net/dev", buf, sizeof(buf));
	for (int i = 0; i < AP_MAX_IFS; i++) {
		struct ap_if_snapshot *s = &m->ifs[i];
		char path[64], st[32];

		snprintf(s->name, sizeof(s->name), "%s", ifnames[i]);
		s->present = ap_parse_net_dev(buf, ifnames[i], &s->dev) == 0;
		snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", ifnames[i]);
		read_file(path, st, sizeof(st));
		st[strcspn(st, "\n")] = '\0';
		snprintf(s->operstate, sizeof(s->operstate), "%.15s", st[0] ? st : "absent");
		if (s->present && prev && prev->valid && prev->ifs[i].present && t0 > prev->mono_s &&
		    s->dev.rx_bytes >= prev->ifs[i].dev.rx_bytes &&
		    s->dev.tx_bytes >= prev->ifs[i].dev.tx_bytes) {
			s->rx_bps = (double)(s->dev.rx_bytes - prev->ifs[i].dev.rx_bytes) / (t0 - prev->mono_s);
			s->tx_bps = (double)(s->dev.tx_bytes - prev->ifs[i].dev.tx_bytes) / (t0 - prev->mono_s);
		}
	}
	for (size_t k = 0; k < sizeof(socktabs) / sizeof(socktabs[0]); k++) {
		int n;

		if (read_file(socktabs[k].path, buf, sizeof(buf)) == 0) {
			continue;
		}
		n = ap_parse_net_sockets(buf, socktabs[k].proto, socktabs[k].v6, m->socks + m->n_socks,
					 AP_MAX_SOCKS - (size_t)m->n_socks);
		if (n > 0) {
			m->n_socks += n;
		}
	}
	{
		uint64_t mine[64];
		int nm = own_socket_inodes(mine, 64);

		for (int i = 0; i < m->n_socks; i++) {
			for (int k = 0; k < nm && !m->sock_mine[i]; k++) {
				m->sock_mine[i] = mine[k] == m->socks[i].inode;
			}
		}
	}
	m->otbr_running = otbr_running();
	m->valid = true;
	m->sample_ms = (mono_now() - t0) * 1000.0;
}
