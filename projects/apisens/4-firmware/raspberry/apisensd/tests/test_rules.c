/* U-03 (RF-13): threshold with hysteresis and rate of change. The last test is
 * the demo of MASTER §9: weight put on the mock-up hive raises the alert.
 */
#include "apisens/rules.h"
#include "minitest.h"

static enum ap_rule_change feed(const struct ap_rule *r, struct ap_rule_state *s, double t,
				double v)
{
	enum ap_rule_change c = AP_ALERT_NONE;

	CHECK_EQ_INT(ap_rule_eval(r, s, t, v, &c), 0);
	return c;
}

TEST(above_with_hysteresis)
{
	struct ap_rule r = { .type = AP_RULE_ABOVE, .limit = 36.0, .hysteresis = 0.5 };
	struct ap_rule_state s = { 0 };

	CHECK_EQ_INT(feed(&r, &s, 0, 35.0), AP_ALERT_NONE);
	CHECK_EQ_INT(feed(&r, &s, 5, 36.0), AP_ALERT_NONE);    /* equal is not above */
	CHECK_EQ_INT(feed(&r, &s, 10, 36.2), AP_ALERT_RAISED);
	CHECK_EQ_INT(feed(&r, &s, 15, 35.8), AP_ALERT_NONE);   /* inside the band: stays */
	CHECK_EQ_INT(feed(&r, &s, 20, 36.4), AP_ALERT_NONE);   /* no repeated raise */
	CHECK_EQ_INT(feed(&r, &s, 25, 35.5), AP_ALERT_CLEARED);
	CHECK_EQ_INT(feed(&r, &s, 30, 35.9), AP_ALERT_NONE);
	CHECK(!s.active);
}

TEST(below_with_hysteresis)
{
	struct ap_rule r = { .type = AP_RULE_BELOW, .limit = 10.0, .hysteresis = 1.0 };
	struct ap_rule_state s = { 0 };

	CHECK_EQ_INT(feed(&r, &s, 0, 12.0), AP_ALERT_NONE);
	CHECK_EQ_INT(feed(&r, &s, 5, 9.9), AP_ALERT_RAISED);
	CHECK_EQ_INT(feed(&r, &s, 10, 10.9), AP_ALERT_NONE);
	CHECK_EQ_INT(feed(&r, &s, 15, 11.0), AP_ALERT_CLEARED);
}

TEST(zero_hysteresis_flaps_as_configured)
{
	struct ap_rule r = { .type = AP_RULE_ABOVE, .limit = 1.0, .hysteresis = 0 };
	struct ap_rule_state s = { 0 };

	CHECK_EQ_INT(feed(&r, &s, 0, 1.1), AP_ALERT_RAISED);
	CHECK_EQ_INT(feed(&r, &s, 1, 1.0), AP_ALERT_CLEARED);
	CHECK_EQ_INT(feed(&r, &s, 2, 1.1), AP_ALERT_RAISED);
}

TEST(rate_within_window)
{
	/* 0.5 kg in 60 s raises; drops under 0.25 kg change in the window to clear */
	struct ap_rule r = { .type = AP_RULE_RATE, .limit = 0.5, .window_s = 60 };
	struct ap_rule_state s = { 0 };

	CHECK_EQ_INT(feed(&r, &s, 0, 2.00), AP_ALERT_NONE);
	CHECK_EQ_INT(feed(&r, &s, 30, 2.25), AP_ALERT_NONE);
	CHECK_EQ_INT(feed(&r, &s, 50, 2.55), AP_ALERT_RAISED); /* +0.55 kg in 50 s */
	CHECK_NEAR(s.last_change, 0.55, 1e-9);
	CHECK_EQ_INT(feed(&r, &s, 70, 2.55), AP_ALERT_NONE);   /* window [10,70]: +0.30 >= limit/2, stays */
	CHECK_NEAR(s.last_change, 0.30, 1e-9);
	CHECK_EQ_INT(feed(&r, &s, 100, 2.55), AP_ALERT_CLEARED); /* window [40,100]: 0 */
}

