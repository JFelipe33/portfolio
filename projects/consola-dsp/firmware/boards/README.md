Overlays por núcleo con pines disjuntos (`docs/hardware.md`). Los dos incluyen `consola_shm.dtsi`, la región compartida en `0x3fcb1000` (80 KiB de SRAM1, justo debajo del APPCPU).

- PROCPU: UART0 43/44 a 4 Mbaud (recepción por interrupciones), consola por USB Serial/JTAG, IPM.
- APPCPU: I2S 12/13/14, XSMT 21, watchdog `wdt0`, GDMA (solo las interrupciones de los canales 0 y 1), IPM.
