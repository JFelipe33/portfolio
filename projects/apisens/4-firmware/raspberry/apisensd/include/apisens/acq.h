/* acq: CoAP GET over DTLS-PSK to the nodes (libcoap 4.3.4, ADR-002).
 * One DTLS session per node is kept and reused while it works; a timeout or a
 * DTLS failure drops it, and the next request opens a new one. Every call
 * returns within timeout_ms: a node that is off never blocks apisensd (RF-12).
 */
#ifndef APISENS_ACQ_H_
#define APISENS_ACQ_H_

#include <stddef.h>
#include <stdint.h>

#define AP_ACQ_PORT_COAPS 5684
#define AP_ACQ_MAX_PAYLOAD 128

struct ap_acq; /* opaque */

enum ap_acq_status {
	AP_ACQ_RESPONSE = 0, /* a CoAP response arrived (any code) */
	AP_ACQ_TIMEOUT,      /* nothing within timeout_ms */
	AP_ACQ_DTLS_FAILED,  /* handshake refused (wrong key?) or session lost */
	AP_ACQ_ERROR,        /* local error: bad address, no memory, ... */
};

struct ap_acq_result {
	enum ap_acq_status status;
	int code_class, code_detail;      /* e.g. 2, 5 for 2.05 */
	uint8_t payload[AP_ACQ_MAX_PAYLOAD];
	size_t len;
	int has_max_age;
	uint32_t max_age_s;               /* CoAP default is 60 when absent */
	int content_format;               /* -1 if absent */
	double elapsed_ms;
};

/* identity and key: the PSK the nodes were built with (secrets.conf) */
int ap_acq_open(struct ap_acq **out, const char *identity, const uint8_t *key, size_t key_len);
void ap_acq_close(struct ap_acq *a);

/* GET coaps://[addr6]:port/path (path like "env/temp"). Returns 0 and fills
 * *res (check res->status), or -1 on a bad argument.
 */
int ap_acq_get(struct ap_acq *a, const char *addr6, uint16_t port, const char *path,
	       unsigned timeout_ms, struct ap_acq_result *res);

/* PUT with a CBOR body (Content-Format 60), same rules as ap_acq_get */
int ap_acq_put_cbor(struct ap_acq *a, const char *addr6, uint16_t port, const char *path,
		    const uint8_t *body, size_t len, unsigned timeout_ms, struct ap_acq_result *res);

/* Read a PSK file (the key alone; a trailing newline is ignored). 0 on success. */
int ap_acq_read_key(const char *path, uint8_t *key, size_t cap, size_t *len);

const char *ap_acq_status_str(enum ap_acq_status s);

#endif
