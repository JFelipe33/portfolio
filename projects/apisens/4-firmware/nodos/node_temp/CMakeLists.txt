cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
# ApiSens temperature node: course lab8_golden without the valve
project(apisens_node_temp)

# Shared by both nodes (firmware/common) plus this node's sensor and resource
set(COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_include_directories(app PRIVATE src ${COMMON}/src)
target_sources(app PRIVATE src/reading.c src/env_temp.c
			   ${COMMON}/src/main.c ${COMMON}/src/alert.c ${COMMON}/src/gateway.c
			   ${COMMON}/src/health.c ${COMMON}/src/coaps_client.c ${COMMON}/src/dtls_stats.c
			   ${COMMON}/src/rate_limit.c ${COMMON}/src/watchdog.c)
# dtls_stats.c counts failed handshakes by wrapping the Mbed TLS call
target_link_options(app PUBLIC -Wl,--wrap=mbedtls_ssl_handshake)

# Collect the CoAP resources of the "apisens" service into one list
zephyr_linker_sources(DATA_SECTIONS ${COMMON}/sections-ram.ld)
zephyr_iterable_section(NAME coap_resource_apisens GROUP DATA_REGION ${XIP_ALIGN_WITH_INPUT})
