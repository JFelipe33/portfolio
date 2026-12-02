/* U-04 (MASTER §10): weight from raw readings and the factor.
 *
 * The vectors are synthetic (chosen by hand so the expected result is exact);
 * they test the arithmetic of MASTER §5, not the load cell.
 */
#include <math.h>
#include <zephyr/ztest.h>

#include "weight.h"

#define EPS 1e-9

ZTEST(weight, test_mean)
{
	const int32_t s[] = { 100, 200, 300, 400 };
	double m;

	zassert_true(weight_mean(s, ARRAY_SIZE(s), &m));
	zassert_within(m, 250.0, EPS);
}

ZTEST(weight, test_mean_negative_samples)
{
	const int32_t s[] = { -1500, -500 };
	double m;

	zassert_true(weight_mean(s, ARRAY_SIZE(s), &m));
	zassert_within(m, -1000.0, EPS);
}

ZTEST(weight, test_mean_rejects_empty)
{
	const int32_t s[] = { 1 };
	double m = 42.0;

	zassert_false(weight_mean(s, 0, &m));
	zassert_false(weight_mean(NULL, 1, &m));
	zassert_within(m, 42.0, EPS, "output must not change on error");
}

/* r0 = 1000, 2 kg gives 3000: k = (3000 - 1000) / 2 = 1000 per kg */
ZTEST(weight, test_factor)
{
	double k;

	zassert_true(weight_factor(1000.0, 3000.0, 2.0, &k));
	zassert_within(k, 1000.0, EPS);
}

/* A+/A- swapped: the reading falls with mass, k is negative, mass stays positive */
ZTEST(weight, test_factor_negative_sign)
{
	struct weight_cal cal = { .r0 = 1000.0 };
	double kg;

	zassert_true(weight_factor(1000.0, -1000.0, 2.0, &cal.k));
	zassert_within(cal.k, -1000.0, EPS);
	zassert_true(weight_mass(&cal, 0.0, &kg));
	zassert_within(kg, 1.0, EPS);
}

ZTEST(weight, test_factor_rejects_bad_input)
{
	double k = 7.0;

	zassert_false(weight_factor(1000.0, 3000.0, 0.0, &k), "m_ref = 0");
	zassert_false(weight_factor(1000.0, 3000.0, -1.0, &k), "m_ref < 0");
	zassert_false(weight_factor(1000.0, 1000.0, 2.0, &k), "reading equals the tare");
	zassert_false(weight_factor(1000.0, 3000.0, NAN, &k), "m_ref NaN");
	zassert_within(k, 7.0, EPS, "output must not change on error");
}

ZTEST(weight, test_mass)
{
	struct weight_cal cal = { .r0 = 1000.0, .k = 1000.0 };
	double kg;

	zassert_true(weight_mass(&cal, 1000.0, &kg));
	zassert_within(kg, 0.0, EPS, "tare reads 0 kg");
	zassert_true(weight_mass(&cal, 2000.0, &kg));
	zassert_within(kg, 1.0, EPS);
	zassert_true(weight_mass(&cal, 11000.0, &kg));
	zassert_within(kg, 10.0, EPS, "full scale of the 10 kg cell");
	zassert_true(weight_mass(&cal, 900.0, &kg));
	zassert_within(kg, -0.1, EPS, "below the tare: negative, the node's range check rejects it");
}

/* Round trip: calibrate with one mass, then read another */
ZTEST(weight, test_round_trip)
{
	struct weight_cal cal = { .r0 = -2345.5 };
	double kg;

	zassert_true(weight_factor(cal.r0, cal.r0 + 0.5 * 431.25, 0.5, &cal.k));
	zassert_true(weight_mass(&cal, cal.r0 + 3.2 * 431.25, &kg));
	zassert_within(kg, 3.2, 1e-9);
}

ZTEST(weight, test_mass_rejects_uncalibrated)
{
	struct weight_cal cal = { .r0 = 1000.0, .k = 0.0 };
	double kg = 5.0;

	zassert_false(weight_mass(&cal, 2000.0, &kg), "k = 0");
	zassert_false(weight_mass(NULL, 2000.0, &kg));
	zassert_within(kg, 5.0, EPS, "output must not change on error");
}

