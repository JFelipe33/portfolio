#ifndef APP_H_
#define APP_H_

#include "node.h" /* firmware/common: what both nodes share */

/* What this node is, for the boot messages of common/src/main.c */
#define APP_NODE_KIND "weight"
#define APP_RESOURCE  "/env/weight"

/* Last weight that passed the checks */
struct reading {
	bool valid;     /* false until the first accepted reading (needs a calibration) */
	float kg;       /* mass on the platform */
	int64_t at_ms;  /* uptime when it was taken */
	uint32_t seq;   /* increments with every accepted reading */
};

struct reading reading_get(void);


/* «Ajustar cero» (E5): a new tare measured over several windows and saved only
 * if the zero is quiet and flat; the factor k is never touched (reading.c).
 */
enum zero_state {
	ZERO_IDLE = 0,      /* no adjustment since boot */
	ZERO_MEASURING = 1, /* collecting windows */
	ZERO_SAVED = 2,     /* new tare in flash and in use */
	ZERO_UNSTABLE = 3,  /* never settled within the time limit: previous tare kept */
	ZERO_CANCELLED = 4, /* cancelled before saving: previous tare kept */
	ZERO_FAILED = 5,    /* sensor read or flash write failed: previous tare kept */
};

struct zero_status {
	enum zero_state st;
	uint32_t id;      /* job number since boot (0 = none) */
	uint8_t windows;  /* windows measured in this job */
	uint8_t need;     /* quiet, flat windows needed */
	uint8_t max;      /* windows before giving up */
	float sd;         /* worst standard deviation of the last windows, uV */
	float trend;      /* spread of their means, uV */
	float sd_max, trend_max;
	double r0;        /* tare in use now */
	double r0_prev;   /* tare when the job started */
	double r0_new;    /* tare the job measured (saved only if st == ZERO_SAVED) */
	double k;         /* factor in use (unchanged by the job) */
	bool have_r0, have_k;
};

/* Modo Usuario (E6): save tare and factor together (one flash record) and use
 * them at once. -EINVAL for an unusable pair, -EBUSY during a zero job, or the
 * settings error. cal_changes() counts successful changes since boot.
 */
int cal_apply(double r0, double k);
uint32_t cal_changes(void);

/* Start a job. 0 when started, -EALREADY if one is running (*id = its number) */
int zero_start(uint32_t *id);
/* Cancel a running job (no effect otherwise). Returns true if one was running. */
bool zero_cancel(void);
struct zero_status zero_status_get(void);

#endif
