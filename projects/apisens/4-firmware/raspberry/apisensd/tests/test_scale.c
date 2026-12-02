/* U-12 (E6): steadiness, calibration arithmetic and reference/alerts of the
 * scale (src/scale.c). Synthetic vectors chosen so the expected result is exact.
 */
#include "minitest.h"

#include "apisens/scale.h"

TEST(stab_accepts_quiet_flat)
{
	struct ap_stab s;
	int r = 0;

	CHECK_EQ_INT(ap_stab_init(&s, 5, 3, 9, 2.0, 1.5), 0);
	/* window 1 noisy (placing the mass), then three quiet windows around 300 */
	const double w1[] = { 0, 150, 280, 310, 305 };

	for (int i = 0; i < 5; i++) {
		r = ap_stab_add(&s, w1[i]);
	}
	CHECK_EQ_INT(r, AP_STAB_MEASURING);
	for (int k = 0; k < 15 && r == AP_STAB_MEASURING; k++) {
		r = ap_stab_add(&s, 300.0 + (k % 2 ? 0.5 : -0.5));
	}
	CHECK_EQ_INT(r, AP_STAB_STABLE);
	CHECK_EQ_INT(s.n_win, 4); /* the noisy window is left out of the last three */
	CHECK_NEAR(s.value, 300.0, 0.2);
	CHECK(s.sd_worst <= 2.0);
}

TEST(stab_rejects_drift_and_gives_up)
{
	struct ap_stab s;
	int r = 0;

	CHECK_EQ_INT(ap_stab_init(&s, 5, 3, 6, 2.0, 1.5), 0);
	/* quiet inside each window but sliding 1 unit per sample: trend 10 per 2 windows */
	for (int i = 0; i < 30 && r == AP_STAB_MEASURING; i++) {
		r = ap_stab_add(&s, i * 1.0);
	}
	CHECK_EQ_INT(r, AP_STAB_GAVE_UP);
	CHECK_EQ_INT(s.n_win, 6);
	CHECK(s.trend > 1.5);
	CHECK(isnan(s.value));
}

TEST(stab_ignores_invalid_and_bad_params)
{
	struct ap_stab s;

	CHECK_EQ_INT(ap_stab_init(&s, 1, 3, 9, 2.0, 1.5), -1);
	CHECK_EQ_INT(ap_stab_init(&s, 5, 3, 2, 2.0, 1.5), -1);
	CHECK_EQ_INT(ap_stab_init(&s, 5, 3, 9, 0, 1.5), -1);
	CHECK_EQ_INT(ap_stab_init(&s, 5, 3, 9, 2.0, 1.5), 0);
	CHECK_EQ_INT(ap_stab_add(&s, NAN), AP_STAB_MEASURING);
	CHECK_EQ_INT(s.n_buf, 0); /* a missing reading is not a sample */
}

TEST(calibration_round_trip)
{
	double k, kg;

	/* r0 = -26, 0.806 kg reads 243 uV: k = 269 / 0.806 */
	CHECK(ap_scale_factor(-26.0, 243.0, 0.806, &k));
	CHECK_NEAR(k, 269.0 / 0.806, 1e-9);
	CHECK(ap_scale_mass(-26.0, k, -26.0 + 0.546 * k, &kg));
	CHECK_NEAR(kg, 0.546, 1e-12);
	CHECK(!ap_scale_factor(-26.0, -26.0, 0.806, &k)); /* nothing on the platform */
	CHECK(!ap_scale_factor(-26.0, 243.0, 0.0, &k));
	CHECK(!ap_scale_mass(0, 0, 1, &kg));
}

static const struct ap_ref_params P = { .dev_kg = 0.5, .hold_s = 60, .rearm = 0.8,
					.place_kg = 0.5, .place_hold_s = 20 };

TEST(placed_hint_once)
{
	struct ap_refmon m;

	ap_refmon_init(&m);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 0, 0.0), AP_REF_NONE);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 10, 0.8), AP_REF_NONE);   /* just placed */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 25, 0.81), AP_REF_NONE);  /* 15 s: not yet */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 31, 0.80), AP_REF_PLACED); /* sustained 21 s */
	CHECK(m.placed_shown);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 40, 0.0), AP_REF_NONE);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 41, 0.8), AP_REF_NONE);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 90, 0.8), AP_REF_NONE);   /* only once */
}

