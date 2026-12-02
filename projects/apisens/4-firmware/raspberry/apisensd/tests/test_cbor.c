/* U-01 (RF-05): CBOR decoder against the vectors of docs/api.md and a real
 * /sys/health payload captured from the temperature node on 27 nov 2026.
 */
#include "apisens/cbor.h"
#include "minitest.h"

#define DECODE(bytes, items, n) \
	ap_cbor_decode_map((bytes), sizeof(bytes), (items), sizeof(items) / sizeof((items)[0]), &(n))

TEST(temp_float16_vectors)
{
	/* real wire bytes seen from the Pi (F4): 23.75 and 24.0625 °C */
	const uint8_t a[] = { 0xA1, 0x61, 0x74, 0xF9, 0x4D, 0xF0 };
	const uint8_t b[] = { 0xA1, 0x61, 0x74, 0xF9, 0x4E, 0x04 };
	const uint8_t neg[] = { 0xA1, 0x61, 0x74, 0xF9, 0xC5, 0x00 }; /* -5.0 */
	struct ap_cbor_item it[2];
	size_t n;
	double t;

	CHECK_EQ_INT(DECODE(a, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(n, 1);
	CHECK_STR(it[0].key, "t");
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "t", &t), 0);
	CHECK_NEAR(t, 23.75, 0);
	CHECK_EQ_INT(DECODE(b, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "t", &t), 0);
	CHECK_NEAR(t, 24.0625, 0);
	CHECK_EQ_INT(DECODE(neg, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "t", &t), 0);
	CHECK_NEAR(t, -5.0, 0);
}

TEST(weight_float32_vectors)
{
	/* docs/api.md table */
	const uint8_t z[] = { 0xA1, 0x61, 0x77, 0xFA, 0x00, 0x00, 0x00, 0x00 };
	const uint8_t one[] = { 0xA1, 0x61, 0x77, 0xFA, 0x3F, 0x80, 0x00, 0x00 };
	const uint8_t two5[] = { 0xA1, 0x61, 0x77, 0xFA, 0x40, 0x20, 0x00, 0x00 };
	struct ap_cbor_item it[1];
	size_t n;
	double w;

	CHECK_EQ_INT(DECODE(z, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "w", &w), 0);
	CHECK_NEAR(w, 0.0, 0);
	CHECK_EQ_INT(DECODE(one, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "w", &w), 0);
	CHECK_NEAR(w, 1.0, 0);
	CHECK_EQ_INT(DECODE(two5, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "w", &w), 0);
	CHECK_NEAR(w, 2.5, 0);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "t", &w), -1); /* wrong key */
}

TEST(health_real_payload)
{
	/* {"batt": 3299, "rssi": -53, "up": 118, "hsfail": 0, "ver": "1.0.0"} */
	const uint8_t h[] = { 0xA5, 0x64, 'b', 'a', 't', 't', 0x19, 0x0C, 0xE3, 0x64, 'r', 's', 's',
			      'i', 0x38, 0x34, 0x62, 'u', 'p', 0x18, 0x76, 0x66, 'h', 's', 'f',
			      'a', 'i', 'l', 0x00, 0x63, 'v', 'e', 'r', 0x65, '1', '.', '0', '.',
			      '0' };
	struct ap_cbor_item it[8];
	size_t n;
	double v;

	CHECK_EQ_INT(DECODE(h, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(n, 5);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "batt", &v), 0);
	CHECK_NEAR(v, 3299, 0);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "rssi", &v), 0);
	CHECK_NEAR(v, -53, 0);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "up", &v), 0);
	CHECK_NEAR(v, 118, 0);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "hsfail", &v), 0);
	CHECK_NEAR(v, 0, 0);
	CHECK_EQ_INT(it[4].type, AP_CBOR_TEXT);
	CHECK_STR(it[4].text, "1.0.0");
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "ver", &v), -1); /* text, not a number */
}

TEST(float64_and_uint_sizes)
{
	const uint8_t d[] = { 0xA1, 0x61, 0x74, 0xFB, 0x40, 0x37, 0x40, 0x00,
			      0x00, 0x00, 0x00, 0x00 }; /* 23.25 */
	const uint8_t u32[] = { 0xA1, 0x61, 0x6E, 0x1A, 0x00, 0x01, 0x00, 0x00 }; /* 65536 */
	const uint8_t small[] = { 0xA1, 0x61, 0x6E, 0x17 };                         /* 23 */
	struct ap_cbor_item it[1];
	size_t n;
	double v;

	CHECK_EQ_INT(DECODE(d, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "t", &v), 0);
	CHECK_NEAR(v, 23.25, 0);
	CHECK_EQ_INT(DECODE(u32, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "n", &v), 0);
	CHECK_NEAR(v, 65536, 0);
	CHECK_EQ_INT(DECODE(small, it, n), AP_CBOR_OK);
	CHECK_EQ_INT(ap_cbor_get_number(it, n, "n", &v), 0);
	CHECK_NEAR(v, 23, 0);
}

