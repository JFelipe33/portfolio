Configuraciones opcionales. Se pasan a `west build ... --sysbuild --`:

| Archivo | Imagen | Para qué |
| --- | --- | --- |
| `generador.conf` | `-Dapp_appcpu_EXTRA_CONF_FILE=` | tono interno de 1 kHz (`generador on` en la consola): prueba el DAC sin el PC |
| `float.conf` | `-DSB_EXTRA_CONF_FILE=` | procesamiento en float (FPU del APPCPU) en vez de Q31 |

Varias en la misma imagen se separan con `;`. La etapa `firmware` de
`scripts/verificar_todo.py` compila la imagen principal y estas variantes.