TEST(alert_add_and_remove_with_rearm)
{
	struct ap_refmon m;

	ap_refmon_init(&m);
	ap_refmon_set_ref(&m, 0.806);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 0, 0.81), AP_REF_NONE);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 5, 1.352), AP_REF_NONE);   /* +0.546 kg added */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 40, 1.35), AP_REF_NONE);   /* 35 s */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 66, 1.35), AP_REF_RAISED); /* 61 s */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 70, 1.35), AP_REF_NONE);   /* one alert per event */
	CHECK_NEAR(m.ref_kg, 0.806, 1e-12);                           /* reference kept */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 80, 0.81), AP_REF_CLEARED);
	/* a short excursion (less than hold_s) does not alert */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 90, 0.0), AP_REF_NONE);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 120, 0.8), AP_REF_NONE);
	/* removal sustained: alert */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 130, 0.0), AP_REF_NONE);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 191, 0.0), AP_REF_RAISED);
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 200, 0.35), AP_REF_NONE);  /* 0.456 > 0.4: still out */
	CHECK_EQ_INT(ap_refmon_step(&m, &P, 205, 0.5), AP_REF_CLEARED); /* 0.306 <= 0.4 */
}

/* E8: provisional values (salto > 0.5 kg en 30 s, mantenido 60 s) */
static const struct ap_wmon_params W = { .step_kg = 0.5, .jump_s = 30, .base_s = 20, .hold_s = 60,
					 .max_kg = 9.0, .max_hold_s = 10, .max_hyst_kg = 0.05,
					 .gap_s = 20 };

/* feed a reading every 5 s from t0 to t1 (inclusive) at a constant value; returns OR of events */
static int feed(struct ap_wmon *m, const struct ap_wmon_params *p, double t0, double t1, double w)
{
	int ev = 0;

	for (double t = t0; t <= t1; t += 5) {
		ev |= ap_wmon_step(m, p, t, w);
	}
	return ev;
}

TEST(gradual_gain_never_sudden)
{
	struct ap_wmon m;
	int ev = 0;

	ap_wmon_init(&m);
	/* +3 kg over 2 h, a reading every 5 s: 2 g per reading */
	for (int i = 0; i <= 1440; i++) {
		ev |= ap_wmon_step(&m, &W, i * 5.0, 3.0 + i * 3.0 / 1440); /* 3 -> 6 kg, under the maximum */
	}
	CHECK_EQ_INT(ev & (AP_WM_STEP_RAISED | AP_WM_OVER_RAISED), 0);
	CHECK(!m.step_alert);
}

TEST(gradual_gain_reaches_excess)
{
	struct ap_wmon m;
	int ev = 0, first_over = -1;

	ap_wmon_init(&m);
	for (int i = 0; i <= 1440; i++) { /* 8.5 -> 9.5 kg slowly */
		int e = ap_wmon_step(&m, &W, i * 5.0, 8.5 + i * 1.0 / 1440);

		if ((e & AP_WM_OVER_RAISED) && first_over < 0) {
			first_over = i;
		}
		ev |= e;
	}
	CHECK(ev & AP_WM_OVER_RAISED);
	CHECK_EQ_INT(ev & AP_WM_STEP_RAISED, 0);       /* gradual: no «cambio brusco» */
	CHECK(first_over > 720);                       /* only after crossing 9.0 kg */
	CHECK(m.over_alert);
	CHECK_EQ_INT(ap_wmon_step(&m, &W, 1441 * 5.0, 8.97) & AP_WM_OVER_CLEARED, 0); /* hysteresis */
	CHECK(ap_wmon_step(&m, &W, 1442 * 5.0, 8.9) & AP_WM_OVER_CLEARED);
}

TEST(sudden_rise_once_and_rearm)
{
	struct ap_wmon m;

	ap_wmon_init(&m);
	CHECK_EQ_INT(feed(&m, &W, 0, 120, 0.80), 0);
	CHECK_EQ_INT(feed(&m, &W, 125, 180, 1.35) & AP_WM_STEP_RAISED, 0); /* held 55 s: not yet */
	CHECK(ap_wmon_step(&m, &W, 185, 1.35) & AP_WM_STEP_RAISED);          /* 60 s */
	CHECK_EQ_INT(feed(&m, &W, 190, 400, 1.35) & AP_WM_STEP_RAISED, 0);  /* one alert per event */
	CHECK_NEAR(m.step_delta, 0.55, 1e-9);
	CHECK(ap_wmon_step(&m, &W, 405, 0.81) & AP_WM_STEP_CLEARED);         /* back in range */
	CHECK_EQ_INT(feed(&m, &W, 410, 600, 0.81) & AP_WM_STEP_RAISED, 0);  /* coming back is not a new event */
}

/* The reference is 0.8 kg; the hive gained slowly to 1.6 kg, then lost 0.6 kg at once
 * (a swarm): it is still above the reference, but the change is sudden
 */
