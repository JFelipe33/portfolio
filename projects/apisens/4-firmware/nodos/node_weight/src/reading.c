/* The sensor side of /env/weight. A thread averages SAMPLES_PER_READING HX711
 * samples every SAMPLE_MS, turns them into kg with the tare and the factor kept
 * in flash (settings "apisens/r0" and "apisens/k"), rejects values that can't be
 * real, and keeps the last good reading plus the counters printed by
 * "apisens stats". Structure follows lab4_sensors/src/reading.c.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/shell/shell.h>

#include "app.h"
#include "weight.h"

LOG_MODULE_REGISTER(reading, LOG_LEVEL_INF);

#define SAMPLE_MS           1000
#define SAMPLES_PER_READING 5     /* at the HX711's 10 Hz: about 0.5 s */
#define SAMPLES_PER_CAL     20    /* tare and calibration: about 2 s */
#define KG_MIN              (-1.0) /* a little below zero: noise around the tare */
#define KG_MAX              12.0   /* 10 kg cell + 20 % */
#define LOST_AFTER          3       /* consecutive failed reads before the sensor counts as lost */

static const struct device *const sensor = DEVICE_DT_GET(DT_ALIAS(weight_sensor));

static K_MUTEX_DEFINE(dev_lock); /* the sampler and the shell share the HX711 */
static struct k_spinlock lock;
static struct reading last;
static struct weight_cal cal;
static bool have_r0, have_k;
static double last_raw = NAN;
static bool log_samples;

static struct {
	uint32_t reads;
	uint32_t failed;
	uint32_t rejected;
	uint32_t in_a_row;
	int64_t since_ms;
} stats;

/* Â«Ajustar ceroÂ» (E5). One reading a second feeds a window of ZERO_WIN_N
 * readings; after each window the last ZERO_NEED windows are checked for noise
 * (sd) and trend (spread of their means). Limits from I-02/E4: noise 0.4-0.9 uV
 * in a window, drift ~1 g/min ~ 0.3 uV in 20 s, 1 uV ~ 3 g with k ~ 334 uV/kg.
 */
#define ZERO_WIN_N      10   /* readings per window: 10 s */
#define ZERO_NEED       3    /* quiet, flat windows in a row: at least 30 s */
#define ZERO_MAX_WIN    9    /* give up after 90 s */
#define ZERO_SD_MAX     2.0  /* uV */
#define ZERO_TREND_MAX  1.5  /* uV */

static struct {
	enum zero_state st;
	uint32_t id;
	bool cancel;
	double buf[ZERO_WIN_N];
	size_t n_buf;
	struct weight_window win[ZERO_MAX_WIN];
	size_t n_win;
	double sd, trend;
	double r0_prev, r0_new;
} zero;

struct reading reading_get(void)
{
	struct reading r;

	K_SPINLOCK(&lock) {
		r = last;
	}

	return r;
}

const char *reading_sensor_name(void)
{
	return sensor->name;
}

/* Settings. Since E6 the tare and the factor are one record, "apisens/cal" =
 * {r0, k} (two doubles), written in one atomic settings_save_one so they can
 * never be half-saved. "apisens/r0" and "apisens/k" (one double each) are the
 * older records: still read, and overridden by "apisens/cal" when it exists.
 */
static struct weight_cal rec;
static bool have_rec;
static uint32_t cal_seq; /* changes of the calibration since boot */

static int cal_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	double v;

	if (strcmp(name, "cal") == 0) {
		double both[2];

		if (len != sizeof(both) || read_cb(cb_arg, both, sizeof(both)) != sizeof(both)) {
			return -EINVAL;
		}
		rec.r0 = both[0];
		rec.k = both[1];
		have_rec = true;
		return 0;
	}
	if (len != sizeof(v) || read_cb(cb_arg, &v, sizeof(v)) != sizeof(v)) {
		return -EINVAL;
	}
	if (strcmp(name, "r0") == 0) {
		cal.r0 = v;
		have_r0 = true;
	} else if (strcmp(name, "k") == 0) {
		cal.k = v;
		have_k = true;
	} else {
		return -ENOENT;
	}

	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(apisens, "apisens", NULL, cal_set, NULL, NULL);

