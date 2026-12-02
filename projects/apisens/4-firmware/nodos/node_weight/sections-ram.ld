#include <zephyr/linker/iterable_sections.h>

/* RAM list that COAP_RESOURCE_DEFINE(..., apisens, ...) entries are collected into */
ITERABLE_SECTION_RAM(coap_resource_apisens, Z_LINK_ITERABLE_SUBALIGN)