TEST(half_special_values)
{
	const uint8_t sub[] = { 0xA1, 0x61, 0x74, 0xF9, 0x00, 0x01 }; /* smallest subnormal */
	const uint8_t inf[] = { 0xA1, 0x61, 0x74, 0xF9, 0x7C, 0x00 };
	const uint8_t nan[] = { 0xA1, 0x61, 0x74, 0xF9, 0x7E, 0x00 };
	struct ap_cbor_item it[1];
	size_t n;

	CHECK_EQ_INT(DECODE(sub, it, n), AP_CBOR_OK);
	CHECK_NEAR(it[0].num, 5.960464477539063e-08, 1e-20);
	CHECK_EQ_INT(DECODE(inf, it, n), AP_CBOR_OK);
	CHECK(isinf(it[0].num));
	CHECK_EQ_INT(DECODE(nan, it, n), AP_CBOR_OK);
	CHECK(isnan(it[0].num)); /* decoded as NaN; validate rejects it (U-02) */
}

TEST(malformed_payloads_are_rejected)
{
	const uint8_t trunc1[] = { 0xA1, 0x61, 0x74, 0xF9, 0x4D };
	const uint8_t trunc2[] = { 0xA1, 0x61 };
	const uint8_t not_map[] = { 0x82, 0x01, 0x02 };
	const uint8_t indef[] = { 0xBF, 0x61, 0x74, 0x01, 0xFF };
	const uint8_t int_key[] = { 0xA1, 0x01, 0x02 };
	const uint8_t arr_val[] = { 0xA1, 0x61, 0x74, 0x81, 0x01 };
	const uint8_t bool_val[] = { 0xA1, 0x61, 0x74, 0xF5 };
	const uint8_t bytes_val[] = { 0xA1, 0x61, 0x74, 0x41, 0x00 };
	const uint8_t trailing[] = { 0xA1, 0x61, 0x74, 0x01, 0x00 };
	const uint8_t long_key[] = { 0xA1, 0x70, 'a', 'a', 'a', 'a', 'a', 'a', 'a', 'a',
				     'a', 'a', 'a', 'a', 'a', 'a', 'a', 'a', 0x01 }; /* 16 chars */
	const uint8_t text5[] = { 0x65, 'h', 'e', 'l', 'l', 'o' };
	const uint8_t empty[] = { 0x00 };
	struct ap_cbor_item it[2];
	size_t n = 99;

	CHECK_EQ_INT(DECODE(trunc1, it, n), AP_CBOR_ERR_TRUNCATED);
	CHECK_EQ_INT(DECODE(trunc2, it, n), AP_CBOR_ERR_TRUNCATED);
	CHECK_EQ_INT(DECODE(not_map, it, n), AP_CBOR_ERR_NOT_MAP);
	CHECK_EQ_INT(DECODE(indef, it, n), AP_CBOR_ERR_NOT_MAP);
	CHECK_EQ_INT(DECODE(int_key, it, n), AP_CBOR_ERR_KEY);
	CHECK_EQ_INT(DECODE(arr_val, it, n), AP_CBOR_ERR_VALUE);
	CHECK_EQ_INT(DECODE(bool_val, it, n), AP_CBOR_ERR_VALUE);
	CHECK_EQ_INT(DECODE(bytes_val, it, n), AP_CBOR_ERR_VALUE);
	CHECK_EQ_INT(DECODE(trailing, it, n), AP_CBOR_ERR_TRAILING);
	CHECK_EQ_INT(DECODE(long_key, it, n), AP_CBOR_ERR_KEY);
	CHECK_EQ_INT(DECODE(text5, it, n), AP_CBOR_ERR_NOT_MAP);
	CHECK_EQ_INT(ap_cbor_decode_map(empty, 0, it, 2, &n), AP_CBOR_ERR_TRUNCATED);
	CHECK_EQ_INT(n, 0); /* never left at a stale value */
}

TEST(capacity_and_arguments)
{
	const uint8_t three[] = { 0xA3, 0x61, 'a', 0x01, 0x61, 'b', 0x02, 0x61, 'c', 0x03 };
	const uint8_t one[] = { 0xA1, 0x61, 0x74, 0x01 };
	struct ap_cbor_item it[2];
	size_t n;

	CHECK_EQ_INT(DECODE(three, it, n), AP_CBOR_ERR_TOO_MANY);
	CHECK_EQ_INT(ap_cbor_decode_map(NULL, 4, it, 2, &n), AP_CBOR_ERR_ARG);
	CHECK_EQ_INT(ap_cbor_decode_map(one, sizeof(one), NULL, 2, &n), AP_CBOR_ERR_ARG);
	CHECK_EQ_INT(ap_cbor_decode_map(one, sizeof(one), it, 0, &n), AP_CBOR_ERR_ARG);
	CHECK_EQ_INT(ap_cbor_decode_map(one, sizeof(one), it, 2, NULL), AP_CBOR_ERR_ARG);
	CHECK_STR(ap_cbor_strerror(AP_CBOR_ERR_TRAILING), "trailing bytes");
}

int main(void)
{
	printf("U-01 cbor\n");
	RUN(temp_float16_vectors);
	RUN(weight_float32_vectors);
	RUN(health_real_payload);
	RUN(float64_and_uint_sizes);
	RUN(half_special_values);
	RUN(malformed_payloads_are_rejected);
	RUN(capacity_and_arguments);
	return MT_REPORT("U-01");
}