/* Save tare and factor together; on success they are in use at once */
static int cal_store(double r0, double k)
{
	double both[2] = { r0, k };
	int rc = settings_save_one("apisens/cal", both, sizeof(both));

	if (rc == 0) {
		K_SPINLOCK(&lock) {
			cal.r0 = r0;
			cal.k = k;
			have_r0 = true;
			have_k = true;
			cal_seq++;
		}
	}

	return rc;
}

int cal_apply(double r0, double k)
{
	bool busy;
	int rc;

	if (!isfinite(r0) || !isfinite(k) || fabs(k) < WEIGHT_K_MIN) {
		return -EINVAL;
	}
	K_SPINLOCK(&lock) {
		busy = zero.st == ZERO_MEASURING;
	}
	if (busy) {
		return -EBUSY;
	}
	rc = cal_store(r0, k);
	if (rc == 0) {
		LOG_INF("Calibration set over CoAPS: r0 %.3f uV, k %.4f uV/kg (saved together)", r0, k);
	} else {
		LOG_ERR("Could not save the calibration (%d): previous one kept", rc);
	}

	return rc;
}

uint32_t cal_changes(void)
{
	uint32_t s;

	K_SPINLOCK(&lock) {
		s = cal_seq;
	}

	return s;
}

/* Mean of n raw samples (microvolts from the driver).
 * RF-12 (F2 §7): the driver takes DOUT low as «sample ready» and never fails
 * when DOUT is disconnected or the HX711 has no power: the line reads low and
 * it returns zeros at once (VERIFIED 1 dic: 0.0 uV accepted as 0.096 kg). A real
 * HX711 needs a conversion period between samples, so samples that arrive
 * faster than WEIGHT_MIN_GAP_US apart mean no sensor: -EIO, a failed read.
 */
static uint32_t last_gap_us;

static int read_raw(size_t n, double *mean)
{
	int32_t samples[SAMPLES_PER_CAL];
	struct sensor_value v;
	uint32_t t_first = 0, t_last = 0;
	int rc = 0;

	n = MIN(n, ARRAY_SIZE(samples));
	k_mutex_lock(&dev_lock, K_FOREVER);
	for (size_t i = 0; i < n && rc == 0; i++) {
		rc = device_is_ready(sensor) ? sensor_sample_fetch_chan(sensor, SENSOR_CHAN_VOLTAGE)
					     : -ENODEV;
		if (rc == 0) {
			rc = sensor_channel_get(sensor, SENSOR_CHAN_VOLTAGE, &v);
			samples[i] = v.val2;
			t_last = k_cycle_get_32();
			if (i == 0) {
				t_first = t_last;
			}
		}
	}
	k_mutex_unlock(&dev_lock);

	if (rc == 0) {
		uint32_t elapsed_us = k_cyc_to_us_floor32(t_last - t_first);

		last_gap_us = n > 1 ? elapsed_us / (n - 1) : 0;
		if (weight_samples_too_fast(n, elapsed_us, WEIGHT_MIN_GAP_US)) {
			rc = -EIO; /* DOUT stuck low: HX711 missing, unpowered or DT cut */
		}
	}
	if (rc == 0 && !weight_mean(samples, n, mean)) {
		rc = -EINVAL;
	}

	return rc;
}

static void check_and_store(double raw)
{
	int64_t now = k_uptime_get();
	struct weight_cal c;
	bool calibrated;
	double kg = NAN;
	const char *why = NULL;

	K_SPINLOCK(&lock) {
		last_raw = raw;
		c = cal;
		calibrated = have_r0 && have_k;
	}

	if (!calibrated) {
		why = "not calibrated (apisens tare, then apisens cal <kg>)";
	} else if (!weight_mass(&c, raw, &kg)) {
		why = "unusable factor";
	} else if (kg < KG_MIN || kg > KG_MAX) {
		why = "outside -1..12 kg";
	}

	K_SPINLOCK(&lock) {
		if (why == NULL) {
			last.valid = true;
			last.kg = (float)kg;
			last.at_ms = now;
			last.seq++;
		} else {
			stats.rejected++;
		}
	}

	if (why != NULL && log_samples) {
		LOG_WRN("Rejected raw %.1f uV: %s", raw, why);
	} else if (log_samples) {
		LOG_INF("%s: %.3f kg (raw %.1f uV)", sensor->name, kg, raw);
	}
}

