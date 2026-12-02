#include <math.h>

#include "weight.h"

bool weight_mean(const int32_t *samples, size_t n, double *mean)
{
	double sum = 0.0;

	if (samples == NULL || n == 0 || mean == NULL) {
		return false;
	}
	for (size_t i = 0; i < n; i++) {
		sum += samples[i];
	}
	*mean = sum / (double)n;

	return true;
}

bool weight_factor(double r0, double r_ref, double m_ref_kg, double *k)
{
	double f;

	if (k == NULL || !(m_ref_kg > 0.0)) {
		return false;
	}
	f = (r_ref - r0) / m_ref_kg;
	if (fabs(f) < WEIGHT_K_MIN) {
		return false;
	}
	*k = f;

	return true;
}

bool weight_mass(const struct weight_cal *cal, double r, double *kg)
{
	if (cal == NULL || kg == NULL || fabs(cal->k) < WEIGHT_K_MIN) {
		return false;
	}
	*kg = (r - cal->r0) / cal->k;

	return true;
}

bool weight_samples_too_fast(size_t n, uint32_t elapsed_us, uint32_t min_gap_us)
{
	if (n < 3) {
		return false; /* the first sample can be ready at once: need two gaps */
	}

	return (uint64_t)elapsed_us < (uint64_t)(n - 1) * min_gap_us;
}

bool weight_window_stats(const double *x, size_t n, struct weight_window *w)
{
	double sum = 0.0, sq = 0.0, m;

	if (x == NULL || n == 0 || w == NULL) {
		return false;
	}
	for (size_t i = 0; i < n; i++) {
		sum += x[i];
	}
	m = sum / (double)n;
	for (size_t i = 0; i < n; i++) {
		sq += (x[i] - m) * (x[i] - m);
	}
	w->mean = m;
	w->sd = sqrt(sq / (double)n);

	return true;
}

bool weight_zero_stable(const struct weight_window *w, size_t count, size_t n, double sd_max,
			double trend_max, double *r0, double *sd_worst, double *trend)
{
	double lo, hi, sum = 0.0, worst = 0.0;
	const struct weight_window *last;

	if (w == NULL || n == 0 || count < n) {
		return false;
	}
	last = &w[count - n];
	lo = hi = last[0].mean;
	for (size_t i = 0; i < n; i++) {
		lo = fmin(lo, last[i].mean);
		hi = fmax(hi, last[i].mean);
		worst = fmax(worst, last[i].sd);
		sum += last[i].mean;
	}
	if (sd_worst != NULL) {
		*sd_worst = worst;
	}
	if (trend != NULL) {
		*trend = hi - lo;
	}
	if (worst > sd_max || hi - lo > trend_max) {
		return false;
	}
	if (r0 != NULL) {
		*r0 = sum / (double)n;
	}

	return true;
}
