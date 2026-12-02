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

int main(void)
{
	printf("U-12 scale (calibracion y referencia)\n");
	RUN(stab_accepts_quiet_flat);
	RUN(stab_rejects_drift_and_gives_up);
	RUN(stab_ignores_invalid_and_bad_params);
	RUN(calibration_round_trip);
	RUN(placed_hint_once);
	RUN(alert_add_and_remove_with_rearm);
	return MT_REPORT("U-12");
}