/* Sampler thread: one reading (rc < 0 = failed) into the running zero job */
static void zero_feed(int rc, double raw)
{
	enum { NOTHING, CHECK, END } step = NOTHING;
	enum zero_state end_st = ZERO_FAILED;
	struct weight_window w[ZERO_MAX_WIN];
	size_t n_win = 0;
	uint32_t id = 0;
	double r0 = NAN, sd = NAN, tr = NAN;
	bool ok;

	K_SPINLOCK(&lock) {
		if (zero.st != ZERO_MEASURING) {
			K_SPINLOCK_BREAK;
		}
		id = zero.id;
		if (zero.cancel) {
			zero.st = ZERO_CANCELLED;
			end_st = ZERO_CANCELLED;
			step = END;
		} else if (rc < 0) {
			zero.st = ZERO_FAILED;
			step = END;
		} else {
			zero.buf[zero.n_buf++] = raw;
			if (zero.n_buf == ZERO_WIN_N) {
				(void)weight_window_stats(zero.buf, zero.n_buf, &zero.win[zero.n_win++]);
				zero.n_buf = 0;
				memcpy(w, zero.win, zero.n_win * sizeof(w[0]));
				n_win = zero.n_win;
				step = CHECK;
			}
		}
	}
	if (step == END) {
		LOG_WRN("Zero adjustment #%u %s: tare not changed", (unsigned int)id,
			end_st == ZERO_CANCELLED ? "cancelled" : "failed (sensor read)");
		return;
	}
	if (step != CHECK) {
		return;
	}

	ok = weight_zero_stable(w, n_win, ZERO_NEED, ZERO_SD_MAX, ZERO_TREND_MAX, &r0, &sd, &tr);
	LOG_INF("Zero adjustment #%u: window %u/%d mean %.2f uV sd %.2f; last %d: sd %.2f trend %.2f -> %s",
		(unsigned int)id, (unsigned int)n_win, ZERO_MAX_WIN, w[n_win - 1].mean, w[n_win - 1].sd, ZERO_NEED,
		isnan(sd) ? -1.0 : sd, isnan(tr) ? -1.0 : tr,
		ok ? "stable" : n_win < ZERO_NEED ? "need more windows" : "not yet stable");

	if (ok) {
		bool cancelled;

		K_SPINLOCK(&lock) {
			cancelled = zero.cancel;
		}
		/* Last chance to cancel; after this the flash write is one atomic record */
		if (cancelled) {
			K_SPINLOCK(&lock) {
				zero.st = ZERO_CANCELLED;
			}
			LOG_WRN("Zero adjustment #%u cancelled: tare not changed", (unsigned int)id);
			return;
		}
		bool k_known;
		double k_now;

		K_SPINLOCK(&lock) {
			k_known = have_k;
			k_now = cal.k;
		}
		/* with a factor, tare and factor go together in "apisens/cal" (k unchanged) */
		int err = k_known ? cal_store(r0, k_now)
				  : settings_save_one("apisens/r0", &r0, sizeof(r0));

		K_SPINLOCK(&lock) {
			zero.sd = sd;
			zero.trend = tr;
			zero.r0_new = r0;
			if (err == 0) {
				cal.r0 = r0;
				have_r0 = true;
				zero.st = ZERO_SAVED;
			} else {
				zero.st = ZERO_FAILED;
			}
		}
		if (err == 0) {
			LOG_INF("Zero adjustment #%u saved: r0 %.2f -> %.2f uV (k unchanged)",
				(unsigned int)id, zero.r0_prev, r0);
		} else {
			LOG_ERR("Zero adjustment #%u: could not save the tare (%d): previous tare kept",
				(unsigned int)id, err);
		}
		return;
	}

	K_SPINLOCK(&lock) {
		zero.sd = sd;
		zero.trend = tr;
		if (n_win >= ZERO_MAX_WIN && zero.st == ZERO_MEASURING) {
			zero.st = ZERO_UNSTABLE;
		}
	}
	if (n_win >= ZERO_MAX_WIN) {
		LOG_WRN("Zero adjustment #%u: not stable after %d s: tare not changed", (unsigned int)id,
			ZERO_MAX_WIN * ZERO_WIN_N * SAMPLE_MS / MSEC_PER_SEC);
	}
}

