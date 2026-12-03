/*
 * Hilos concurrentes para las pruebas, con la misma interfaz en el PC (pthreads,
 * hilos_posix.c) y en native_sim (hilos de Zephyr, hilos_zephyr.c).
 *
 * En el PC los hilos corren de verdad en paralelo, en núcleos distintos: es lo más
 * parecido a PROCPU y APPCPU que se puede probar sin la placa, y es donde TSan
 * detecta las fallas de orden de memoria. En native_sim se alternan (un solo hilo de
 * Zephyr corre a la vez): cada hilo debe llamar a prueba_ceder() cuando no puede
 * avanzar y, para variar el entrelazado, también cada cierto número de pasos.
 */

#ifndef HILOS_H_
#define HILOS_H_

#define PRUEBA_HILOS_MAX 3

typedef void (*prueba_hilo_fn)(void *arg);

struct prueba_hilo {
	prueba_hilo_fn fn;
	void *arg;
};

/* Lanza `n` hilos (1..PRUEBA_HILOS_MAX) y vuelve cuando todos terminaron. */
void prueba_hilos(unsigned int n, const struct prueba_hilo hilos[]);

/* Cede el procesador a los otros hilos. */
void prueba_ceder(void);

#endif /* HILOS_H_ */
