cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
# ApiSens temperature node: course lab8_golden without the valve (MASTER §15.16)
project(apisens_node_temp)

target_sources(app PRIVATE src/main.c src/reading.c src/env_temp.c src/alert.c src/coaps_client.c
			   src/health.c src/dtls_stats.c src/rate_limit.c src/watchdog.c src/gateway.c)
# dtls_stats.c counts failed handshakes by wrapping the Mbed TLS call
target_link_options(app PUBLIC -Wl,--wrap=mbedtls_ssl_handshake)

# Collect the CoAP resources of the "apisens" service into one list
zephyr_linker_sources(DATA_SECTIONS sections-ram.ld)
zephyr_iterable_section(NAME coap_resource_apisens GROUP DATA_REGION ${XIP_ALIGN_WITH_INPUT})
