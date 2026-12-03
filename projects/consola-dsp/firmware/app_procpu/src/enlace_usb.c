/*
 * Enlace con el PC por el USB nativo del ESP32-S3 (USB OTG de velocidad completa).
 *
 * Me presento al PC como un puerto serie CDC ACM: Windows carga su controlador
 * (usbser.sys) sin instalar nada y la aplicación abre un COM como antes. Lo que cambia
 * es cómo recibo. La clase CDC ACM de Zephyr deja en cola un solo paquete de 64 B por
 * vez y en la placa no pasó de 383 kB/s, menos que la UART. Esta clase propia deja
 * ENLACE_USB_RX_COLA transferencias grandes en cola: el controlador llena una mientras
 * yo atiendo la anterior, y el PC casi nunca recibe un NAK.
 *
 * Los datos recibidos se entregan, tal cual llegan, a la función que pasa quien inicia
 * el enlace. Esa función corre en el hilo de la pila USB, así que debe ser corta.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/drivers/usb/udc.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/usb/class/usb_cdc.h>
#include <zephyr/usb/usb_ch9.h>
#include <zephyr/usb/usbd.h>

#include "enlace_usb.h"

/* Tamaño de cada transferencia de recepción (múltiplo de 64) y cuántas dejo en cola. */
#define ENLACE_USB_RX_BYTES 4096
#define ENLACE_USB_RX_COLA 3
/* Transferencias de envío: tramas cortas (CREDITO, ESTADO, PRESETS). */
#define ENLACE_USB_TX_BYTES 1024
#define ENLACE_USB_TX_COLA 4

#define EP_INT 0x81
#define EP_IN 0x82
#define EP_OUT 0x01
#define MPS 64U

UDC_BUF_POOL_DEFINE(enlace_usb_rx_pool, ENLACE_USB_RX_COLA, ENLACE_USB_RX_BYTES,
		    sizeof(struct udc_buf_info), NULL);
UDC_BUF_POOL_DEFINE(enlace_usb_tx_pool, ENLACE_USB_TX_COLA, ENLACE_USB_TX_BYTES,
		    sizeof(struct udc_buf_info), NULL);

static enlace_usb_rx_t rx_cb;
static atomic_t activo;
static struct usbd_class_data *clase;
static K_SEM_DEFINE(tx_libres, ENLACE_USB_TX_COLA, ENLACE_USB_TX_COLA);
static struct cdc_acm_line_coding linea = {
	.dwDTERate = sys_cpu_to_le32(115200), .bCharFormat = 0, .bParityType = 0, .bDataBits = 8,
};

/* ---- Descriptores: los de un CDC ACM normal -------------------------------------- */

struct enlace_usb_desc {
	struct usb_association_descriptor iad;
	struct usb_if_descriptor if0;
	struct cdc_header_descriptor if0_header;
	struct cdc_cm_descriptor if0_cm;
	struct cdc_acm_descriptor if0_acm;
	struct cdc_union_descriptor if0_union;
	struct usb_ep_descriptor if0_int_ep;
	struct usb_if_descriptor if1;
	struct usb_ep_descriptor if1_in_ep;
	struct usb_ep_descriptor if1_out_ep;
	struct usb_desc_header nil_desc;
};

#define EP_DESC(dir, tipo, mps, intervalo)                                                  \
	{.bLength = sizeof(struct usb_ep_descriptor), .bDescriptorType = USB_DESC_ENDPOINT,  \
	 .bEndpointAddress = (dir), .bmAttributes = (tipo),                                   \
	 .wMaxPacketSize = sys_cpu_to_le16(mps), .bInterval = (intervalo)}

