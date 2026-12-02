/* Minimal CBOR decoder for the payloads ApiSens nodes send (docs/api.md):
 * one definite-length map whose keys are short text strings and whose values
 * are numbers (float16/32/64, unsigned or negative integers) or short text
 * strings. That is all /env/temp, /env/weight and /sys/health use, so a full
 * CBOR library is not needed. Anything else is rejected, never guessed.
 */
#ifndef APISENS_CBOR_H_
#define APISENS_CBOR_H_

#include <stddef.h>
#include <stdint.h>

#define AP_CBOR_MAX_KEY  15
#define AP_CBOR_MAX_TEXT 31

enum ap_cbor_type { AP_CBOR_NUMBER, AP_CBOR_TEXT };

struct ap_cbor_item {
	char key[AP_CBOR_MAX_KEY + 1];
	enum ap_cbor_type type;
	double num;                       /* valid when type == AP_CBOR_NUMBER */
	char text[AP_CBOR_MAX_TEXT + 1];  /* valid when type == AP_CBOR_TEXT */
};

enum ap_cbor_err {
	AP_CBOR_OK = 0,
	AP_CBOR_ERR_ARG = -1,       /* NULL pointer or zero capacity */
	AP_CBOR_ERR_TRUNCATED = -2, /* payload ends in the middle of an item */
	AP_CBOR_ERR_NOT_MAP = -3,   /* top level is not a definite-length map */
	AP_CBOR_ERR_TOO_MANY = -4,  /* more pairs than the caller's array holds */
	AP_CBOR_ERR_KEY = -5,       /* key is not a text string, or too long */
	AP_CBOR_ERR_VALUE = -6,     /* value type not supported, or text too long */
	AP_CBOR_ERR_TRAILING = -7,  /* bytes left after the map */
};

/* Decode buf[0..len) into items[0..cap). On success *n is the number of pairs. */
int ap_cbor_decode_map(const uint8_t *buf, size_t len, struct ap_cbor_item *items, size_t cap,
		       size_t *n);

/* Number stored under key; returns 0 and sets *v, or -1 if missing or not a number */
int ap_cbor_get_number(const struct ap_cbor_item *items, size_t n, const char *key, double *v);

const char *ap_cbor_strerror(int err);

#endif
