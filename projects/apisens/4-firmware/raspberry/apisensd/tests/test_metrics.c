/* U-08 (RF-11, L-07): parsers of /proc and /sys used by the metrics panel,
 * with text samples taken from the Raspberry Pi (27 nov 2026), plus one real
 * sample of the machine running the test.
 */
#include <math.h>
#include <string.h>

#include "apisens/metrics.h"
#include "minitest.h"

static const char proc_stat[] =
	"cpu  12000 300 4500 180000 1200 0 150 0 0 0\n"
	"cpu0 3000 75 1125 45000 300 0 40 0 0 0\n"
	"intr 123456\n";
static const char proc_stat2[] =
	"cpu  12600 300 4900 181000 1200 0 150 0 0 0\n";

static const char meminfo[] =
	"MemTotal:         425072 kB\n"
	"MemFree:          112000 kB\n"
	"MemAvailable:     223000 kB\n"
	"Buffers:           10000 kB\n"
	"SwapTotal:        423932 kB\n"
	"SwapFree:         325000 kB\n";

static const char self_status[] =
	"Name:\tapisensd\nState:\tS (sleeping)\nVmPeak:\t  14348 kB\nVmHWM:\t    9900 kB\n"
	"VmRSS:\t    9712 kB\nThreads:\t2\n";

/* comm with spaces and ')' to check that parsing starts after the LAST ')' */
static const char self_stat[] =
	"4746 (api sensd) x) S 1 4746 4746 0 -1 4194560 1200 0 0 0 157 94 0 0 20 0 2 0 9000 "
	"14692352 2428 18446744073709551615\n";

static const char net_dev[] =
	"Inter-|   Receive                                                |  Transmit\n"
	" face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
	"    lo:   60214     508    0    0    0     0          0         0    60214     508    0    0    0     0       0          0\n"
	" wlan0: 21361272   20766    0    0    0     0          0       334  2124849   13382    0   12    0     0       0          0\n"
	" wpan0:   46079     440    0    0    0     0          0         0    43850     389    0    0    0     0       0          0\n";

static const char tcp6[] =
	"  sl  local_address                         remote_address                        st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
	"   0: 00000000000000000000000000000000:1F90 00000000000000000000000000000000:0000 0A 00000000:00000000 00:00000000 00000000 61659        0 29468 1 00000000e12579ad 100 0 0 10 0\n"
	"   1: 00000000000000000000000000000000:0016 00000000000000000000000000000000:0000 0A 00000000:00000000 00:00000000 00000000     0        0 6130 1 00000000c15c5aa5 100 0 0 10 0\n"
	"   2: 0000000000000000FFFF00000100007F:1F90 0000000000000000FFFF00000100007F:C350 01 00000000:00000000 00:00000000 00000000 61659        0 31111 1 0000000000000000 20 4 30 10 -1\n";

static const char udp6[] =
	"  sl  local_address                         remote_address                        st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode ref pointer drops\n"
	"   70: 00000000000000000000000000000000:006F 00000000000000000000000000000000:0000 07 00000000:00000000 00:00000000 00000000     0        0 2606 2 00000000d3f8c5be 0\n"
	"   76: A3F76AFD653CFF457119FA1FF12AE98F:B675 A3F76AFD653CFF4548AF5DD298A754A0:1634 01 00000000:00000000 00:00000000 00000000 61659        0 29469 2 000000006701b302 0\n"
	"   80: 00000000000000000000000000000000:0000 00000000000000000000000000000000:0000 07 00000000:00000000 00:00000000 00000000     0        0 1234 2 0000000000000000 0\n";

TEST(cpu)
{
	struct ap_cpu_times a, b;

	CHECK_EQ_INT(ap_parse_proc_stat(proc_stat, &a), 0);
	CHECK_EQ_INT(a.user, 12000);
	CHECK_EQ_INT(a.idle, 180000);
	CHECK_EQ_INT(a.iowait, 1200);
	CHECK_EQ_INT(ap_parse_proc_stat(proc_stat2, &b), 0);
	/* busy +1000 (user 600 + system 400), idle +1000: 50 % */
	CHECK_NEAR(ap_cpu_busy_pct(&a, &b), 50.0, 1e-9);
	CHECK(isnan(ap_cpu_busy_pct(&b, &a)));  /* counters back in time */
	CHECK(isnan(ap_cpu_busy_pct(&a, &a)));  /* no time passed */
	CHECK_EQ_INT(ap_parse_proc_stat("intr 5\n", &a), -1);
	CHECK_EQ_INT(ap_parse_proc_stat("cpu0 1 2 3 4\n", &a), -1); /* only per-cpu lines */
}

