#ifndef APP_H_
#define APP_H_

#include "node.h" /* firmware/common: what both nodes share */

/* What this node is, for the boot messages of common/src/main.c */
#define APP_NODE_KIND "temperature"
#define APP_RESOURCE  "/env/temp"

/* Last reading that passed the plausibility checks */
struct reading {
	bool valid;     /* false until the first accepted reading */
	float t;        /* °C */
	int64_t at_ms;  /* uptime when it was taken */
	uint32_t seq;   /* increments with every accepted reading */
};

struct reading reading_get(void);

#endif
