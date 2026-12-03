// El enlace ve el puerto solo a través de esta interfaz: en las pruebas se reemplaza por
// un transporte en memoria que registra bytes (sin lógica de la placa).
namespace ConsolaDsp.Core.Enlace;

public interface ITransporte : IDisposable
{
    bool Abierto { get; }

    /// <summary>Escribe todos los bytes (bloquea hasta entregarlos al controlador).</summary>
    void Escribir(ReadOnlySpan<byte> datos);

    /// <summary>Lee lo disponible, esperando como mucho <paramref name="esperaMs"/>; 0 si no llegó nada.</summary>
    int Leer(Span<byte> destino, int esperaMs);
}
