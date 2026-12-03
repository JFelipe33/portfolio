// Uso: ConsolaDsp.Prueba <puerto> <archivo.wav> [segundos] [perillas] [baudios=N]
// Reproduce el archivo en bucle por el puerto con ConsolaDsp.Core (sesión, créditos, ACK),
// igual que la aplicación. Con "perillas", mueve la banda de medios cada 30 ms entre
// −12 y +12 dB mientras suena (como arrastrar una perilla). Al final informa bloques
// enviados por segundo, vacíos de la placa (ALARMA), latencia, órdenes y errores.
using System.Diagnostics;
using System.Globalization;
using ConsolaDsp.Core;
using ConsolaDsp.Core.Audio;
using ConsolaDsp.Core.Enlace;
using ConsolaDsp.Core.Protocolo;

var inv = CultureInfo.InvariantCulture;
string puerto = args[0], ruta = args[1];
double segundos = args.Length > 2 ? double.Parse(args[2], inv) : 20;
bool perillas = args.Skip(3).Contains("perillas");
int baudios = args.Skip(3).Where(a => a.StartsWith("baudios=")).Select(a => int.Parse(a[8..], inv)).DefaultIfEmpty(ConsolaDsp.Core.Config.Baudios).First();

var transporte = new TransporteSerie(puerto, baudios);
transporte.Abrir();
using var servicio = new ServicioEnlace(transporte);
var s = servicio.Sesion;
int vacios = 0, finales = 0, confirmadas = 0, fallidas = 0;
EstadoConexion estado = EstadoConexion.Desconectado;
s.ConexionCambiada += e => estado = e;
s.AlarmaRecibida += a => Interlocked.Increment(ref vacios);
s.OrdenConfirmada += _ => Interlocked.Increment(ref confirmadas);
s.OrdenFallida += (_, _) => Interlocked.Increment(ref fallidas);
s.FinDeAudio += () => { Interlocked.Increment(ref finales); servicio.Encolar(x => x.Fuente = new ConversorConsola(new LectorWav(ruta))); };
servicio.Fallo += e => Console.WriteLine($"FALLO: {e.Message}");
servicio.Arrancar();

var reloj = Stopwatch.StartNew();
while (estado != EstadoConexion.Conectado && reloj.ElapsedMilliseconds < 5000) Thread.Sleep(10);
Console.WriteLine($"conectado: {estado == EstadoConexion.Conectado} en {reloj.ElapsedMilliseconds} ms");
if (estado != EstadoConexion.Conectado) return 1;

servicio.Encolar(x => x.PedirVolumen(100, false));
servicio.Encolar(x => x.Fuente = new ConversorConsola(new LectorWav(ruta)));
var t0 = reloj.Elapsed.TotalSeconds;
long b0 = s.BloquesEnviados;
int cambios = 0;
short[] ganancias = { 1200, 600, 0, -600, -1200, -600, 0, 600 };
while (reloj.Elapsed.TotalSeconds - t0 < segundos)
{
    if (perillas)
    {
        short g = ganancias[cambios++ % ganancias.Length];
        servicio.Encolar(x => x.PedirBanda(2, new AjusteBanda(TipoBanda.Pico, 1000, g, 1000)));
    }
    Thread.Sleep(30);
}
double dt = reloj.Elapsed.TotalSeconds - t0;
long bloques = s.BloquesEnviados - b0;
Console.WriteLine(string.Format(inv,
    "bloques={0} en {1:F1} s -> {2:F1} bloques/s (esperado 100); vacios(ALARMA)={3}; latencia={4} ms; " +
    "cambios pedidos={5} confirmados={6} fallidos={7}; errores cobs={8} crc={9} longitud={10}; fin de archivo={11}",
    bloques, dt, bloques / dt, vacios, s.LatenciaMs, cambios, confirmadas, fallidas,
    s.Errores.Cobs, s.Errores.Crc, s.Errores.Longitud, finales));
return 0;
