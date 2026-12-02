/* See include/apisens/cbor.h. RFC 8949: each item starts with a byte whose top
 * 3 bits are the major type and low 5 bits the "additional information".
 */
#include <math.h>
#include <string.h>

#include "apisens/cbor.h"

struct reader {
	const uint8_t *p;
	size_t left;
};

static int take(struct reader *r, size_t k, const uint8_t **out)
{
	if (r->left < k) {
		return AP_CBOR_ERR_TRUNCATED;
	}
	*out = r->p;
	r->p += k;
	r->left -= k;
	return AP_CBOR_OK;
}

/* Argument of a head: value in the low 5 bits, or 1/2/4/8 bytes after it */
static int read_arg(struct reader *r, uint8_t info, uint64_t *arg)
{
	const uint8_t *b;
	size_t k;
	int e;

	if (info < 24) {
		*arg = info;
		return AP_CBOR_OK;
	}
	switch (info) {
	case 24: k = 1; break;
	case 25: k = 2; break;
	case 26: k = 4; break;
	case 27: k = 8; break;
	default: return AP_CBOR_ERR_VALUE; /* 28-30 reserved, 31 indefinite length */
	}
	if ((e = take(r, k, &b)) != AP_CBOR_OK) {
		return e;
	}
	*arg = 0;
	for (size_t i = 0; i < k; i++) {
		*arg = (*arg << 8) | b[i];
	}
	return AP_CBOR_OK;
}

static double half_to_double(uint16_t h)
{
	int e = (h >> 10) & 0x1F;
	double f = h & 0x3FF;
	double v;

	if (e == 0) {
		v = ldexp(f, -24);
	} else if (e == 31) {
		v = f == 0 ? INFINITY : NAN;
	} else {
		v = ldexp(f + 1024, e - 25);
	}
	return (h & 0x8000) ? -v : v;
}

static int read_text(struct reader *r, uint8_t head, char *dst, size_t cap, int too_long_err)
{
	uint64_t len;
	const uint8_t *b;
	int e;

	if ((head >> 5) != 3) {
		return too_long_err;
	}
	if ((e = read_arg(r, head & 0x1F, &len)) != AP_CBOR_OK) {
		return e == AP_CBOR_ERR_VALUE ? too_long_err : e;
	}
	if (len >= cap) {
		return too_long_err;
	}
	if ((e = take(r, (size_t)len, &b)) != AP_CBOR_OK) {
		return e;
	}
	memcpy(dst, b, (size_t)len);
	dst[len] = '\0';
	return AP_CBOR_OK;
}

static int read_value(struct reader *r, struct ap_cbor_item *it)
{
	const uint8_t *h;
	uint64_t arg;
	int e;

	if ((e = take(r, 1, &h)) != AP_CBOR_OK) {
		return e;
	}
	switch (h[0] >> 5) {
	case 0: /* unsigned integer */
	case 1: /* negative integer: -1 - arg */
		if ((e = read_arg(r, h[0] & 0x1F, &arg)) != AP_CBOR_OK) {
			return e;
		}
		it->type = AP_CBOR_NUMBER;
		it->num = (h[0] >> 5) == 0 ? (double)arg : -1.0 - (double)arg;
		return AP_CBOR_OK;
	case 3: /* text string */
		it->type = AP_CBOR_TEXT;
		return read_text(r, h[0], it->text, sizeof(it->text), AP_CBOR_ERR_VALUE);
	case 7: { /* floats */
		const uint8_t *b;

		it->type = AP_CBOR_NUMBER;
		switch (h[0] & 0x1F) {
		case 25:
			if ((e = take(r, 2, &b)) != AP_CBOR_OK) {
				return e;
			}
			it->num = half_to_double((uint16_t)(b[0] << 8 | b[1]));
			return AP_CBOR_OK;
		case 26: {
			uint32_t u;
			float f;

			if ((e = take(r, 4, &b)) != AP_CBOR_OK) {
				return e;
			}
			u = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
			memcpy(&f, &u, sizeof(f));
			it->num = f;
			return AP_CBOR_OK;
		}
		case 27: {
			uint64_t u = 0;

			if ((e = take(r, 8, &b)) != AP_CBOR_OK) {
				return e;
			}
			for (int i = 0; i < 8; i++) {
				u = (u << 8) | b[i];
			}
			memcpy(&it->num, &u, sizeof(it->num));
			return AP_CBOR_OK;
		}
		default:
			return AP_CBOR_ERR_VALUE; /* true/false/null/undefined are not readings */
		}
	}
	default: /* byte strings, arrays, maps, tags */
		return AP_CBOR_ERR_VALUE;
	}
}

int ap_cbor_decode_map(const uint8_t *buf, size_t len, struct ap_cbor_item *items, size_t cap,
		       size_t *n)
{
	struct reader r = { buf, len };
	const uint8_t *h;
	uint64_t pairs;
	int e;

	if (buf == NULL || items == NULL || cap == 0 || n == NULL) {
		return AP_CBOR_ERR_ARG;
	}
	*n = 0;
	if ((e = take(&r, 1, &h)) != AP_CBOR_OK) {
		return e;
	}
	if ((h[0] >> 5) != 5 || (h[0] & 0x1F) == 31) {
		return AP_CBOR_ERR_NOT_MAP;
	}
	if ((e = read_arg(&r, h[0] & 0x1F, &pairs)) != AP_CBOR_OK) {
		return e;
	}
	if (pairs > cap) {
		return AP_CBOR_ERR_TOO_MANY;
	}
	for (uint64_t i = 0; i < pairs; i++) {
		const uint8_t *kh;

		memset(&items[i], 0, sizeof(items[i]));
		if ((e = take(&r, 1, &kh)) != AP_CBOR_OK) {
			return e;
		}
		if ((e = read_text(&r, kh[0], items[i].key, sizeof(items[i].key),
				   AP_CBOR_ERR_KEY)) != AP_CBOR_OK) {
			return e;
		}
		if ((e = read_value(&r, &items[i])) != AP_CBOR_OK) {
			return e;
		}
	}
	if (r.left != 0) {
		return AP_CBOR_ERR_TRAILING;
	}
	*n = (size_t)pairs;
	return AP_CBOR_OK;
}

int ap_cbor_get_number(const struct ap_cbor_item *items, size_t n, const char *key, double *v)
{
	for (size_t i = 0; items != NULL && key != NULL && i < n; i++) {
		if (items[i].type == AP_CBOR_NUMBER && strcmp(items[i].key, key) == 0) {
			*v = items[i].num;
			return 0;
		}
	}
	return -1;
}

const char *ap_cbor_strerror(int err)
{
	switch (err) {
	case AP_CBOR_OK: return "ok";
	case AP_CBOR_ERR_ARG: return "bad argument";
	case AP_CBOR_ERR_TRUNCATED: return "truncated";
	case AP_CBOR_ERR_NOT_MAP: return "not a definite-length map";
	case AP_CBOR_ERR_TOO_MANY: return "too many pairs";
	case AP_CBOR_ERR_KEY: return "bad key";
	case AP_CBOR_ERR_VALUE: return "unsupported value";
	case AP_CBOR_ERR_TRAILING: return "trailing bytes";
	default: return "unknown";
	}
}
