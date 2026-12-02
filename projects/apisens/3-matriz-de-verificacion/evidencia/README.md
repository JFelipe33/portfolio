# Evidencia

Registros, mediciones y capturas de las pruebas, organizados por área. Cada archivo empieza con la fecha en que se tomó. Las rutas, los usuarios y las direcciones IP de los equipos de desarrollo se reemplazaron por marcadores como `<proyecto>` o `<ip-pi>`.

| Carpeta | Contenido |
|---|---|
| `01-temperatura` | Nodo DS18B20: primeras lecturas, exactitud y desconexión del sensor |
| `02-peso` | Nodo de peso: HX711, tara, calibración, prueba con masas, calibración desde la web, referencia de la colmena y sensor ausente |
| `03-raspberry-rcp` | Raspberry ↔ RCP por UART y compilación del Border Router |
| `04-extremo-a-extremo` | Red Thread, ping IPv6 y consultas CoAP desde la Raspberry |
| `05-servicio-apisensd` | DTLS, pruebas unitarias, base de datos y servicio instalado |
| `06-web-led-alertas` | Página web, LED de aviso y servidor HTTP |
| `07-instrumentacion` | Métricas, comparación con herramientas del sistema y `strace` |
| `08-bring-up` | Red propia, portal cautivo, asistente y prueba con una persona externa |
| `09-factory-reset` | Borrado total y regreso al asistente |
| `10-robustez` | Arranque, watchdog y prueba continua |
