cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(apisens_rcp)

target_sources(app PRIVATE src/main.c)

# ApiSens (2 Dec): main.c wraps these two OpenThread radio callbacks to drive the LED
zephyr_ld_options(-Wl,--wrap=otPlatRadioTxDone -Wl,--wrap=otPlatRadioReceiveDone)