int zero_start(uint32_t *id)
{
	int rc = 0;

	K_SPINLOCK(&lock) {
		if (zero.st == ZERO_MEASURING) {
			rc = -EALREADY;
		} else {
			zero.st = ZERO_MEASURING;
			zero.id++;
			zero.cancel = false;
			zero.n_buf = 0;
			zero.n_win = 0;
			zero.sd = NAN;
			zero.trend = NAN;
			zero.r0_prev = have_r0 ? cal.r0 : (double)NAN;
			zero.r0_new = NAN;
		}
		if (id != NULL) {
			*id = zero.id;
		}
	}
	if (rc == 0) {
		LOG_INF("Zero adjustment #%u started: %d windows of %d s, need %d quiet and flat",
			(unsigned int)zero.id, ZERO_MAX_WIN, ZERO_WIN_N * SAMPLE_MS / MSEC_PER_SEC, ZERO_NEED);
	}

	return rc;
}

bool zero_cancel(void)
{
	bool running;

	K_SPINLOCK(&lock) {
		running = zero.st == ZERO_MEASURING;
		if (running) {
			zero.cancel = true;
		}
	}

	return running;
}

struct zero_status zero_status_get(void)
{
	struct zero_status s;

	K_SPINLOCK(&lock) {
		s = (struct zero_status){
			.st = zero.st,
			.id = zero.id,
			.windows = (uint8_t)zero.n_win,
			.need = ZERO_NEED,
			.max = ZERO_MAX_WIN,
			.sd = (float)zero.sd,
			.trend = (float)zero.trend,
			.sd_max = ZERO_SD_MAX,
			.trend_max = ZERO_TREND_MAX,
			.r0 = cal.r0,
			.r0_prev = zero.r0_prev,
			.r0_new = zero.r0_new,
			.k = cal.k,
			.have_r0 = have_r0,
			.have_k = have_k,
		};
	}

	return s;
}

static void read_sensor(void)
{
	double raw;
	uint32_t in_a_row;
	int rc = read_raw(SAMPLES_PER_READING, &raw);

	K_SPINLOCK(&lock) {
		stats.reads++;
		if (rc < 0) {
			stats.failed++;
			in_a_row = ++stats.in_a_row;
		} else {
			in_a_row = stats.in_a_row;
			stats.in_a_row = 0;
		}
	}

	if (rc < 0) {
		if (rc == -EIO && in_a_row == 1) {
			LOG_ERR("%s not responding: samples only %u us apart (DOUT stuck low): check DT "
				"(GPIO19) and VCC", sensor->name, last_gap_us);
		} else if (rc == -ENODEV && in_a_row == 1) {
			LOG_ERR("%s not ready: check VCC, GND, DT (GPIO19) and SCK (GPIO20), "
				"then reset the board", sensor->name);
		} else if (in_a_row < LOST_AFTER) {
			LOG_WRN("Read failed (%d)", rc);
		} else if (in_a_row == LOST_AFTER) {
			LOG_ERR("Sensor lost: %u failed reads in a row; retrying every %d s",
				in_a_row, SAMPLE_MS / MSEC_PER_SEC);
		}
		zero_feed(rc, NAN);
		return;
	}
	zero_feed(0, raw);

	if (in_a_row >= LOST_AFTER) {
		LOG_INF("Sensor back after %u failed reads", in_a_row);
	}
	check_and_store(raw);
}

static void reset_stats(void)
{
	K_SPINLOCK(&lock) {
		memset(&stats, 0, sizeof(stats));
		stats.since_ms = k_uptime_get();
	}
}

