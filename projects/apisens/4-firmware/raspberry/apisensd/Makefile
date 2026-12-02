# apisensd: the ApiSens service on the Raspberry Pi (MASTER §6, F5).
#   make          build apisensd                (needs libcoap3-dev, libsqlite3-dev)
#   make test     unit tests U-01/02/03/05      (pure modules need no library)
#   make test-store  U-06                       (needs libsqlite3-dev)
#   make asan     unit tests with AddressSanitizer + UBSan (WSL, while no Valgrind)
#   make valgrind unit tests under Valgrind memcheck (Pi; RNF-04)
CC      ?= gcc
CFLAGS  ?= -O2 -g
# override: "make asan" passes CFLAGS on the command line and these must stay
override CFLAGS += -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -Wshadow -Iinclude
override LDLIBS += -lm

PURE     = src/cbor.c src/validate.c src/rules.c src/config.c src/http.c src/metrics.c
TESTS    = build/test_cbor build/test_validate build/test_rules build/test_config build/test_http \
	   build/test_metrics build/test_auth build/test_notify build/test_scale

.PHONY: all test test-store test-web asan valgrind clean
all: build/apisensd

build:
	mkdir -p build

build/test_cbor: tests/test_cbor.c src/cbor.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS)
build/test_validate: tests/test_validate.c src/validate.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS)
build/test_rules: tests/test_rules.c src/rules.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS)
build/test_config: tests/test_config.c src/config.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS)
build/test_metrics: tests/test_metrics.c src/metrics.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS)
build/test_notify: tests/test_notify.c src/notify.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS)
build/test_scale: tests/test_scale.c src/scale.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS)
build/test_auth: tests/test_auth.c src/auth.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS)
build/test_http: tests/test_http.c src/http.c | build
	$(CC) $(CFLAGS) -pthread -Itests $^ -o $@ $(LDLIBS)

COAP_CFLAGS := $(shell pkg-config --cflags libcoap-3-openssl 2>/dev/null)
COAP_LIBS   := $(shell pkg-config --libs libcoap-3-openssl 2>/dev/null)

DAEMON_SRC = src/apisensd.c src/acq.c src/cbor.c src/validate.c src/rules.c src/config.c \
	     src/store.c src/http.c src/web_api.c src/metrics.c src/auth.c src/notify.c src/scale.c

# apisensd: needs libcoap3-dev and libsqlite3-dev
build/apisensd: $(DAEMON_SRC) | build
	$(CC) $(CFLAGS) -pthread $(COAP_CFLAGS) $^ -o $@ $(LDLIBS) $(COAP_LIBS) -lsqlite3

# apisens-get: one-shot CoAPS GET with the kit PSK (needs libcoap3-dev)
build/apisens-get: src/apisens_get.c src/acq.c src/cbor.c | build
	$(CC) $(CFLAGS) $(COAP_CFLAGS) $^ -o $@ $(LDLIBS) $(COAP_LIBS)

# U-06 needs libsqlite3-dev (MASTER §15.17)
build/test_store: tests/test_store.c src/store.c | build
	$(CC) $(CFLAGS) -Itests $^ -o $@ $(LDLIBS) -lsqlite3

# U-10 (web routes) needs libsqlite3-dev too
build/test_web: tests/test_web.c src/web_api.c src/store.c src/http.c src/auth.c src/config.c \
		src/validate.c src/metrics.c src/scale.c | build
	$(CC) $(CFLAGS) -pthread -Itests $^ -o $@ $(LDLIBS) -lsqlite3

test-web: build/test_web
	./build/test_web

test: $(TESTS)
	@set -e; for t in $(TESTS); do ./$$t; done

test-store: build/test_store
	./build/test_store

asan: clean
	$(MAKE) test CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all"

valgrind: $(TESTS)
	@set -e; for t in $(TESTS); do \
	  valgrind --leak-check=full --show-leak-kinds=definite --errors-for-leak-kinds=definite \
	    --error-exitcode=9 -q ./$$t; done

clean:
	rm -rf build
