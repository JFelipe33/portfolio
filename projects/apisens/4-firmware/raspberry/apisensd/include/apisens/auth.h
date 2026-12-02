/* auth (F8, decisión del equipo 27 nov): access for the maintenance technician.
 * The beekeeper's page is open to whoever is on the device's Wi-Fi; the
 * technical pages (metrics, full event log, details) need the kit's technician
 * PIN, which goes on the support sheet, not on the user's label. A correct PIN
 * gives a random session token (cookie) valid for AP_AUTH_TTL_S; 5 wrong PINs
 * in a row lock the login for AP_AUTH_LOCK_S. Pure module (U-09), no threads:
 * the web thread is the only caller.
 */
#ifndef APISENS_AUTH_H_
#define APISENS_AUTH_H_

#include <stdbool.h>
#include <stddef.h>

#define AP_AUTH_SESSIONS  4
#define AP_AUTH_TOKEN_LEN 32       /* hex characters */
#define AP_AUTH_TTL_S     (8 * 3600.0)
#define AP_AUTH_MAX_FAILS 5
#define AP_AUTH_LOCK_S    60.0

struct ap_auth {
	bool enabled;              /* false: no PIN file, technician area closed */
	char pin[17];
	struct {
		char token[AP_AUTH_TOKEN_LEN + 1];
		double expires_s;  /* monotonic; 0 = free slot */
	} s[AP_AUTH_SESSIONS];
	int fails;
	double locked_until_s;
};

enum ap_auth_result {
	AP_AUTH_OK = 0,
	AP_AUTH_WRONG = -1,
	AP_AUTH_LOCKED = -2,
	AP_AUTH_DISABLED = -3,
};

/* PIN = first line of path: 4 to 16 letters or digits. Disabled (and -1) if the
 * file is missing or the PIN is not valid.
 */
int ap_auth_load(struct ap_auth *a, const char *path);
/* Same, from a string (tests). */
int ap_auth_set_pin(struct ap_auth *a, const char *pin);

/* Check pin; on success writes a new token (AP_AUTH_TOKEN_LEN+1 bytes). The
 * oldest session is replaced when all slots are taken.
 */
enum ap_auth_result ap_auth_login(struct ap_auth *a, const char *pin, double now_s, char *token);
bool ap_auth_check(struct ap_auth *a, const char *token, double now_s);
void ap_auth_logout(struct ap_auth *a, const char *token);
/* Seconds left of a lock, 0 if not locked */
double ap_auth_lock_left(const struct ap_auth *a, double now_s);

#endif
