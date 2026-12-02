/* config (RF-09, RF-10): the user's configuration, the "configured" flag that
 * decides between bring-up and operation, and the factory-reset wipe.
 *
 * File format: one "key = value" per line, '#' comments, unknown keys rejected
 * (a typo must not silently fall back to a default). Saving writes a temporary
 * file, fsyncs it and renames it over the old one, so a power cut leaves
 * either the old or the new file, never half of one (RF-06 spirit).
 */
#ifndef APISENS_CONFIG_H_
#define APISENS_CONFIG_H_

#include <stdbool.h>
#include <stddef.h>

#define AP_CFG_TEXT 48

struct ap_config {
	char apiary[AP_CFG_TEXT];   /* name shown in the web, e.g. "Apiario La Vega" */
	char hive[AP_CFG_TEXT];     /* e.g. "Colmena 1" */
	double temp_max_c;          /* ABOVE rule on /env/temp */
	double temp_min_c;          /* BELOW rule on /env/temp */
	double temp_hyst_c;
	double weight_rate_kg;      /* RATE rule on /env/weight: change that raises */
	double weight_window_s;     /* E8: also the hold time of «cambio brusco» */
	double weight_max_kg;       /* E8: «Exceso de peso» above this (0 < max <= 12) */
	unsigned poll_s;            /* seconds between GETs to each node, >= 1 */
	unsigned timeout_limit;     /* timeouts in a row -> node unreachable, >= 1 */
	char node_temp[46];         /* IPv6 (ML-EID) of the temperature node; "" = none */
	char node_weight[46];       /* IPv6 of the weight node; "" = none */
};

void ap_config_defaults(struct ap_config *c);

/* 0 on success; -1 on I/O error (errno set); -2 on a syntax error, an unknown
 * key or an invalid value, with the 1-based line number in *bad_line.
 * Keys missing from the file keep their defaults.
 */
int ap_config_load(const char *path, struct ap_config *c, int *bad_line);

/* 0 on success, -1 on I/O error, -2 if a value can't be stored (text with a
 * newline, '#', or too long; numbers out of range).
 */
int ap_config_save(const char *path, const struct ap_config *c);

/* Same checks as ap_config_save, without writing */
int ap_config_check(const struct ap_config *c);

/* The user's part (F8, bring-up): apiary, hive and alert thresholds live in a
 * separate file (/var/lib/apisens/user.conf) written by the web wizard and
 * wiped by the factory reset; the kit's part (node addresses, polling) stays
 * in /etc/apisens/apisens.conf (ADR-006).
 *   ap_config_load_user: apply user.conf ON TOP of *c (already loaded from the
 *     kit file); any key that is not a user key is rejected (-2).
 *   ap_config_save_user: write only the user keys, atomically.
 */
int ap_config_load_user(const char *path, struct ap_config *c, int *bad_line);
int ap_config_save_user(const char *path, const struct ap_config *c);

bool ap_is_configured(const char *flag_path);
int ap_set_configured(const char *flag_path);

/* Factory reset: remove every file in paths (missing ones are fine). Returns 0
 * if all are gone afterwards, otherwise -1 and the number left in *left.
 */
int ap_factory_reset(const char *const *paths, size_t n, size_t *left);

#endif
