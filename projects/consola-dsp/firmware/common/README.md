Comunes a las dos imágenes:

- `compartida.h`: la memoria compartida (búfer circular, dos bancos, índice activo, silencio, órdenes de depuración, contadores del audio), un solo escritor por campo.
- `compartida.ld`: falla el enlace si los datos de una imagen llegan a la región.
- `consola_ipm.h`: avisos IPM (timbres; el dato vive en la memoria compartida).
- `Kconfig.consola`: parámetros que deben ser iguales en las dos imágenes.
