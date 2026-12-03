// Reloj en milisegundos inyectable: la sesión mide tiempos de espera (ACK, conexión,
// límite de 50 cambios/s) con él, y las pruebas lo avanzan a mano.
using System.Diagnostics;

namespace ConsolaDsp.Core.Enlace;

public interface IReloj
{
    long AhoraMs { get; }
}

public sealed class RelojSistema : IReloj
{
    private readonly Stopwatch _sw = Stopwatch.StartNew();
    public long AhoraMs => _sw.ElapsedMilliseconds;
}

/// <summary>Fuente de bloques de audio ya convertidos: 1920 muestras de 24 bits (960 estéreo) por bloque.</summary>
public interface IFuenteBloques
{
    /// <summary>Llena <paramref name="destino"/> con el bloque siguiente; false al terminar.</summary>
    bool Siguiente(int[] destino);
}
