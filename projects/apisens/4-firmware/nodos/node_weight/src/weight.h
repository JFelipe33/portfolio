/* Weight from raw HX711 samples: the pure arithmetic of MASTER §5, with no
 * Zephyr dependency, so the same file builds into the firmware and into the
 * host unit test U-04 (tests/unit/weight).
 *
 *   tare:        r0 = mean of the samples with the platform empty
 *   calibration: k  = (r_ref - r0) / m_ref          [raw units per kg]
 *   mass:        m  = (r - r0) / k                  [kg]
 *
 * "raw units" are whatever the driver returns; with Zephyr's HX711 driver they
 * are microvolts at the HX711 input.
 */
#ifndef APISENS_WEIGHT_H_
#define APISENS_WEIGHT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Below this |k| the calibration is meaningless (division by ~0) */
#define WEIGHT_K_MIN 1e-6

struct weight_cal {
	double r0; /* tare, raw units */
	double k;  /* raw units per kg; may be negative if A+/A- are swapped */
};

/* Mean of n samples. Returns false if n == 0. */
bool weight_mean(const int32_t *samples, size_t n, double *mean);

/* k from the tare and a reading taken with m_ref kg on the platform.
 * Returns false if m_ref <= 0 or the reading equals the tare.
 */
bool weight_factor(double r0, double r_ref, double m_ref_kg, double *k);

/* Mass in kg for raw reading r. Returns false if the calibration is unusable. */
bool weight_mass(const struct weight_cal *cal, double r, double *kg);

/* Zero adjustment ("Ajustar cero", E5): the readings taken with the platform
 * empty are grouped in windows; the new tare is accepted only when the last n
 * windows are each quiet (standard deviation <= sd_max) and show no trend (the
 * spread between their means, max - min, <= trend_max). Raw units throughout.
 */
struct weight_window {
	double mean;
	double sd; /* population standard deviation */
};

/* Mean and standard deviation of n values. Returns false if n == 0. */
bool weight_window_stats(const double *x, size_t n, struct weight_window *w);

/* Checks the last n windows of w[0..count). On true, *r0 is the mean of their
 * means. *sd_worst and *trend (may be NULL) report what was measured, so a
 * rejection can be explained. Returns false if count < n, n == 0 or a limit is
 * exceeded.
 */
bool weight_zero_stable(const struct weight_window *w, size_t count, size_t n, double sd_max,
			double trend_max, double *r0, double *sd_worst, double *trend);

/* RF-12 (missing HX711): a real HX711 raises DOUT after each read and lowers it
 * only when the next conversion is ready (100 ms at 10 Hz, 12.5 ms at 80 Hz; the
 * driver also sleeps 6 ms between polls). With DOUT disconnected or the module
 * unpowered the line reads low all the time and the driver returns zeros at
 * once. True when n samples (n >= 3) were read faster than min_gap_us per gap,
 * measured from the end of the first sample to the end of the last one.
 */
#define WEIGHT_MIN_GAP_US 3000

bool weight_samples_too_fast(size_t n, uint32_t elapsed_us, uint32_t min_gap_us);

#endif