static void sampler(void *p1, void *p2, void *p3)
{
	int64_t next = k_uptime_get();
	int rc = settings_subsys_init();

	if (rc == 0) {
		rc = settings_load_subtree("apisens");
	}
	if (rc != 0) {
		LOG_ERR("Could not load the calibration (%d)", rc);
	}
	if (have_rec) { /* the combined record wins over the older single ones */
		K_SPINLOCK(&lock) {
			cal = rec;
			have_r0 = true;
			have_k = true;
		}
	}
	if (have_r0 && have_k) {
		LOG_INF("Calibration loaded: r0 %.1f uV, k %.3f uV/kg", cal.r0, cal.k);
	} else {
		LOG_WRN("No calibration yet: run \"apisens tare\", then \"apisens cal <kg>\"");
	}

	reset_stats();
	LOG_INF("Reading %s every %d s (%d samples each)", reading_sensor_name(),
		SAMPLE_MS / MSEC_PER_SEC, SAMPLES_PER_READING);

	while (true) {
		read_sensor();
		watchdog_feed_sampler(); /* lab8_golden: a stalled sampler resets the node */
		next += SAMPLE_MS;
		k_sleep(K_TIMEOUT_ABS_MS(next));
	}
}

/* Below the OpenThread thread (8) */
K_THREAD_DEFINE(sampler_tid, 3072, sampler, NULL, NULL, NULL, 10, 0, 0);

static int cmd_stats(const struct shell *sh, size_t argc, char **argv)
{
	struct reading r;
	struct weight_cal c;
	bool calibrated;
	double raw;
	typeof(stats) s;
	int64_t now = k_uptime_get();

	K_SPINLOCK(&lock) {
		r = last;
		c = cal;
		calibrated = have_r0 && have_k;
		raw = last_raw;
		s = stats;
	}

	shell_print(sh, "sensor:      %s", reading_sensor_name());
	if (r.valid) {
		shell_print(sh, "last good:   %.3f kg, %lld s ago", (double)r.kg,
			    (now - r.at_ms) / MSEC_PER_SEC);
	} else {
		shell_print(sh, "last good:   none yet");
	}
	shell_print(sh, "last raw:    %.1f uV", raw);
	if (calibrated) {
		shell_print(sh, "calibration: r0 %.1f uV, k %.3f uV/kg", c.r0, c.k);
	} else {
		shell_print(sh, "calibration: none (apisens tare, then apisens cal <kg>)");
	}
	shell_print(sh, "reads:       %u in %lld s: %u failed (%.1f %%), %u rejected", s.reads,
		    (now - s.since_ms) / MSEC_PER_SEC, s.failed,
		    s.reads ? 100.0 * s.failed / s.reads : 0.0, s.rejected);
	if (s.in_a_row > 0) {
		shell_print(sh, "now:         %u failed reads in a row", s.in_a_row);
	}
	shell_print(sh, "sample gap:  %u us (a missing HX711 gives < %d)", last_gap_us,
		    WEIGHT_MIN_GAP_US);

	return 0;
}

static int cmd_raw(const struct shell *sh, size_t argc, char **argv)
{
	double raw;
	int rc = read_raw(SAMPLES_PER_CAL, &raw);

	if (rc < 0) {
		shell_error(sh, "Read failed (%d)", rc);
		return rc;
	}
	shell_print(sh, "raw: %.1f uV (mean of %d samples)", raw, SAMPLES_PER_CAL);

	return 0;
}

static int cmd_tare(const struct shell *sh, size_t argc, char **argv)
{
	double r0;
	int rc = read_raw(SAMPLES_PER_CAL, &r0);

	if (rc < 0) {
		shell_error(sh, "Read failed (%d): tare not changed", rc);
		return rc;
	}
	bool k_known;
	double k_now;

	K_SPINLOCK(&lock) {
		k_known = have_k;
		k_now = cal.k;
	}
	rc = k_known ? cal_store(r0, k_now) : settings_save_one("apisens/r0", &r0, sizeof(r0));
	if (rc < 0) {
		shell_error(sh, "Could not save the tare (%d)", rc);
		return rc;
	}
	K_SPINLOCK(&lock) {
		cal.r0 = r0;
		have_r0 = true;
	}
	shell_print(sh, "Tare saved: r0 = %.1f uV. Now put a known mass and run: apisens cal <kg>",
		    r0);

	return 0;
}

