// Puerto serie hacia la placa: el USB nativo del ESP32-S3, que se presenta como un puerto
// serie CDC ACM (VID 2FE3, PID 00D5; firmware/app_procpu/src/enlace_usb.c). En USB la
// velocidad en baudios no significa nada: la fijo en 115200 solo porque SerialPort pide
// una. DTR y RTS apagados. Sin asignaciones por trama: búfer de lectura propio y
// escritura por Span; ReadTimeout se fija una sola vez (en Windows cada cambio es una
// llamada SetCommTimeouts).
using System.IO.Ports;

namespace ConsolaDsp.Core.Enlace;

public sealed class TransporteSerie : ITransporte
{
    public const int EsperaLecturaMs = 2;

    private readonly SerialPort _puerto;
    private readonly byte[] _lectura = new byte[8192];

    /// <summary>Identificador USB de la placa (VID y PID de enlace_usb.h).</summary>
    public const string IdUsbPlaca = "VID_2FE3&PID_00D5";

    public TransporteSerie(string nombrePuerto)
    {
        _puerto = new SerialPort(nombrePuerto, 115200, Parity.None, 8, StopBits.One)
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

    /// <summary>
    /// El COM de la placa, si está conectada: lo busco en el registro de Windows por su
    /// VID/PID. Devuelve null si no está o si no es Windows.
    /// </summary>
    public static string? PuertoDeLaPlaca()
    {
        if (!OperatingSystem.IsWindows())
        {
            return null;
        }
        var presentes = new HashSet<string>(Puertos(), StringComparer.OrdinalIgnoreCase);
        using var usb = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\USB");
        if (usb == null)
        {
            return null;
        }
        foreach (var nombre in usb.GetSubKeyNames().Where(n => n.StartsWith(IdUsbPlaca, StringComparison.OrdinalIgnoreCase)))
        {
            using var dispositivo = usb.OpenSubKey(nombre);
            foreach (var instancia in dispositivo?.GetSubKeyNames() ?? Array.Empty<string>())
            {
                using var parametros = dispositivo!.OpenSubKey(instancia + @"\Device Parameters");
                if (parametros?.GetValue("PortName") is string com && presentes.Contains(com))
                {
                    return com;
                }
            }
        }
        return null;
    }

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
