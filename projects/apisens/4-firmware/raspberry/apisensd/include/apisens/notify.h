/* notify (F10, RNF-01): the systemd notification protocol without libsystemd.
 * With Type=notify and WatchdogSec= in the unit, apisensd says READY=1 once it
 * runs and WATCHDOG=1 after every poll cycle; if the loop hangs (a library
 * call that never returns, a deadlock), systemd kills and restarts it. Outside
 * systemd (no $NOTIFY_SOCKET) every call is a no-op. Tested by U-11.
 */
#ifndef APISENS_NOTIFY_H_
#define APISENS_NOTIFY_H_

/* Send msg ("READY=1", "WATCHDOG=1", "STATUS=...", "STOPPING=1") to
 * $NOTIFY_SOCKET (a path, or "@name" for the abstract namespace).
 * 1 sent, 0 not under systemd, -1 error.
 */
int ap_notify(const char *msg);

#endif
