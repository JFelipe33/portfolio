/* rules (RF-13): configurable alert rules over one variable.
 *   ABOVE / BELOW: value crosses a limit; it clears only once the value is back
 *                  past limit -/+ hysteresis, so noise near the limit doesn't flap.
 *   RATE:          |value now - oldest value within window_s| >= limit; clears
 *                  when the change within the window drops below limit / 2.
 * The caller feeds accepted values in time order (monotonic seconds); each
 * call reports whether the alert was raised, cleared or stayed as it was.
 */
#ifndef APISENS_RULES_H_
#define APISENS_RULES_H_

#include <stdbool.h>
#include <stddef.h>

#define AP_RULE_HISTORY 64 /* RATE samples kept; at 1 per 5 s that is > 5 min */

enum ap_rule_type { AP_RULE_ABOVE, AP_RULE_BELOW, AP_RULE_RATE };

struct ap_rule {
	enum ap_rule_type type;
	double limit;      /* °C or kg; for RATE, the change that raises the alert */
	double hysteresis; /* ABOVE/BELOW only, >= 0 */
	double window_s;   /* RATE only, > 0 */
};

struct ap_rule_state {
	bool active;
	double last_change; /* RATE: change measured in the last evaluation */
	size_t head, count;
	double t[AP_RULE_HISTORY], v[AP_RULE_HISTORY];
};

enum ap_rule_change { AP_ALERT_NONE = 0, AP_ALERT_RAISED, AP_ALERT_CLEARED };

/* Returns -1 if the rule is invalid (bad type, negative hysteresis, window <= 0,
 * RATE limit <= 0), otherwise 0 and *chg.
 */
int ap_rule_eval(const struct ap_rule *rule, struct ap_rule_state *st, double now_s, double v,
		 enum ap_rule_change *chg);

void ap_rule_reset(struct ap_rule_state *st);

#endif
