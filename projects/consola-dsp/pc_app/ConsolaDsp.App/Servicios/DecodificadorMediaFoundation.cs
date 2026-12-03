// IDecodificador de Windows: Media Foundation vía NAudio abre lo que Windows sepa
// decodificar (MP3, AAC/M4A, FLAC, WMA, WAV…). La salida es float intercalado con la
// frecuencia y los canales del archivo; ConversorConsola la lleva a 44,1 kHz estéreo.
using System.IO;
using System.Runtime.InteropServices;
using ConsolaDsp.Core.Audio;
using NAudio.Wave;

namespace ConsolaDsp.App.Servicios;

public sealed class DecodificadorMediaFoundation : IDecodificador
{
    private readonly MediaFoundationReader _lector;
    private readonly ISampleProvider _muestras;

    public DecodificadorMediaFoundation(string ruta)
    {
        // El lector de MF se crea al primer Read en el hilo que lee (el del enlace).
        _lector = new MediaFoundationReader(ruta);
        _muestras = _lector.ToSampleProvider();
    }

    public int FrecuenciaHz => _lector.WaveFormat.SampleRate;
    public int Canales => _lector.WaveFormat.Channels;
    public TimeSpan Duracion => _lector.TotalTime;

    public int Leer(float[] destino, int cuadros) => _muestras.Read(destino, 0, cuadros * Canales) / Canales;

    public void Posicionar(TimeSpan tiempo) => _lector.CurrentTime = tiempo;

    public void Dispose() => _lector.Dispose();
}

public static class FabricaDecodificador
{
    public const string Filtro = "Audio|*.mp3;*.wav;*.flac;*.m4a;*.aac;*.wma;*.ogg|Todos los archivos|*.*";

    /// <summary>Extensiones que se buscan en la carpeta de música.</summary>
    public static readonly string[] Extensiones = { ".mp3", ".wav", ".flac", ".m4a", ".aac", ".wma", ".ogg" };

    public static bool EsAudio(string ruta) =>
        Extensiones.Contains(Path.GetExtension(ruta), StringComparer.OrdinalIgnoreCase);

    /// <summary>WAV con el lector propio; lo demás (o un WAV raro) con Media Foundation.</summary>
    public static IDecodificador Abrir(string ruta)
    {
        if (Path.GetExtension(ruta).Equals(".wav", StringComparison.OrdinalIgnoreCase))
        {
            try
            {
                return new LectorWav(ruta);
            }
            catch (Decodificadores.FormatoNoSoportadoException)
            {
                // sigue con Media Foundation
            }
        }
        try
        {
            return new DecodificadorMediaFoundation(ruta);
        }
        catch (Exception e) when (e is COMException or InvalidOperationException or ArgumentException)
        {
            throw new Decodificadores.FormatoNoSoportadoException(
                "Windows no puede abrir este archivo. Prueba con MP3, WAV, FLAC o AAC.");
        }
    }
}
