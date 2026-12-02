/* validate (RF-12): tell an invalid value, a stale value and an unreachable
 * node apart, without blocking. Times are seconds on a monotonic clock
 * (CLOCK_MONOTONIC), so a wall-clock jump never makes data look fresh.
 */
#ifndef APISENS_VALIDATE_H_
#define APISENS_VALIDATE_H_

#include <stdbool.h>
#include <stdint.h>

struct ap_range {
	double min, max; /* inclusive */
};

/* Plausible ranges on the Pi; the nodes filter too (api.md) */
#define AP_RANGE_TEMP   ((struct ap_range){ -20.0, 70.0 })  /* °C, inside a hive */
#define AP_RANGE_WEIGHT ((struct ap_range){ -1.0, 12.0 })   /* kg, 10 kg cell + 20 % */

enum ap_verdict {
	AP_VALID = 0,
	AP_INVALID,   /* NaN or infinite */
	AP_OUT_OF_RANGE,
};

enum ap_verdict ap_validate_value(double v, struct ap_range r);

/* A value received at recv_s with CoAP Max-Age max_age_s is fresh while
 * now_s - recv_s <= max_age_s. A clock that goes backwards counts as stale.
 */
bool ap_is_fresh(double recv_s, uint32_t max_age_s, double now_s);

/* What came back for one request to a node */
enum ap_resp {
	AP_RESP_OK,          /* 2.05 with a valid value */
	AP_RESP_UNAVAILABLE, /* 5.03: node reachable, no fresh reading */
	AP_RESP_TIMEOUT,     /* no answer at all */
	AP_RESP_BAD,         /* answered, but undecodable or invalid value */
};

enum ap_node_state {
	AP_NODE_UNKNOWN = 0, /* nothing yet since start */
	AP_NODE_OK,
	AP_NODE_NO_DATA,     /* reachable, but its sensor gives nothing usable */
	AP_NODE_UNREACHABLE, /* timeouts in a row >= limit */
};

struct ap_node_health {
	enum ap_node_state state;
	unsigned timeouts_in_row;
	double last_ok_s; /* monotonic time of the last AP_RESP_OK, 0 if none */
};

/* Feed one result; returns true when the state changed (worth an event).
 * timeout_limit is how many timeouts in a row make the node unreachable (>= 1).
 */
bool ap_node_update(struct ap_node_health *h, enum ap_resp r, double now_s,
		    unsigned timeout_limit);

const char *ap_node_state_str(enum ap_node_state s);

#endif