/* E5 «Ajustar cero»: window statistics */
ZTEST(weight, test_window_stats)
{
	const double x[] = { 40.0, 42.0, 44.0, 42.0 };
	struct weight_window w;

	zassert_true(weight_window_stats(x, ARRAY_SIZE(x), &w));
	zassert_within(w.mean, 42.0, EPS);
	zassert_within(w.sd, sqrt(2.0), EPS);
	zassert_false(weight_window_stats(x, 0, &w));
	zassert_false(weight_window_stats(NULL, 1, &w));
}

/* Quiet and flat: accepted, r0 = mean of the window means */
ZTEST(weight, test_zero_stable_accepts)
{
	const struct weight_window w[] = { { 50.0, 3.0 }, { 42.0, 0.5 }, { 42.5, 0.6 }, { 43.0, 0.4 } };
	double r0 = 0, sd, tr;

	zassert_true(weight_zero_stable(w, 4, 3, 2.0, 1.5, &r0, &sd, &tr),
		     "only the last 3 windows count");
	zassert_within(r0, 42.5, EPS);
	zassert_within(sd, 0.6, EPS);
	zassert_within(tr, 1.0, EPS);
}

/* Each window is quiet but the zero keeps sliding (the drift seen in I-02) */
ZTEST(weight, test_zero_stable_rejects_trend)
{
	const struct weight_window w[] = { { 40.0, 0.5 }, { 41.0, 0.5 }, { 42.0, 0.5 } };
	double r0 = 7.0, tr;

	zassert_false(weight_zero_stable(w, 3, 3, 2.0, 1.5, &r0, NULL, &tr));
	zassert_within(tr, 2.0, EPS);
	zassert_within(r0, 7.0, EPS, "r0 must not change when rejected");
}

/* Flat means but a noisy window (someone touching the platform) */
ZTEST(weight, test_zero_stable_rejects_noise)
{
	const struct weight_window w[] = { { 42.0, 0.5 }, { 42.2, 5.0 }, { 42.1, 0.5 } };
	double r0 = 7.0, sd;

	zassert_false(weight_zero_stable(w, 3, 3, 2.0, 1.5, &r0, &sd, NULL));
	zassert_within(sd, 5.0, EPS);
	zassert_within(r0, 7.0, EPS);
}

ZTEST(weight, test_zero_stable_needs_enough_windows)
{
	const struct weight_window w[] = { { 42.0, 0.5 }, { 42.0, 0.5 } };
	double r0 = 7.0;

	zassert_false(weight_zero_stable(w, 2, 3, 2.0, 1.5, &r0, NULL, NULL));
	zassert_false(weight_zero_stable(w, 2, 0, 2.0, 1.5, &r0, NULL, NULL));
	zassert_false(weight_zero_stable(NULL, 3, 3, 2.0, 1.5, &r0, NULL, NULL));
	zassert_within(r0, 7.0, EPS);
}

/* RF-12: 5 samples from a stuck-low DOUT arrive in well under 1 ms */
ZTEST(weight, test_samples_too_fast_detects_missing_sensor)
{
	zassert_true(weight_samples_too_fast(5, 400, WEIGHT_MIN_GAP_US), "4 gaps in 0.4 ms");
	zassert_true(weight_samples_too_fast(20, 5000, WEIGHT_MIN_GAP_US), "19 gaps in 5 ms");
}

/* A real HX711: 100 ms per sample at 10 Hz, 12.5 ms at 80 Hz; a stable or
 * near-zero value is not a reason to fail
 */
ZTEST(weight, test_samples_too_fast_accepts_real_sensor)
{
	zassert_false(weight_samples_too_fast(5, 4 * 100000, WEIGHT_MIN_GAP_US), "10 Hz");
	zassert_false(weight_samples_too_fast(5, 4 * 12500, WEIGHT_MIN_GAP_US), "80 Hz");
	zassert_false(weight_samples_too_fast(5, 4 * 6000, WEIGHT_MIN_GAP_US), "driver's 6 ms poll");
	zassert_false(weight_samples_too_fast(2, 10, WEIGHT_MIN_GAP_US), "one gap is not enough");
	zassert_false(weight_samples_too_fast(1, 0, WEIGHT_MIN_GAP_US));
}

ZTEST_SUITE(weight, NULL, NULL, NULL, NULL, NULL);