static struct enlace_usb_desc desc = {
	.iad = {.bLength = sizeof(struct usb_association_descriptor),
		.bDescriptorType = USB_DESC_INTERFACE_ASSOC, .bFirstInterface = 0,
		.bInterfaceCount = 2, .bFunctionClass = USB_BCC_CDC_CONTROL,
		.bFunctionSubClass = ACM_SUBCLASS},
	.if0 = {.bLength = sizeof(struct usb_if_descriptor),
		.bDescriptorType = USB_DESC_INTERFACE, .bInterfaceNumber = 0,
		.bNumEndpoints = 1, .bInterfaceClass = USB_BCC_CDC_CONTROL,
		.bInterfaceSubClass = ACM_SUBCLASS},
	.if0_header = {.bFunctionLength = sizeof(struct cdc_header_descriptor),
		       .bDescriptorType = USB_DESC_CS_INTERFACE,
		       .bDescriptorSubtype = HEADER_FUNC_DESC,
		       .bcdCDC = sys_cpu_to_le16(USB_SRN_1_1)},
	.if0_cm = {.bFunctionLength = sizeof(struct cdc_cm_descriptor),
		   .bDescriptorType = USB_DESC_CS_INTERFACE,
		   .bDescriptorSubtype = CALL_MANAGEMENT_FUNC_DESC, .bDataInterface = 1},
	.if0_acm = {.bFunctionLength = sizeof(struct cdc_acm_descriptor),
		    .bDescriptorType = USB_DESC_CS_INTERFACE,
		    .bDescriptorSubtype = ACM_FUNC_DESC, .bmCapabilities = BIT(1)},
	.if0_union = {.bFunctionLength = sizeof(struct cdc_union_descriptor),
		      .bDescriptorType = USB_DESC_CS_INTERFACE,
		      .bDescriptorSubtype = UNION_FUNC_DESC, .bControlInterface = 0,
		      .bSubordinateInterface0 = 1},
	.if0_int_ep = EP_DESC(EP_INT, USB_EP_TYPE_INTERRUPT, 16U, 10U),
	.if1 = {.bLength = sizeof(struct usb_if_descriptor),
		.bDescriptorType = USB_DESC_INTERFACE, .bInterfaceNumber = 1,
		.bNumEndpoints = 2, .bInterfaceClass = USB_BCC_CDC_DATA},
	.if1_in_ep = EP_DESC(EP_IN, USB_EP_TYPE_BULK, MPS, 0U),
	.if1_out_ep = EP_DESC(EP_OUT, USB_EP_TYPE_BULK, MPS, 0U),
	.nil_desc = {.bLength = 0, .bDescriptorType = 0},
};

static const struct usb_desc_header *desc_fs[] = {
	(struct usb_desc_header *)&desc.iad,       (struct usb_desc_header *)&desc.if0,
	(struct usb_desc_header *)&desc.if0_header, (struct usb_desc_header *)&desc.if0_cm,
	(struct usb_desc_header *)&desc.if0_acm,   (struct usb_desc_header *)&desc.if0_union,
	(struct usb_desc_header *)&desc.if0_int_ep, (struct usb_desc_header *)&desc.if1,
	(struct usb_desc_header *)&desc.if1_in_ep, (struct usb_desc_header *)&desc.if1_out_ep,
	(struct usb_desc_header *)&desc.nil_desc,
};

/* Las direcciones reales de los endpoints las asigna la pila al registrar la clase. */
static uint8_t ep_out(void)
{
	return desc.if1_out_ep.bEndpointAddress;
}

static uint8_t ep_in(void)
{
	return desc.if1_in_ep.bEndpointAddress;
}

/* ---- Recepción ------------------------------------------------------------------- */

static int encolar_rx(void)
{
	struct net_buf *buf = net_buf_alloc(&enlace_usb_rx_pool, K_NO_WAIT);

	if (buf == NULL) {
		return -ENOMEM;
	}
	udc_get_buf_info(buf)->ep = ep_out();
	const int err = usbd_ep_enqueue(clase, buf);

	if (err != 0) {
		net_buf_unref(buf);
	}
	return err;
}

static int al_terminar(struct usbd_class_data *const c_data, struct net_buf *buf, int err)
{
	const uint8_t ep = udc_get_buf_info(buf)->ep;

	ARG_UNUSED(c_data);
	if (ep == ep_out()) {
		if (err == 0 && buf->len > 0 && rx_cb != NULL) {
			rx_cb(buf->data, buf->len);
		}
		net_buf_unref(buf);
		if (atomic_get(&activo)) {
			(void)encolar_rx();
		}
	} else {
		net_buf_unref(buf);
		if (ep == ep_in()) {
			k_sem_give(&tx_libres);
		}
	}
	return 0;
}

/* ---- Envío ----------------------------------------------------------------------- */

int enlace_usb_enviar(const uint8_t *datos, size_t n, k_timeout_t espera)
{
	if (n == 0 || n > ENLACE_USB_TX_BYTES) {
		return -EINVAL;
	}
	if (!atomic_get(&activo)) {
		return -ENOTCONN;
	}
	if (k_sem_take(&tx_libres, espera) != 0) {
		return -EAGAIN;
	}
	struct net_buf *buf = net_buf_alloc(&enlace_usb_tx_pool, K_NO_WAIT);

	if (buf == NULL) {
		k_sem_give(&tx_libres);
		return -ENOMEM;
	}
	net_buf_add_mem(buf, datos, n);
	struct udc_buf_info *bi = udc_get_buf_info(buf);

	bi->ep = ep_in();
	/* Sin el paquete vacío final, el PC esperaría más datos si n es múltiplo de 64. */
	bi->zlp = (n % MPS) == 0;
	const int err = usbd_ep_enqueue(clase, buf);

	if (err != 0) {
		net_buf_unref(buf);
		k_sem_give(&tx_libres);
	}
	return err;
}

