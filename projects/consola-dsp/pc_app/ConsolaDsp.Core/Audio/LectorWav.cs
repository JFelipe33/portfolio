// Lector WAV propio y multiplataforma (RIFF/WAVE): PCM de 8, 16, 24 y 32 bits y float de
// 32 y 64 bits, también en WAVE_FORMAT_EXTENSIBLE, con cualquier número de canales. Sirve
// en las pruebas de WSL y en Windows para los WAV sin pasar por Media Foundation.
using System.Buffers.Binary;
using System.Text;
using static ConsolaDsp.Core.Audio.Decodificadores;

namespace ConsolaDsp.Core.Audio;

public sealed class LectorWav : IDecodificador
{
    private const ushort FormatoPcm = 1;
    private const ushort FormatoFloat = 3;
    private const ushort FormatoExtensible = 0xFFFE;

    private readonly Stream _flujo;
    private readonly bool _esFloat;
    private readonly int _bits;
    private readonly int _bytesCuadro;
    private readonly long _inicioDatos;
    private readonly long _cuadros;
    private long _cuadroActual;
    private byte[] _crudo = Array.Empty<byte>();

    public LectorWav(string ruta) : this(File.OpenRead(ruta)) { }

    public LectorWav(Stream flujo)
    {
        _flujo = flujo;
        try
        {
            (_esFloat, _bits, _bytesCuadro, _inicioDatos, _cuadros, FrecuenciaHz, Canales) = Analizar(flujo);
        }
        catch
        {
            flujo.Dispose(); // el lector es dueño del flujo también si falla
            throw;
        }
    }

    private static (bool EsFloat, int Bits, int BytesCuadro, long InicioDatos, long Cuadros, int Fs, int Canales)
        Analizar(Stream flujo)
    {
        int canales = 0, fs = 0, bytesCuadro = 0, bits = 0;
        long inicio, cuadros;
        var lector = new BinaryReader(flujo, Encoding.ASCII, leaveOpen: true);
        if (Id(lector) != "RIFF")
        {
            throw new FormatoNoSoportadoException("El archivo no es un WAV válido.");
        }
        lector.ReadUInt32();
        if (Id(lector) != "WAVE")
        {
            throw new FormatoNoSoportadoException("El archivo no es un WAV válido.");
        }
        ushort formato = 0;
        bool hayFmt = false;
        while (true)
        {
            if (flujo.Position + 8 > flujo.Length)
            {
                throw new FormatoNoSoportadoException("El WAV no tiene datos de audio.");
            }
            string id = Id(lector);
            uint tam = lector.ReadUInt32();
            long siguiente = flujo.Position + tam + (tam & 1); // los trozos van alineados a 2
            if (id == "fmt ")
            {
                formato = lector.ReadUInt16();
                canales = lector.ReadUInt16();
                fs = (int)lector.ReadUInt32();
                lector.ReadUInt32();                // bytes por segundo
                bytesCuadro = lector.ReadUInt16(); // alineación de bloque
                bits = lector.ReadUInt16();
                if (formato == FormatoExtensible && tam >= 40)
                {
                    lector.ReadUInt16();            // tamaño de la extensión
                    lector.ReadUInt16();            // bits válidos
                    lector.ReadUInt32();            // máscara de canales
                    formato = lector.ReadUInt16();  // los 2 primeros bytes del GUID del subformato
                }
                hayFmt = true;
            }
            else if (id == "data")
            {
                if (!hayFmt)
                {
                    throw new FormatoNoSoportadoException("El WAV está dañado (falta el formato).");
                }
                inicio = flujo.Position;
                long tamDatos = Math.Min(tam, flujo.Length - inicio);
                cuadros = bytesCuadro > 0 ? tamDatos / bytesCuadro : 0;
                break;
            }
            flujo.Position = siguiente;
        }
        bool esFloat = formato == FormatoFloat;
        bool soportado = canales > 0 && fs > 0
            && ((formato == FormatoPcm && bits is 8 or 16 or 24 or 32)
                || (esFloat && bits is 32 or 64))
            && bytesCuadro == canales * (bits / 8);
        if (!soportado)
        {
            throw new FormatoNoSoportadoException(
                $"Este WAV ({bits} bits, formato {formato}) no se puede leer. Conviértelo a PCM de 16 o 24 bits.");
        }
        return (esFloat, bits, bytesCuadro, inicio, cuadros, fs, canales);
    }

    public int FrecuenciaHz { get; }
    public int Canales { get; }
    public int Bits => _bits;
    public bool EsFloat => _esFloat;
    public TimeSpan Duracion => TimeSpan.FromSeconds((double)_cuadros / FrecuenciaHz);

    public int Leer(float[] destino, int cuadros)
    {
        cuadros = (int)Math.Min(cuadros, _cuadros - _cuadroActual);
        if (cuadros <= 0)
        {
            return 0;
        }
        int bytes = cuadros * _bytesCuadro;
        if (_crudo.Length < bytes)
        {
            _crudo = new byte[bytes];
        }
        int leidos = 0;
        while (leidos < bytes)
        {
            int n = _flujo.Read(_crudo, leidos, bytes - leidos);
            if (n == 0)
            {
                break;
            }
            leidos += n;
        }
        cuadros = leidos / _bytesCuadro;
        int muestras = cuadros * Canales;
        var c = _crudo.AsSpan();
        int paso = _bits / 8;
        for (int i = 0; i < muestras; i++)
        {
            var s = c.Slice(i * paso, paso);
            destino[i] = (_bits, _esFloat) switch
            {
                (8, false) => (s[0] - 128) / 128f,
                (16, false) => BinaryPrimitives.ReadInt16LittleEndian(s) / 32768f,
                (24, false) => ((s[0] | (s[1] << 8) | (s[2] << 16)) << 8 >> 8) / 8388608f,
                (32, false) => (float)(BinaryPrimitives.ReadInt32LittleEndian(s) / 2147483648.0),
                (32, true) => BinaryPrimitives.ReadSingleLittleEndian(s),
                _ => (float)BinaryPrimitives.ReadDoubleLittleEndian(s),
            };
        }
        _cuadroActual += cuadros;
        return cuadros;
    }

    public void Posicionar(TimeSpan tiempo)
    {
        long cuadro = Math.Clamp((long)(tiempo.TotalSeconds * FrecuenciaHz), 0, _cuadros);
        _flujo.Position = _inicioDatos + cuadro * _bytesCuadro;
        _cuadroActual = cuadro;
    }

    public void Dispose() => _flujo.Dispose();

    private static string Id(BinaryReader r) => Encoding.ASCII.GetString(r.ReadBytes(4));
}