TEST(sudden_drop_ending_above_reference)
{
	struct ap_wmon m;
	int ev = 0;

	ap_wmon_init(&m);
	for (int i = 0; i <= 720; i++) {
		ev |= ap_wmon_step(&m, &W, i * 5.0, 0.8 + i * 0.8 / 720);
	}
	CHECK_EQ_INT(ev, 0);
	ev = feed(&m, &W, 3605, 3700, 1.0);
	CHECK(ev & AP_WM_STEP_RAISED);
	CHECK(m.step_delta < -0.5);
	CHECK(1.0 > 0.8); /* ends above the reference: the band around the reference would not see it */
}

TEST(short_peaks_ignored)
{
	struct ap_wmon m;
	int ev;

	ap_wmon_init(&m);
	ev = feed(&m, &W, 0, 120, 0.8);
	ev |= feed(&m, &W, 125, 150, 1.6);   /* someone leans on it for 30 s */
	ev |= feed(&m, &W, 155, 400, 0.8);
	ev |= feed(&m, &W, 405, 425, 0.1);   /* lifted for 25 s */
	ev |= feed(&m, &W, 430, 700, 0.8);
	CHECK_EQ_INT(ev, 0);
	CHECK(!m.step_alert);
}

TEST(lost_readings_no_false_alert)
{
	struct ap_wmon m;
	int ev;

	ap_wmon_init(&m);
	ev = feed(&m, &W, 0, 120, 0.8);
	ev |= feed(&m, &W, 125, 150, 1.6);     /* jump starts... */
	/* ...then no readings for 2 minutes (sensor lost) */
	ev |= feed(&m, &W, 275, 400, 1.6);     /* back at another level: no comparison across the gap */
	CHECK_EQ_INT(ev & AP_WM_STEP_RAISED, 0);
	CHECK(!m.step_pending);
	/* after the gap, the history rebuilds and real changes are seen again */
	ev = feed(&m, &W, 405, 500, 0.9);
	CHECK(ev & AP_WM_STEP_RAISED);
}

TEST(excess_and_sudden_together)
{
	struct ap_wmon m;
	struct ap_wmon_params p = W;
	int ev;

	p.max_kg = 1.0; /* temporary limit, as in the bench test */
	ap_wmon_init(&m);
	CHECK_EQ_INT(feed(&m, &W, 0, 120, 0.8), 0);
	ev = feed(&m, &p, 125, 190, 1.35);
	CHECK(ev & AP_WM_OVER_RAISED);
	CHECK(ev & AP_WM_STEP_RAISED);
	CHECK(m.over_alert && m.step_alert);
}

/* Without a reference (new kit or after a factory reset): «Exceso de peso» works,
 * «Cambio brusco» stays off; with the reference it works again
 */
TEST(no_reference_only_excess)
{
	struct ap_wmon m;
	struct ap_wmon_params p = W;
	int ev;

	p.step_off = true;
	p.max_kg = 1.0;
	ap_wmon_init(&m);
	ev = feed(&m, &p, 0, 120, 0.2);
	ev |= feed(&m, &p, 125, 300, 1.4);              /* +1.2 kg at once, above the 1.0 kg limit */
	CHECK(ev & AP_WM_OVER_RAISED);
	CHECK_EQ_INT(ev & AP_WM_STEP_RAISED, 0);
	CHECK(m.over_alert && !m.step_alert);
	CHECK(feed(&m, &p, 305, 320, 0.2) & AP_WM_OVER_CLEARED);
	p.step_off = false;                             /* reference set */
	ap_wmon_ack_step(&m);
	ev = feed(&m, &p, 325, 450, 0.2);
	ev |= feed(&m, &p, 455, 600, 0.9);              /* +0.7 kg at once, under the limit */
	CHECK(ev & AP_WM_STEP_RAISED);
	CHECK_EQ_INT(ev & AP_WM_OVER_RAISED, 0);
}

int main(void)
{
	printf("U-12 scale (calibracion y referencia)\n");
	RUN(stab_accepts_quiet_flat);
	RUN(stab_rejects_drift_and_gives_up);
	RUN(stab_ignores_invalid_and_bad_params);
	RUN(calibration_round_trip);
	RUN(placed_hint_once);
	RUN(alert_add_and_remove_with_rearm);
	RUN(gradual_gain_never_sudden);
	RUN(gradual_gain_reaches_excess);
	RUN(sudden_rise_once_and_rearm);
	RUN(sudden_drop_ending_above_reference);
	RUN(short_peaks_ignored);
	RUN(lost_readings_no_false_alert);
	RUN(excess_and_sudden_together);
	RUN(no_reference_only_excess);
	return MT_REPORT("U-12");
}