TEST(memory)
{
	struct ap_mem m;
	uint64_t rss = 0, hwm = 0;
	unsigned th = 0;

	CHECK_EQ_INT(ap_parse_meminfo(meminfo, &m), 0);
	CHECK_EQ_INT(m.total_kb, 425072);
	CHECK_EQ_INT(m.avail_kb, 223000);
	CHECK_EQ_INT(m.swap_total_kb, 423932);
	CHECK_EQ_INT(m.swap_free_kb, 325000);
	CHECK_EQ_INT(ap_parse_meminfo("MemTotal: 10 kB\n", &m), -1); /* no MemAvailable */
	CHECK_EQ_INT(ap_parse_vmrss(self_status, &rss, &hwm, &th), 0);
	CHECK_EQ_INT(rss, 9712);
	CHECK_EQ_INT(hwm, 9900);
	CHECK_EQ_INT(th, 2);
	CHECK_EQ_INT(ap_parse_vmrss("Name: x\n", &rss, NULL, NULL), -1);
}

TEST(process_cpu_ticks)
{
	uint64_t ut = 0, st = 0;

	CHECK_EQ_INT(ap_parse_self_stat(self_stat, &ut, &st), 0);
	CHECK_EQ_INT(ut, 157);
	CHECK_EQ_INT(st, 94);
	CHECK_EQ_INT(ap_parse_self_stat("garbage", &ut, &st), -1);
}

TEST(network_interfaces)
{
	struct ap_netdev d;

	CHECK_EQ_INT(ap_parse_net_dev(net_dev, "wlan0", &d), 0);
	CHECK_EQ_INT(d.rx_bytes, 21361272);
	CHECK_EQ_INT(d.rx_packets, 20766);
	CHECK_EQ_INT(d.tx_bytes, 2124849);
	CHECK_EQ_INT(d.tx_packets, 13382);
	CHECK_EQ_INT(d.tx_drop, 12);
	CHECK_EQ_INT(ap_parse_net_dev(net_dev, "wpan0", &d), 0);
	CHECK_EQ_INT(d.rx_bytes, 46079);
	CHECK_EQ_INT(d.tx_packets, 389);
	CHECK_EQ_INT(ap_parse_net_dev(net_dev, "lo", &d), 0);
	CHECK_EQ_INT(d.rx_packets, 508);
	CHECK_EQ_INT(ap_parse_net_dev(net_dev, "eth0", &d), -1);
	CHECK_EQ_INT(ap_parse_net_dev(net_dev, "an0", &d), -1); /* suffix of wlan0/wpan0 is not a match */
}

TEST(listening_sockets)
{
	struct ap_sock s[8];
	int n;

	n = ap_parse_net_sockets(tcp6, 6, true, s, 8);
	CHECK_EQ_INT(n, 2);                 /* the ESTABLISHED (01) row is not listening */
	CHECK_EQ_INT(s[0].port, 8080);
	CHECK_EQ_INT(s[0].inode, 29468);
	CHECK_EQ_INT(s[1].port, 22);
	n = ap_parse_net_sockets(udp6, 17, true, s, 8);
	CHECK_EQ_INT(n, 1);                 /* 111 bound; connected DTLS session and port 0 skipped */
	CHECK_EQ_INT(s[0].port, 111);
	CHECK(s[0].v6 && s[0].proto == 17);
	CHECK_EQ_INT(ap_parse_net_sockets(tcp6, 6, true, s, 1), 1); /* respects cap */
	CHECK_EQ_INT(ap_parse_net_sockets(tcp6, 1, true, s, 8), -1);
}

TEST(live_sample)
{
	struct ap_metrics a, b;

	ap_metrics_sample(&a, NULL, "/tmp/apisens_u08_no_db.db");
	CHECK(a.valid);
	CHECK(a.mem.total_kb > 0);
	CHECK(a.rss_kb > 0);
	CHECK(a.ncpu >= 1);
	CHECK(a.disk_total_b > 0);
	CHECK(isnan(a.cpu_pct));            /* first sample: no delta yet */
	ap_metrics_sample(&b, &a, "/tmp/apisens_u08_no_db.db");
	CHECK(b.cpu_pct >= 0 || isnan(b.cpu_pct));
	CHECK(b.sample_ms >= 0 && b.sample_ms < 1000);
	printf("    (muestra real: CPU %.1f %%, RAM disp %llu kB, RSS %llu kB, %d sockets, %.2f ms)\n",
	       b.cpu_pct, (unsigned long long)b.mem.avail_kb, (unsigned long long)b.rss_kb, b.n_socks,
	       b.sample_ms);
}

int main(void)
{
	printf("U-08 metrics\n");
	RUN(cpu);
	RUN(memory);
	RUN(process_cpu_ticks);
	RUN(network_interfaces);
	RUN(listening_sockets);
	RUN(live_sample);
	return MT_REPORT("U-08");
}
