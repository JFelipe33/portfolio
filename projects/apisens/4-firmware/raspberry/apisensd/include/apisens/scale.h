/* scale (E6): the arithmetic behind «Calibración de la báscula», with no I/O so
 * it is unit-tested (U-12, tests/test_scale.c).
 *
 *  - ap_stab: steadiness of a stream of samples, the same rule as the node's
 *    «Ajustar cero» (E5): samples are grouped in windows; the value is accepted
 *    when the last `need` windows are each quiet (standard deviation <= sd_max)
 *    and flat (max - min of their means <= trend_max). Gives up after max_win.
 *  - calibration: factor and mass from raw readings (MASTER §5).
 *  - ap_refmon: reference weight of the hive and the «cambio de peso» alert
 *    measured against it; before there is a reference, the one-time «Colmena
 *    colocada» hint.
 */
#ifndef APISENS_SCALE_H_
#define APISENS_SCALE_H_

#include <stdbool.h>
#include <stdint.h>

#define AP_STAB_MAX_N   16 /* samples per window */
#define AP_STAB_MAX_WIN 40

struct ap_stab {
	int win_n, need, max_win;
	double sd_max, trend_max;
	double buf[AP_STAB_MAX_N];
	int n_buf;
	double mean[AP_STAB_MAX_WIN], sd[AP_STAB_MAX_WIN];
	int n_win;
	double sd_worst, trend; /* of the last `need` windows (NAN before) */
	double value;           /* accepted value: mean of their means */
	int result;             /* 0 measuring, 1 stable, -1 gave up */
};

enum ap_stab_result { AP_STAB_MEASURING = 0, AP_STAB_STABLE = 1, AP_STAB_GAVE_UP = -1 };

/* 0, or -1 for bad parameters (win_n, need, max_win out of range) */
int ap_stab_init(struct ap_stab *s, int win_n, int need, int max_win, double sd_max,
		 double trend_max);
/* Add one new, valid sample. Returns the (possibly new) result. */
int ap_stab_add(struct ap_stab *s, double x);

/* k = (r_mass - r0) / m_kg; false if m_kg <= 0 or k ~ 0 */
bool ap_scale_factor(double r0, double r_mass, double m_kg, double *k);
/* kg = (r - r0) / k; false if k ~ 0 */
bool ap_scale_mass(double r0, double k, double r, double *kg);

/* Reference and alerts. Times are monotonic seconds. */
struct ap_refmon {
	bool have_ref;
	double ref_kg;
	bool placed_shown;   /* the «Colmena colocada» hint was given (persisted) */
	/* before a reference */
	bool have_base;
	double base_kg;      /* lowest weight seen while waiting for the hive */
	double above_since;  /* < 0: not above base + place_kg */
	/* with a reference */
	bool alert;          /* «cambio de peso» raised and not yet back in range */
	double out_since;    /* < 0: inside the band */
	double last_diff;
};

enum ap_ref_event { AP_REF_NONE = 0, AP_REF_PLACED, AP_REF_RAISED, AP_REF_CLEARED };

struct ap_ref_params {
	double dev_kg;       /* alert when |w - ref| > dev_kg ... */
	double hold_s;       /* ... for hold_s seconds; back in range = |w - ref| <= rearm * dev_kg */
	double rearm;        /* 0..1, hysteresis of the re-arm */
	double place_kg;     /* «Colmena colocada»: w - base >= place_kg ... */
	double place_hold_s; /* ... for place_hold_s seconds */
};

void ap_refmon_init(struct ap_refmon *m);
/* Forget timers (after a pause: wizard, learning, missing data) */
void ap_refmon_reset_timers(struct ap_refmon *m);
/* New reference: clears the alert and the timers */
void ap_refmon_set_ref(struct ap_refmon *m, double ref_kg);
/* One fresh reading. Returns an event to log/show (at most one per call). */
enum ap_ref_event ap_refmon_step(struct ap_refmon *m, const struct ap_ref_params *p, double now_s,
				 double w_kg);

#endif
