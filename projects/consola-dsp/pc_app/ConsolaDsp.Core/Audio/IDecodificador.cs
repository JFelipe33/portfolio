// Fuente de audio decodificado, en float intercalado. En Windows la implementa Media
// Foundation (vía NAudio, en ConsolaDsp.App); en todas partes, el lector WAV propio.
namespace ConsolaDsp.Core.Audio;

public interface IDecodificador : IDisposable
{
    int FrecuenciaHz { get; }
    int Canales { get; }
    TimeSpan Duracion { get; }

    /// <summary>Lee hasta <paramref name="cuadros"/> cuadros intercalados en [-1, 1]; 0 al terminar.</summary>
    int Leer(float[] destino, int cuadros);

    void Posicionar(TimeSpan tiempo);
}

public static class Decodificadores
{
    /// <summary>Formato que el lector no sabe abrir: el mensaje dice qué hacer.</summary>
    public sealed class FormatoNoSoportadoException(string mensaje) : Exception(mensaje);
}
