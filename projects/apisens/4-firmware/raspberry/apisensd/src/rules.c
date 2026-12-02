#include <math.h>
#include <string.h>

#include "apisens/rules.h"

void ap_rule_reset(struct ap_rule_state *st)
{
	if (st != NULL) {
		memset(st, 0, sizeof(*st));
	}
}

static bool rule_ok(const struct ap_rule *r)
{
	if (r == NULL || !isfinite(r->limit)) {
		return false;
	}
	switch (r->type) {
	case AP_RULE_ABOVE:
	case AP_RULE_BELOW:
		return isfinite(r->hysteresis) && r->hysteresis >= 0;
	case AP_RULE_RATE:
		return r->limit > 0 && isfinite(r->window_s) && r->window_s > 0;
	default:
		return false;
	}
}

/* Keep (t, v); drop samples older than the window. Returns the change between
 * v and the oldest sample still inside the window (0 if it is the only one).
 */
static double rate_push(struct ap_rule_state *st, double window_s, double t, double v)
{
	size_t tail;

	if (st->count == AP_RULE_HISTORY) { /* full: forget the oldest */
		st->head = (st->head + 1) % AP_RULE_HISTORY;
		st->count--;
	}
	tail = (st->head + st->count) % AP_RULE_HISTORY;
	st->t[tail] = t;
	st->v[tail] = v;
	st->count++;

	while (st->count > 1 && t - st->t[st->head] > window_s) {
		st->head = (st->head + 1) % AP_RULE_HISTORY;
		st->count--;
	}
	return v - st->v[st->head];
}

int ap_rule_eval(const struct ap_rule *rule, struct ap_rule_state *st, double now_s, double v,
		 enum ap_rule_change *chg)
{
	bool was, now;

	if (!rule_ok(rule) || st == NULL || chg == NULL || !isfinite(v)) {
		return -1;
	}
	was = st->active;
	now = was;

	switch (rule->type) {
	case AP_RULE_ABOVE:
		now = was ? v > rule->limit - rule->hysteresis : v > rule->limit;
		break;
	case AP_RULE_BELOW:
		now = was ? v < rule->limit + rule->hysteresis : v < rule->limit;
		break;
	case AP_RULE_RATE:
		st->last_change = rate_push(st, rule->window_s, now_s, v);
		now = was ? fabs(st->last_change) >= rule->limit / 2 : fabs(st->last_change) >= rule->limit;
		break;
	}

	st->active = now;
	*chg = now == was ? AP_ALERT_NONE : now ? AP_ALERT_RAISED : AP_ALERT_CLEARED;
	return 0;
}
