#include <math.h>
#include <stddef.h>

#include "apisens/validate.h"

enum ap_verdict ap_validate_value(double v, struct ap_range r)
{
	if (!isfinite(v)) {
		return AP_INVALID;
	}
	return (v < r.min || v > r.max) ? AP_OUT_OF_RANGE : AP_VALID;
}

bool ap_is_fresh(double recv_s, uint32_t max_age_s, double now_s)
{
	double age = now_s - recv_s;

	return age >= 0 && age <= (double)max_age_s;
}

bool ap_node_update(struct ap_node_health *h, enum ap_resp r, double now_s,
		    unsigned timeout_limit)
{
	enum ap_node_state before;

	if (h == NULL) {
		return false;
	}
	before = h->state;
	if (timeout_limit == 0) {
		timeout_limit = 1;
	}

	switch (r) {
	case AP_RESP_OK:
		h->timeouts_in_row = 0;
		h->last_ok_s = now_s;
		h->state = AP_NODE_OK;
		break;
	case AP_RESP_UNAVAILABLE:
	case AP_RESP_BAD:
		h->timeouts_in_row = 0; /* it answered: it is reachable */
		h->state = AP_NODE_NO_DATA;
		break;
	case AP_RESP_TIMEOUT:
		if (h->timeouts_in_row < timeout_limit) {
			h->timeouts_in_row++;
		}
		if (h->timeouts_in_row >= timeout_limit) {
			h->state = AP_NODE_UNREACHABLE;
		}
		break;
	}
	return h->state != before;
}

const char *ap_node_state_str(enum ap_node_state s)
{
	switch (s) {
	case AP_NODE_UNKNOWN: return "unknown";
	case AP_NODE_OK: return "ok";
	case AP_NODE_NO_DATA: return "no_data";
	case AP_NODE_UNREACHABLE: return "unreachable";
	default: return "?";
	}
}