bool enlace_usb_conectado(void)
{
	return atomic_get(&activo) != 0;
}

/* ---- Peticiones de control del CDC ACM ----------------------------------------- */

static struct net_buf *al_host(struct usbd_class_data *const c_data,
			       const struct usb_setup_packet *const setup)
{
	if (setup->bRequest != GET_LINE_CODING) {
		return NULL;
	}
	const size_t n = MIN(sizeof(linea), setup->wLength);
	struct net_buf *buf = usbd_ep_ctrl_data_in_alloc(usbd_class_get_ctx(c_data), n);

	if (buf != NULL) {
		net_buf_add_mem(buf, &linea, n);
	}
	return buf;
}

static int al_dispositivo(struct usbd_class_data *const c_data,
			  const struct usb_setup_packet *const setup,
			  const struct net_buf *const buf)
{
	ARG_UNUSED(c_data);
	switch (setup->bRequest) {
	case SET_LINE_CODING:
		if (setup->wLength != sizeof(linea)) {
			return -ENOTSUP;
		}
		if (buf != NULL) {
			memcpy(&linea, buf->data, sizeof(linea));
		}
		return 0; /* la velocidad no importa en USB: la guardo y la devuelvo */
	case SET_CONTROL_LINE_STATE:
		return 0;
	default:
		return -ENOTSUP;
	}
}

static void al_activar(struct usbd_class_data *const c_data)
{
	ARG_UNUSED(c_data);
	if (!atomic_set(&activo, 1)) {
		for (int i = 0; i < ENLACE_USB_RX_COLA; i++) {
			(void)encolar_rx();
		}
	}
}

static void al_desactivar(struct usbd_class_data *const c_data)
{
	ARG_UNUSED(c_data);
	atomic_set(&activo, 0);
}

static void *dar_desc(struct usbd_class_data *const c_data, const enum usbd_speed speed)
{
	ARG_UNUSED(c_data);
	ARG_UNUSED(speed);
	return desc_fs;
}

static int al_iniciar(struct usbd_class_data *const c_data)
{
	clase = c_data;
	return 0;
}

static struct usbd_class_api enlace_usb_api = {
	.request = al_terminar,
	.enable = al_activar,
	.disable = al_desactivar,
	.control_to_host = al_host,
	.control_to_dev = al_dispositivo,
	.init = al_iniciar,
	.get_desc = dar_desc,
};

USBD_DEFINE_CLASS(enlace_usb, &enlace_usb_api, NULL, NULL);

/* ---- Dispositivo ----------------------------------------------------------------- */

USBD_DEVICE_DEFINE(consola_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
		   ENLACE_USB_VID, ENLACE_USB_PID);
USBD_DESC_LANG_DEFINE(consola_idioma);
USBD_DESC_MANUFACTURER_DEFINE(consola_fabricante, "Consola DSP");
USBD_DESC_PRODUCT_DEFINE(consola_producto, "Consola DSP (enlace de audio)");
USBD_DESC_CONFIG_DEFINE(consola_cfg_desc, "FS");
USBD_CONFIGURATION_DEFINE(consola_cfg, 0, 250, &consola_cfg_desc);

int enlace_usb_iniciar(enlace_usb_rx_t al_recibir)
{
	struct usbd_context *ctx = &consola_usbd;
	int err;

	rx_cb = al_recibir;
	err = usbd_add_descriptor(ctx, &consola_idioma);
	err = err ?: usbd_add_descriptor(ctx, &consola_fabricante);
	err = err ?: usbd_add_descriptor(ctx, &consola_producto);
	err = err ?: usbd_add_configuration(ctx, USBD_SPEED_FS, &consola_cfg);
	err = err ?: usbd_register_class(ctx, "enlace_usb", USBD_SPEED_FS, 1);
	if (err != 0) {
		return err;
	}
	/* Clase con dos interfaces y descriptor de asociación (IAD). */
	usbd_device_set_code_triple(ctx, USBD_SPEED_FS, USB_BCC_MISCELLANEOUS, 0x02, 0x01);
	err = usbd_init(ctx);
	return err ?: usbd_enable(ctx);
}
