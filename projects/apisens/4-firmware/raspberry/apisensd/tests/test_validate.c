/* U-02 (RF-12): range, freshness (Max-Age) and node state. The sequences
 * reproduce what was seen from the Pi in F4 (27 nov): 2.05 with Max-Age
 * counting down, 5.03 after 60 s without a reading, timeouts with the node off.
 */
#include "apisens/validate.h"
#include "minitest.h"

TEST(value_ranges)
{
	CHECK_EQ_INT(ap_validate_value(23.75, AP_RANGE_TEMP), AP_VALID);
	CHECK_EQ_INT(ap_validate_value(-20.0, AP_RANGE_TEMP), AP_VALID); /* bounds inclusive */
	CHECK_EQ_INT(ap_validate_value(70.0, AP_RANGE_TEMP), AP_VALID);
	CHECK_EQ_INT(ap_validate_value(70.01, AP_RANGE_TEMP), AP_OUT_OF_RANGE);
	CHECK_EQ_INT(ap_validate_value(85.0, AP_RANGE_TEMP), AP_OUT_OF_RANGE); /* DS18B20 power-on value */
	CHECK_EQ_INT(ap_validate_value(-127.0, AP_RANGE_TEMP), AP_OUT_OF_RANGE);
	CHECK_EQ_INT(ap_validate_value(2.5, AP_RANGE_WEIGHT), AP_VALID);
	CHECK_EQ_INT(ap_validate_value(-1.5, AP_RANGE_WEIGHT), AP_OUT_OF_RANGE);
	CHECK_EQ_INT(ap_validate_value(12.5, AP_RANGE_WEIGHT), AP_OUT_OF_RANGE);
	CHECK_EQ_INT(ap_validate_value(NAN, AP_RANGE_TEMP), AP_INVALID);
	CHECK_EQ_INT(ap_validate_value(INFINITY, AP_RANGE_WEIGHT), AP_INVALID);
	CHECK_EQ_INT(ap_validate_value(-INFINITY, AP_RANGE_WEIGHT), AP_INVALID);
}

TEST(freshness_follows_max_age)
{
	CHECK(ap_is_fresh(100.0, 60, 100.0));
	CHECK(ap_is_fresh(100.0, 60, 160.0));  /* exactly Max-Age old */
	CHECK(!ap_is_fresh(100.0, 60, 160.5));
	CHECK(ap_is_fresh(100.0, 1, 101.0));   /* the 12:58:19 response, Max-Age 1 s */
	CHECK(!ap_is_fresh(100.0, 1, 102.0));
	CHECK(!ap_is_fresh(100.0, 0, 100.1));
	CHECK(!ap_is_fresh(100.0, 60, 99.0));  /* clock went backwards: not trusted */
}

TEST(node_reaches_unreachable_after_limit)
{
	struct ap_node_health h = { 0 };

	CHECK_EQ_INT(h.state, AP_NODE_UNKNOWN);
	CHECK(ap_node_update(&h, AP_RESP_OK, 10.0, 3));
	CHECK_EQ_INT(h.state, AP_NODE_OK);
	CHECK_NEAR(h.last_ok_s, 10.0, 0);
	CHECK(!ap_node_update(&h, AP_RESP_TIMEOUT, 15.0, 3));
	CHECK(!ap_node_update(&h, AP_RESP_TIMEOUT, 20.0, 3));
	CHECK_EQ_INT(h.state, AP_NODE_OK);                     /* 2 timeouts: still ok */
	CHECK(ap_node_update(&h, AP_RESP_TIMEOUT, 25.0, 3));
	CHECK_EQ_INT(h.state, AP_NODE_UNREACHABLE);
	CHECK(!ap_node_update(&h, AP_RESP_TIMEOUT, 30.0, 3));  /* no repeated event */
	CHECK_EQ_INT(h.timeouts_in_row, 3);                    /* saturates */
	CHECK(ap_node_update(&h, AP_RESP_OK, 35.0, 3));        /* back */
	CHECK_EQ_INT(h.state, AP_NODE_OK);
	CHECK_EQ_INT(h.timeouts_in_row, 0);
	CHECK_NEAR(h.last_ok_s, 35.0, 0);
}

TEST(no_data_is_not_unreachable)
{
	struct ap_node_health h = { 0 };

	ap_node_update(&h, AP_RESP_OK, 1.0, 3);
	CHECK(ap_node_update(&h, AP_RESP_UNAVAILABLE, 2.0, 3)); /* 5.03 */
	CHECK_EQ_INT(h.state, AP_NODE_NO_DATA);
	CHECK_NEAR(h.last_ok_s, 1.0, 0);                        /* not overwritten */
	ap_node_update(&h, AP_RESP_TIMEOUT, 3.0, 3);
	ap_node_update(&h, AP_RESP_TIMEOUT, 4.0, 3);
	CHECK(!ap_node_update(&h, AP_RESP_BAD, 5.0, 3));        /* answered again: reset */
	CHECK_EQ_INT(h.timeouts_in_row, 0);
	CHECK_EQ_INT(h.state, AP_NODE_NO_DATA);
}

TEST(limit_and_null_edge_cases)
{
	struct ap_node_health h = { 0 };

	CHECK(ap_node_update(&h, AP_RESP_TIMEOUT, 1.0, 0)); /* limit 0 behaves as 1 */
	CHECK_EQ_INT(h.state, AP_NODE_UNREACHABLE);
	CHECK(!ap_node_update(NULL, AP_RESP_OK, 1.0, 3));
	CHECK_STR(ap_node_state_str(AP_NODE_UNREACHABLE), "unreachable");
	CHECK_STR(ap_node_state_str(AP_NODE_NO_DATA), "no_data");
}

int main(void)
{
	printf("U-02 validate\n");
	RUN(value_ranges);
	RUN(freshness_follows_max_age);
	RUN(node_reaches_unreachable_after_limit);
	RUN(no_data_is_not_unreachable);
	RUN(limit_and_null_edge_cases);
	return MT_REPORT("U-02");
}
