// Hilo del enlace: dueño único de la sesión y del transporte. La interfaz le encola
// acciones; él las ejecuta, lee lo que llegó (espera bloqueante corta en el puerto, sin
// sondeo activo) y llama a Atender. Los eventos de la sesión salen en este hilo: la
// interfaz debe pasarlos a su propio hilo.
using System.Collections.Concurrent;

namespace ConsolaDsp.Core.Enlace;

public sealed class ServicioEnlace : IDisposable
{
    private const int EsperaLecturaMs = 2;

    private readonly ITransporte _transporte;
    private readonly ConcurrentQueue<Action<SesionEnlace>> _cola = new();
    private readonly Thread _hilo;
    private volatile bool _salir;

    public ServicioEnlace(ITransporte transporte, IReloj? reloj = null)
    {
        _transporte = transporte;
        Sesion = new SesionEnlace(transporte, reloj ?? new RelojSistema());
        _hilo = new Thread(Bucle) { IsBackground = true, Name = "enlace", Priority = ThreadPriority.AboveNormal };
    }

    /// <summary>Solo para suscribirse a eventos antes de Arrancar; el resto, con Encolar.</summary>
    public SesionEnlace Sesion { get; }

    /// <summary>Error de E/S que cerró el enlace (cable desconectado, puerto tomado).</summary>
    public event Action<Exception>? Fallo;

    public void Arrancar()
    {
        Encolar(s => s.Iniciar());
        _hilo.Start();
    }

    public void Encolar(Action<SesionEnlace> accion) => _cola.Enqueue(accion);

    private void Bucle()
    {
        var bufer = new byte[8192];
        try
        {
            while (!_salir)
            {
                while (_cola.TryDequeue(out var accion))
                {
                    accion(Sesion);
                }
                int n = _transporte.Leer(bufer, EsperaLecturaMs);
                if (n > 0)
                {
                    Sesion.AlRecibir(bufer.AsSpan(0, n));
                }
                Sesion.Atender();
            }
        }
        catch (Exception e) when (e is IOException or InvalidOperationException or UnauthorizedAccessException or TimeoutException)
        {
            Sesion.Detener();
            if (!_salir) // si cerró el usuario, el error viene del cierre: no se avisa
            {
                Fallo?.Invoke(e);
            }
        }
    }

    /// <summary>Detiene el hilo (hasta 0,5 s) y cierra el puerto; conviene llamarlo fuera del hilo de la UI.</summary>
    public void Dispose()
    {
        _salir = true;
        Fallo = null;
        if (_hilo.IsAlive)
        {
            _hilo.Join(500);
        }
        _transporte.Dispose();
    }
}
