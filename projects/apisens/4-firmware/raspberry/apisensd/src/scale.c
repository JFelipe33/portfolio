/* See include/apisens/scale.h */
#include <math.h>
#include <string.h>

#include "apisens/scale.h"

#define K_MIN 1e-6

int ap_stab_init(struct ap_stab *s, int win_n, int need, int max_win, double sd_max,
		 double trend_max)
{
	if (s == NULL || win_n < 2 || win_n > AP_STAB_MAX_N || need < 1 || max_win < need ||
	    max_win > AP_STAB_MAX_WIN || !(sd_max > 0) || !(trend_max > 0)) {
		return -1;
	}
	memset(s, 0, sizeof(*s));
	s->win_n = win_n;
	s->need = need;
	s->max_win = max_win;
	s->sd_max = sd_max;
	s->trend_max = trend_max;
	s->sd_worst = NAN;
	s->trend = NAN;
	s->value = NAN;
	return 0;
}

int ap_stab_add(struct ap_stab *s, double x)
{
	double m = 0, sq = 0, lo, hi, worst = 0, sum = 0;
	int first;

	if (s->result != AP_STAB_MEASURING || !isfinite(x)) {
		return s->result;
	}
	s->buf[s->n_buf++] = x;
	if (s->n_buf < s->win_n) {
		return s->result;
	}
	for (int i = 0; i < s->n_buf; i++) {
		m += s->buf[i];
	}
	m /= s->n_buf;
	for (int i = 0; i < s->n_buf; i++) {
		sq += (s->buf[i] - m) * (s->buf[i] - m);
	}
	s->mean[s->n_win] = m;
	s->sd[s->n_win] = sqrt(sq / s->n_buf);
	s->n_win++;
	s->n_buf = 0;

	if (s->n_win < s->need) {
		return s->result;
	}
	first = s->n_win - s->need;
	lo = hi = s->mean[first];
	for (int i = first; i < s->n_win; i++) {
		lo = fmin(lo, s->mean[i]);
		hi = fmax(hi, s->mean[i]);
		worst = fmax(worst, s->sd[i]);
		sum += s->mean[i];
	}
	s->sd_worst = worst;
	s->trend = hi - lo;
	if (worst <= s->sd_max && hi - lo <= s->trend_max) {
		s->value = sum / s->need;
		s->result = AP_STAB_STABLE;
	} else if (s->n_win >= s->max_win) {
		s->result = AP_STAB_GAVE_UP;
	}
	return s->result;
}

bool ap_scale_factor(double r0, double r_mass, double m_kg, double *k)
{
	double f;

	if (k == NULL || !(m_kg > 0) || !isfinite(r0) || !isfinite(r_mass)) {
		return false;
	}
	f = (r_mass - r0) / m_kg;
	if (fabs(f) < K_MIN) {
		return false;
	}
	*k = f;
	return true;
}

bool ap_scale_mass(double r0, double k, double r, double *kg)
{
	if (kg == NULL || !isfinite(k) || fabs(k) < K_MIN || !isfinite(r0) || !isfinite(r)) {
		return false;
	}
	*kg = (r - r0) / k;
	return true;
}

void ap_refmon_init(struct ap_refmon *m)
{
	memset(m, 0, sizeof(*m));
	m->above_since = -1;
	m->out_since = -1;
	m->last_diff = NAN;
}

void ap_refmon_reset_timers(struct ap_refmon *m)
{
	m->above_since = -1;
	m->out_since = -1;
}

void ap_refmon_set_ref(struct ap_refmon *m, double ref_kg)
{
	m->have_ref = true;
	m->ref_kg = ref_kg;
	m->alert = false;
	m->last_diff = 0;
	ap_refmon_reset_timers(m);
}

enum ap_ref_event ap_refmon_step(struct ap_refmon *m, const struct ap_ref_params *p, double now_s,
				 double w)
{
	if (!isfinite(w)) {
		return AP_REF_NONE;
	}
	if (!m->have_ref) {
		if (!m->have_base || w < m->base_kg) {
			m->have_base = true;
			m->base_kg = w;
		}
		if (w - m->base_kg >= p->place_kg) {
			if (m->above_since < 0) {
				m->above_since = now_s;
			}
			if (!m->placed_shown && now_s - m->above_since >= p->place_hold_s) {
				m->placed_shown = true;
				return AP_REF_PLACED;
			}
		} else {
			m->above_since = -1;
		}
		return AP_REF_NONE;
	}

	double d = w - m->ref_kg;

	m->last_diff = d;
	if (m->alert) {
		if (fabs(d) <= p->rearm * p->dev_kg) {
			m->alert = false;
			m->out_since = -1;
			return AP_REF_CLEARED;
		}
		return AP_REF_NONE;
	}
	if (fabs(d) > p->dev_kg) {
		if (m->out_since < 0) {
			m->out_since = now_s;
		}
		if (now_s - m->out_since >= p->hold_s) {
			m->alert = true;
			return AP_REF_RAISED;
		}
	} else {
		m->out_since = -1;
	}
	return AP_REF_NONE;
}