static int cmd_cal(const struct shell *sh, size_t argc, char **argv)
{
	char *end;
	double m = strtod(argv[1], &end);
	double r_ref, k, r0;
	bool ok;
	int rc;

	if (end == argv[1] || *end != '\0' || !(m > 0.0)) {
		shell_error(sh, "Usage: apisens cal <known mass in kg, > 0>");
		return -EINVAL;
	}
	K_SPINLOCK(&lock) {
		ok = have_r0;
		r0 = cal.r0;
	}
	if (!ok) {
		shell_error(sh, "Run apisens tare first, with the platform empty");
		return -EINVAL;
	}
	rc = read_raw(SAMPLES_PER_CAL, &r_ref);
	if (rc < 0) {
		shell_error(sh, "Read failed (%d): factor not changed", rc);
		return rc;
	}
	if (!weight_factor(r0, r_ref, m, &k)) {
		shell_error(sh, "Reading equals the tare: is the mass on the platform?");
		return -EINVAL;
	}
	rc = cal_store(r0, k);
	if (rc < 0) {
		shell_error(sh, "Could not save the factor (%d)", rc);
		return rc;
	}
	K_SPINLOCK(&lock) {
		cal.k = k;
		have_k = true;
	}
	shell_print(sh, "Factor saved: k = %.3f uV/kg (r_ref %.1f uV, m_ref %.3f kg)", k, r_ref, m);

	return 0;
}

static const char *const zero_names[] = { "idle", "measuring", "saved", "unstable", "cancelled",
					    "failed" };

/* apisens zero [start|cancel]: the same job the Raspberry starts over CoAPS */
static int cmd_zero(const struct shell *sh, size_t argc, char **argv)
{
	struct zero_status s;
	uint32_t id;

	if (argc > 1 && strcmp(argv[1], "start") == 0) {
		int rc = zero_start(&id);

		shell_print(sh, rc == 0 ? "Zero adjustment #%u started: keep the platform empty"
					: "Zero adjustment #%u already running", (unsigned int)id);
	} else if (argc > 1 && strcmp(argv[1], "cancel") == 0) {
		shell_print(sh, zero_cancel() ? "Cancel requested" : "Nothing running");
	} else if (argc > 1) {
		shell_error(sh, "Usage: apisens zero [start|cancel]");
		return -EINVAL;
	}
	s = zero_status_get();
	shell_print(sh, "zero #%u: %s, %u/%u windows (need %u), sd %.2f uV (max %.1f), trend %.2f uV (max %.1f)",
		    (unsigned int)s.id, zero_names[s.st], s.windows, s.max, s.need, (double)s.sd,
		    (double)s.sd_max, (double)s.trend, (double)s.trend_max);
	shell_print(sh, "tare: r0 %.2f uV in use (before the job %.2f, measured %.2f), k %.3f uV/kg",
		    s.r0, s.r0_prev, s.r0_new, s.k);

	return 0;
}

static int cmd_reset(const struct shell *sh, size_t argc, char **argv)
{
	reset_stats();
	shell_print(sh, "Counters zeroed");
	return 0;
}

static int cmd_log(const struct shell *sh, size_t argc, char **argv)
{
	if (strcmp(argv[1], "on") == 0) {
		log_samples = true;
	} else if (strcmp(argv[1], "off") == 0) {
		log_samples = false;
	} else {
		shell_error(sh, "Usage: apisens log on|off");
		return -EINVAL;
	}

	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(apisens_cmds,
	SHELL_CMD_ARG(stats, NULL, "Last weight, raw value, calibration and counters", cmd_stats,
		      1, 0),
	SHELL_CMD_ARG(raw, NULL, "Mean of 20 raw samples, in uV", cmd_raw, 1, 0),
	SHELL_CMD_ARG(tare, NULL, "Platform empty: save the zero (r0)", cmd_tare, 1, 0),
	SHELL_CMD_ARG(cal, NULL, "Known mass on the platform: save the factor (k): cal <kg>",
		      cmd_cal, 2, 0),
	SHELL_CMD_ARG(zero, NULL, "Zero adjustment with a stability check: zero [start|cancel]",
		      cmd_zero, 1, 1),
	SHELL_CMD_ARG(reset, NULL, "Zero the counters", cmd_reset, 1, 0),
	SHELL_CMD_ARG(log, NULL, "Print every reading: log on|off", cmd_log, 2, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(apisens, &apisens_cmds, "ApiSens weight node tools", NULL);
