/* Declarations shared by both ApiSens nodes (firmware/common). Each node's
 * app.h includes this file and adds its own reading and resource.
 */
#ifndef NODE_H_
#define NODE_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/net/coap.h>
#include <zephyr/net/coap_service.h>

/* CoAP service of the node: UDP 5684, DTLS-PSK (main.c) */
#define APP_COAP_SERVICE apisens

/* Start a response to req: piggybacked ACK for a CON request, NON otherwise */
int response_init(struct coap_packet *rsp, uint8_t *buf, size_t size,
		  const struct coap_packet *req, uint8_t code);

/* Peer address as text, for logs */
const char *peer_str(const struct net_sockaddr *addr, char *buf, size_t size);

/* Name of the sensor in the devicetree (the node's reading.c) */
const char *reading_sensor_name(void);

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

/* Alert from apisensd shown on the LED (alert.c) */
bool alert_is_active(void);
bool alert_blink_phase(void);
void led_refresh(void); /* main.c: redraw the LED */

/* gateway.c: no request from the Raspberry for a while -> fast red blink;
 * the node's sensor gives no reading -> red blink until it comes back
 */
void gateway_seen(void);
bool gateway_lost(void);
bool sensor_fault(void);
bool gateway_blink_phase(void);

#endif