TEST(slow_drift_does_not_raise_rate)
{
	struct ap_rule r = { .type = AP_RULE_RATE, .limit = 0.5, .window_s = 60 };
	struct ap_rule_state s = { 0 };
	int raised = 0;

	for (int i = 0; i <= 120; i++) { /* +0.1 kg per minute for 10 min, a sample every 5 s */
		raised += feed(&r, &s, i * 5.0, 2.0 + i * 5.0 * 0.1 / 60) == AP_ALERT_RAISED;
	}
	CHECK_EQ_INT(raised, 0);
	CHECK(s.count <= AP_RULE_HISTORY);
}

TEST(rate_detects_drop_and_history_wraps)
{
	struct ap_rule r = { .type = AP_RULE_RATE, .limit = 1.0, .window_s = 1000 };
	struct ap_rule_state s = { 0 };

	for (int i = 0; i < 200; i++) { /* more samples than the history holds */
		feed(&r, &s, i, 5.0);
	}
	CHECK_EQ_INT(s.count, AP_RULE_HISTORY);
	CHECK_EQ_INT(feed(&r, &s, 200, 3.9), AP_ALERT_RAISED); /* -1.1 kg: a swarm leaving */
	CHECK_NEAR(s.last_change, -1.1, 1e-9);
}

TEST(invalid_rules_and_values)
{
	struct ap_rule bad_h = { .type = AP_RULE_ABOVE, .limit = 1, .hysteresis = -1 };
	struct ap_rule bad_w = { .type = AP_RULE_RATE, .limit = 1, .window_s = 0 };
	struct ap_rule bad_l = { .type = AP_RULE_RATE, .limit = 0, .window_s = 60 };
	struct ap_rule bad_t = { .type = (enum ap_rule_type)9, .limit = 1 };
	struct ap_rule ok = { .type = AP_RULE_ABOVE, .limit = 1 };
	struct ap_rule_state s = { 0 };
	enum ap_rule_change c;

	CHECK_EQ_INT(ap_rule_eval(&bad_h, &s, 0, 1, &c), -1);
	CHECK_EQ_INT(ap_rule_eval(&bad_w, &s, 0, 1, &c), -1);
	CHECK_EQ_INT(ap_rule_eval(&bad_l, &s, 0, 1, &c), -1);
	CHECK_EQ_INT(ap_rule_eval(&bad_t, &s, 0, 1, &c), -1);
	CHECK_EQ_INT(ap_rule_eval(&ok, &s, 0, NAN, &c), -1);   /* never decide on NaN */
	CHECK_EQ_INT(ap_rule_eval(&ok, NULL, 0, 1, &c), -1);
	CHECK_EQ_INT(ap_rule_eval(NULL, &s, 0, 1, &c), -1);
	CHECK_EQ_INT(ap_rule_eval(&ok, &s, 0, 1, NULL), -1);
	ap_rule_reset(&s);
	CHECK(!s.active && s.count == 0);
}

TEST(demo_weight_on_mockup)
{
	/* MASTER §9: put ~1 kg on the mock-up hive -> alert; once the weight has been
	 * steady for a whole window the alert clears (the new weight is the normal) */
	struct ap_rule r = { .type = AP_RULE_RATE, .limit = 0.5, .window_s = 60 };
	struct ap_rule_state s = { 0 };

	CHECK_EQ_INT(feed(&r, &s, 0, 1.20), AP_ALERT_NONE);
	CHECK_EQ_INT(feed(&r, &s, 5, 1.21), AP_ALERT_NONE);
	CHECK_EQ_INT(feed(&r, &s, 10, 2.22), AP_ALERT_RAISED);
	CHECK_EQ_INT(feed(&r, &s, 15, 2.21), AP_ALERT_NONE);
	CHECK_EQ_INT(feed(&r, &s, 80, 2.21), AP_ALERT_CLEARED);
}

int main(void)
{
	printf("U-03 rules\n");
	RUN(above_with_hysteresis);
	RUN(below_with_hysteresis);
	RUN(zero_hysteresis_flaps_as_configured);
	RUN(rate_within_window);
	RUN(slow_drift_does_not_raise_rate);
	RUN(rate_detects_drop_and_history_wraps);
	RUN(invalid_rules_and_values);
	RUN(demo_weight_on_mockup);
	return MT_REPORT("U-03");
}
