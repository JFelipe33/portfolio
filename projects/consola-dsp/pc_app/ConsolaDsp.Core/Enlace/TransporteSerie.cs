// Puerto serie hacia el puente USB-UART de la placa (CH343): 4 Mbaud 8N1 y DTR/RTS apagados, porque en esta placa
// mover cualquiera de las dos reinicia el ESP32-S3 (protocolo.md §1). Sin asignaciones por
// trama: búfer de lectura propio y escritura por Span; ReadTimeout se fija una sola vez
// (en Windows cada cambio es una llamada SetCommTimeouts).
using System.IO.Ports;

namespace ConsolaDsp.Core.Enlace;

public sealed class TransporteSerie : ITransporte
{
    public const int EsperaLecturaMs = 2;

    private readonly SerialPort _puerto;
    private readonly byte[] _lectura = new byte[8192];

    public TransporteSerie(string nombrePuerto, int baudios = Config.Baudios)
    {
        _puerto = new SerialPort(nombrePuerto, baudios, Parity.None, 8, StopBits.One)
        {
            Handshake = Handshake.None,
            DtrEnable = false,
            RtsEnable = false,
            ReadBufferSize = 1 << 16,
            WriteBufferSize = 1 << 16,
            WriteTimeout = 500,
            ReadTimeout = EsperaLecturaMs, // espera bloqueante corta en el controlador, sin sondeo
        };
    }

    public static string[] Puertos() => SerialPort.GetPortNames();

    public bool Abierto => _puerto.IsOpen;

    public void Abrir() => _puerto.Open();

    public void Escribir(ReadOnlySpan<byte> datos) => _puerto.BaseStream.Write(datos);

    /// <summary>Lee lo disponible; si no hay nada espera ReadTimeout (fijo, <paramref name="esperaMs"/> se ignora).</summary>
    public int Leer(Span<byte> destino, int esperaMs)
    {
        int pedir = Math.Min(destino.Length, _lectura.Length);
        int n;
        try
        {
            // Read devuelve en cuanto hay al menos un byte: todo lo disponible hasta 'pedir'.
            n = _puerto.Read(_lectura, 0, pedir);
        }
        catch (TimeoutException)
        {
            return 0;
        }
        _lectura.AsSpan(0, n).CopyTo(destino);
        return n;
    }

    public void Dispose()
    {
        if (_puerto.IsOpen)
        {
            _puerto.Close();
        }
        _puerto.Dispose();
    }
}
