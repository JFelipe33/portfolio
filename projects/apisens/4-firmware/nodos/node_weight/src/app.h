#ifndef APP_H_
#define APP_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/net/coap.h>
#include <zephyr/net/coap_service.h>

/* Start a response to req: piggybacked ACK for a CON request, NON otherwise */
int response_init(struct coap_packet *rsp, uint8_t *buf, size_t size,
		  const struct coap_packet *req, uint8_t code);

/* Peer address as text, for logs */
const char *peer_str(const struct net_sockaddr *addr, char *buf, size_t size);

/* Last weight that passed the checks */
struct reading {
	bool valid;     /* false until the first accepted reading (needs a calibration) */
	float kg;       /* mass on the platform */
	int64_t at_ms;  /* uptime when it was taken */
	uint32_t seq;   /* increments with every accepted reading */
};

struct reading reading_get(void);

/* Name of the sensor in the devicetree */
const char *reading_sensor_name(void);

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

/* From lab8_golden (MASTER §15.16) */

/* Failed DTLS handshakes since boot (dtls_stats.c) */
uint32_t dtls_handshakes_failed(void);

/* Answers 4.29 when the peer is over its request budget: 0 when the request may
 * go on, 1 when the 4.29 was sent, negative on error (rate_limit.c)
 */
int rate_limit_check(struct coap_resource *res, const struct coap_packet *req,
		     struct net_sockaddr *addr, net_socklen_t addr_len);

/* Task watchdog (watchdog.c) */
int watchdog_start(void);
void watchdog_feed_sampler(void);

/* ApiSens: alert from apisensd shown on the LED (alert.c, ADR-013) */
#define APP_COAP_SERVICE apisens
bool alert_is_active(void);
bool alert_blink_phase(void);
void led_refresh(void); /* main.c: redraw the LED (role colour, or the alert blink) */
/* gateway.c: no request from the Raspberry for a while -> fast red blink */
void gateway_seen(void);
bool gateway_lost(void);
bool gateway_blink_phase(void);

#endif
