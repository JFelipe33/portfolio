/* Tiny C test framework for apisensd's unit tests (U-xx). Each TEST is a
 * function; RUN executes it and counts failures; the test binary exits
 * non-zero if anything failed, so make, CI and Valgrind runs can gate on it.
 */
#ifndef MINITEST_H_
#define MINITEST_H_

#include <math.h>
#include <stdio.h>
#include <string.h>

static int mt_failed, mt_checks, mt_tests, mt_cur_failed;

#define TEST(name) static void name(void)

#define CHECK(cond)                                                                   \
	do {                                                                          \
		mt_checks++;                                                          \
		if (!(cond)) {                                                        \
			mt_cur_failed++;                                              \
			printf("    FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
		}                                                                     \
	} while (0)

#define CHECK_EQ_INT(a, b)                                                            \
	do {                                                                          \
		long long _a = (a), _b = (b);                                         \
		mt_checks++;                                                          \
		if (_a != _b) {                                                       \
			mt_cur_failed++;                                              \
			printf("    FALLA %s:%d: %s = %lld, se esperaba %lld\n", __FILE__,  \
			       __LINE__, #a, _a, _b);                                 \
		}                                                                     \
	} while (0)

#define CHECK_NEAR(a, b, tol)                                                         \
	do {                                                                          \
		double _a = (a), _b = (b);                                            \
		mt_checks++;                                                          \
		if (!(fabs(_a - _b) <= (tol))) {                                      \
			mt_cur_failed++;                                              \
			printf("    FALLA %s:%d: %s = %.9g, se esperaba %.9g\n", __FILE__, \
			       __LINE__, #a, _a, _b);                                 \
		}                                                                     \
	} while (0)

#define CHECK_STR(a, b) CHECK(strcmp((a), (b)) == 0)

#define RUN(name)                                                                     \
	do {                                                                          \
		mt_cur_failed = 0;                                                    \
		mt_tests++;                                                           \
		name();                                                               \
		printf("  %s %s\n", mt_cur_failed ? "FALLA" : "ok   ", #name);           \
		if (mt_cur_failed) {                                                  \
			mt_failed++;                                                  \
		}                                                                     \
	} while (0)

#define MT_REPORT(suite)                                                              \
	(printf("%s: %d pruebas, %d comprobaciones, %d fallidas -> %s\n", (suite),         \
		mt_tests, mt_checks, mt_failed, mt_failed ? "FALLA" : "OK"),          \
	 mt_failed ? 1 : 0)

#endif
