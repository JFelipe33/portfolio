/* apisens-get: one-shot CoAPS GET to a node with the kit PSK, for tests
 * (I-05 path, I-08). Uses the same acq and cbor modules as apisensd.
 *   apisens-get [-k keyfile] [-i identity] [-n count] [-t timeout_ms] [-a 0|1] <ipv6> <path>
 * -a sends PUT {"a": 0|1} instead of GET (the node's /act/alert, ADR-013).
 * Exit code: 0 if every request got 2.05, 1 if some answered with another
 * code, 2 on timeout, 3 on DTLS failure, 4 on usage or local error.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "apisens/acq.h"
#include "apisens/cbor.h"

static void print_payload(const struct ap_acq_result *r)
{
	struct ap_cbor_item it[8];
	size_t n;
	int e;

	if (r->len == 0) {
		return;
	}
	if (r->content_format != 60) {
		printf(" texto=\"%.*s\"", (int)r->len, (const char *)r->payload);
		return;
	}
	e = ap_cbor_decode_map(r->payload, r->len, it, 8, &n);
	if (e != AP_CBOR_OK) {
		printf(" CBOR invalido (%s)", ap_cbor_strerror(e));
		return;
	}
	printf(" CBOR={");
	for (size_t i = 0; i < n; i++) {
		if (it[i].type == AP_CBOR_NUMBER) {
			printf("%s\"%s\": %g", i ? ", " : "", it[i].key, it[i].num);
		} else {
			printf("%s\"%s\": \"%s\"", i ? ", " : "", it[i].key, it[i].text);
		}
	}
	printf("}");
}

int main(int argc, char **argv)
{
	const char *keyfile = "/etc/apisens/psk", *identity = "apisens-kit";
	unsigned timeout = 4000;
	int count = 1, opt, worst = 0, put_a = -1;
	uint8_t key[64];
	size_t key_len;
	struct ap_acq *a;

	while ((opt = getopt(argc, argv, "k:i:n:t:a:")) != -1) {
		switch (opt) {
		case 'a': put_a = atoi(optarg) ? 1 : 0; break;
		case 'k': keyfile = optarg; break;
		case 'i': identity = optarg; break;
		case 'n': count = atoi(optarg); break;
		case 't': timeout = (unsigned)atoi(optarg); break;
		default: goto usage;
		}
	}
	if (argc - optind != 2 || count < 1 || timeout < 1) {
		goto usage;
	}
	if (ap_acq_read_key(keyfile, key, sizeof(key), &key_len) != 0) {
		fprintf(stderr, "No se pudo leer la clave de %s\n", keyfile);
		return 4;
	}
	if (ap_acq_open(&a, identity, key, key_len) != 0) {
		memset(key, 0, sizeof(key));
		fprintf(stderr, "No se pudo iniciar libcoap con DTLS\n");
		return 4;
	}
	memset(key, 0, sizeof(key));

	for (int i = 0; i < count; i++) {
		struct ap_acq_result r;
		int rc;

		const uint8_t body[] = { 0xA1, 0x61, 'a', (uint8_t)(put_a > 0) }; /* {"a": X} */

		if ((put_a < 0 ? ap_acq_get(a, argv[optind], AP_ACQ_PORT_COAPS, argv[optind + 1],
					     timeout, &r)
			       : ap_acq_put_cbor(a, argv[optind], AP_ACQ_PORT_COAPS, argv[optind + 1],
						 body, sizeof(body), timeout, &r)) != 0) {
			worst = 4;
			break;
		}
		printf("%s %.0f ms", ap_acq_status_str(r.status), r.elapsed_ms);
		if (r.status == AP_ACQ_RESPONSE) {
			printf(" %d.%02d Max-Age=%us%s", r.code_class, r.code_detail, r.max_age_s,
			       r.has_max_age ? "" : "(defecto)");
			print_payload(&r);
		}
		printf("\n");
		fflush(stdout);
		rc = r.status == AP_ACQ_TIMEOUT      ? 2
		     : r.status == AP_ACQ_DTLS_FAILED ? 3
		     : r.status == AP_ACQ_ERROR       ? 4
		     : (r.code_class == 2 && r.code_detail == (put_a < 0 ? 5 : 4)) ? 0 : 1;
		if (rc > worst) {
			worst = rc;
		}
	}
	ap_acq_close(a);
	return worst;
usage:
	fprintf(stderr,
		"Uso: %s [-k archivo_clave] [-i identidad] [-n veces] [-t ms] [-a 0|1] <ipv6> <ruta>\n"
		"     -a: PUT {\"a\": 0|1} (por ejemplo a act/alert) en vez de GET\n",
		argv[0]);
	return 4;
}
