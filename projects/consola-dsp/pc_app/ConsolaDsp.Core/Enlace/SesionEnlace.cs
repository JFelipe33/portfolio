// Sesión del PC con la placa (protocolo.md §5, §7 y §8). Máquina de estados de un solo
// hilo: el hilo del enlace llama a AlRecibir con los bytes que llegan y a Atender en cada
// vuelta; las órdenes de la interfaz llegan por ServicioEnlace a ese mismo hilo. Así no
// hay cerrojos y las pruebas la manejan paso a paso con un reloj falso.
//
// - Conexión: 00 + CONECTAR(sesión al azar); sin ESTADO en 100 ms, otra sesión.
// - Audio: solo mientras lo permite el crédito acumulado de §7 (CreditosPc).
// - Órdenes: una ranura por control; vale el último valor pedido, a lo sumo un envío cada
//   20 ms (50 cambios/s), ACK con espera de 100 ms y reintento como trama nueva.
using ConsolaDsp.Core.Protocolo;

namespace ConsolaDsp.Core.Enlace;

public enum EstadoConexion
{
    Desconectado,
    Conectando,
    Conectado,
}

/// <summary>Controles que se limitan por separado: las 5 bandas, volumen, silencio y preset.</summary>
public enum Control
{
    Banda0, Banda1, Banda2, Banda3, Banda4, Volumen, Silencio, Preset,
}

public sealed class SesionEnlace
{
    public const int EsperaAckMs = 100;
    public const int EsperaEstadoMs = 100;
    public const int PeriodoMinimoCambioMs = 1000 / 50;   // 50 cambios/s por control
    public const int MaxIntentos = 5;
    public const int SinCreditoMaxMs = 500;               // 50 CREDITO perdidos: placa caída
    public const int PeriodoPingMs = 1000;

    private sealed class Ranura
    {
        public Mensaje? Pendiente;
        public Mensaje? EnVuelo;
        public ushort SeqEnVuelo;
        public long EnviadoMs;
        public int Intentos;
        public long UltimoEnvioMs = long.MinValue / 2;
    }

    private readonly ITransporte _transporte;
    private readonly IReloj _reloj;
    private readonly Func<uint> _nuevaSesion;
    private readonly DecodificadorFlujo _decodificador = new();
    private readonly Ranura[] _ranuras = new Ranura[Enum.GetValues<Control>().Length];
    private readonly short[] _bloque = new short[Config.MuestrasAudio];
    private CreditosPc _creditos = new(0);
    private ushort _seq;
    private long _conectarMs;
    private long _creditoMs;
    private long _pingMs;

    public SesionEnlace(ITransporte transporte, IReloj reloj, Func<uint>? nuevaSesion = null)
    {
        _transporte = transporte;
        _reloj = reloj;
        _nuevaSesion = nuevaSesion ?? SesionAlAzar;
        for (int i = 0; i < _ranuras.Length; i++)
        {
            _ranuras[i] = new Ranura();
        }
    }

    public EstadoConexion Estado { get; private set; } = EstadoConexion.Desconectado;
    public uint Sesion => _creditos.Sesion;
    public CreditosPc Creditos => _creditos;
    public ContadoresError Errores => _decodificador.Errores;

    /// <summary>Tramas de la placa que el PC no entiende (tipo, longitud o rango malos): se cuentan.</summary>
    public long Descartadas { get; private set; }
    public long BloquesEnviados { get; private set; }
    public int? LatenciaMs { get; private set; }

    /// <summary>De dónde sale el audio; null = en pausa o detenido (no se envía audio).</summary>
    public IFuenteBloques? Fuente { get; set; }

    public event Action<EstadoConexion>? ConexionCambiada;
    public event Action<MensajeEstado>? EstadoRecibido;
    public event Action<MensajeAlarma>? AlarmaRecibida;
    /// <summary>Una orden no se aplicó: NACK definitivo o sin respuesta (Resultado null).</summary>
    public event Action<Mensaje, Resultado?>? OrdenFallida;
    public event Action<Mensaje>? OrdenConfirmada;
    public event Action? FinDeAudio;
    /// <summary>La fuente de audio falló al leer (archivo dañado): la reproducción se detuvo.</summary>
    public event Action<Exception>? ErrorDeAudio;

    /// <summary>Abre una sesión nueva: 00 + CONECTAR (§8, pasos 1–2).</summary>
    public void Iniciar()
    {
        uint sesion;
        do
        {
            sesion = _nuevaSesion();
        }
        while (sesion == 0 || sesion == _creditos.Sesion);
        _creditos = new CreditosPc(sesion);
        foreach (var r in _ranuras)
        {
            r.EnVuelo = null; // lo que iba en vuelo era de la sesión anterior
            r.Intentos = 0;
        }
        _transporte.Escribir(stackalloc byte[] { 0 });
        Enviar(new MensajeConectar(sesion));
        _conectarMs = _reloj.AhoraMs;
        CambiarEstado(EstadoConexion.Conectando);
    }

    public void Detener() => CambiarEstado(EstadoConexion.Desconectado);

    public void PedirBanda(int banda, AjusteBanda ajuste) =>
        Pedir(Control.Banda0 + banda, new MensajeSetBanda((byte)banda, ajuste));

    public void PedirVolumen(int pct, bool bypass) =>
        Pedir(Control.Volumen, new MensajeSetVolumen((byte)pct, bypass ? (byte)1 : (byte)0));

    public void PedirSilencio(bool activo) =>
        Pedir(Control.Silencio, new MensajeSilencio(activo ? (byte)1 : (byte)0));

    public void PedirPreset(OperacionPreset operacion, int numero) =>
        Pedir(Control.Preset, new MensajePreset(operacion, (byte)numero));

    private void Pedir(Control c, Mensaje m)
    {
        if (!m.EnRango())
        {
            throw new ArgumentOutOfRangeException(nameof(m), m, "orden fuera de rango");
        }
        var r = _ranuras[(int)c];
        r.Pendiente = m;   // el último valor reemplaza al que no salió todavía
        r.Intentos = 0;
    }

    /// <summary>Procesa bytes recibidos de la placa.</summary>
    public void AlRecibir(ReadOnlySpan<byte> datos) => _decodificador.Alimentar(datos, Procesar);

    /// <summary>Tiempos de espera, reintentos, órdenes pendientes y audio. Llamar seguido.</summary>
    public void Atender()
    {
        long ahora = _reloj.AhoraMs;
        if (Estado == EstadoConexion.Conectando && ahora - _conectarMs >= EsperaEstadoMs)
        {
            Iniciar(); // §8 paso 5: sesión nueva
            return;
        }
        if (Estado != EstadoConexion.Conectado)
        {
            return;
        }
        if (ahora - _creditoMs >= SinCreditoMaxMs)
        {
            Iniciar(); // la placa dejó de enviar créditos: reinicio o cable
            return;
        }
        AtenderOrdenes(ahora);
        if (ahora - _pingMs >= PeriodoPingMs)
        {
            _pingMs = ahora;
            Enviar(new MensajePing(unchecked((uint)ahora)));
        }
        EnviarAudio();
    }

    private void AtenderOrdenes(long ahora)
    {
        foreach (var r in _ranuras)
        {
            if (r.EnVuelo != null && ahora - r.EnviadoMs >= EsperaAckMs)
            {
                var sinAck = r.EnVuelo;
                r.EnVuelo = null;
                if (r.Pendiente == null)
                {
                    if (r.Intentos >= MaxIntentos)
                    {
                        OrdenFallida?.Invoke(sinAck, null);
                        continue;
                    }
                    r.Pendiente = sinAck; // reintento: misma orden, trama nueva
                }
            }
            if (r.Pendiente != null && ahora - r.UltimoEnvioMs >= PeriodoMinimoCambioMs)
            {
                var m = r.Pendiente;
                r.Pendiente = null;
                r.EnVuelo = m;
                r.SeqEnVuelo = Enviar(m);
                r.EnviadoMs = ahora;
                r.UltimoEnvioMs = ahora;
                r.Intentos++;
            }
        }
    }

    private void EnviarAudio()
    {
        while (Fuente != null && _creditos.Disponible >= Config.BytesAudio)
        {
            bool hay;
            try
            {
                hay = Fuente.Siguiente(_bloque);
            }
            catch (Exception e)
            {
                // A propósito, cualquier excepción: un archivo dañado (COM de Media Foundation,
                // WAV truncado…) solo detiene la reproducción; no corta el enlace ni la aplicación.
                Fuente = null;
                ErrorDeAudio?.Invoke(e);
                return;
            }
            if (!hay)
            {
                Fuente = null;
                FinDeAudio?.Invoke();
                return;
            }
            Enviar(new MensajeAudio(_bloque));
            BloquesEnviados++;
        }
    }

    private ushort Enviar(Mensaje m)
    {
        ushort seq = _seq;
        _seq = unchecked((ushort)(_seq + 1));
        _transporte.Escribir(Trama.Enlace(m, seq));
        _creditos.Enviada(seq, m.Tipo == TipoMensaje.Audio ? Config.BytesAudio : 0);
        return seq;
    }

    private void Procesar(TramaRecibida t)
    {
        if (Mensaje.Interpretar(t.Tipo, t.Carga, out var m) != Resultado.Ok || m == null)
        {
            Descartadas++;
            return;
        }
        switch (m)
        {
            case MensajeCredito c:
                if (c.Sesion != _creditos.Sesion)
                {
                    _creditos.Recibir(c.Sesion, c.Limite, c.Recibidos, c.UltimaSeq); // queda sin crédito
                    if (Estado == EstadoConexion.Conectado)
                    {
                        Iniciar(); // la placa se reinició (§7)
                    }
                    return;
                }
                _creditos.Recibir(c.Sesion, c.Limite, c.Recibidos, c.UltimaSeq);
                _creditoMs = _reloj.AhoraMs;
                break;
            case MensajeEstado e:
                if (e.Sesion != _creditos.Sesion)
                {
                    return; // respuesta a un CONECTAR viejo
                }
                if (Estado == EstadoConexion.Conectando)
                {
                    if (e.FsHz != Config.FsHz || e.BytesPorBloque != Config.BytesAudio)
                    {
                        CambiarEstado(EstadoConexion.Desconectado); // versión incompatible
                        return;
                    }
                    _creditoMs = _reloj.AhoraMs;
                    _pingMs = _reloj.AhoraMs;
                    CambiarEstado(EstadoConexion.Conectado);
                }
                EstadoRecibido?.Invoke(e);
                break;
            case MensajeAck a:
                ProcesarAck(a);
                break;
            case MensajeAlarma al:
                AlarmaRecibida?.Invoke(al);
                break;
            case MensajePong p:
                LatenciaMs = (int)unchecked((uint)_reloj.AhoraMs - p.Marca);
                break;
            default:
                Descartadas++; // un mensaje del sentido PC → placa no debería llegar
                break;
        }
    }

    private void ProcesarAck(MensajeAck a)
    {
        foreach (var r in _ranuras)
        {
            if (r.EnVuelo == null || r.SeqEnVuelo != a.Seq)
            {
                continue;
            }
            var m = r.EnVuelo;
            r.EnVuelo = null;
            bool guardar = m is MensajePreset { Operacion: OperacionPreset.Guardar };
            if (a.Resultado == Resultado.Ok)
            {
                r.Intentos = 0;
                OrdenConfirmada?.Invoke(m);
            }
            else if (a.Resultado == Resultado.Ocupado && !guardar && r.Intentos < MaxIntentos)
            {
                r.Pendiente ??= m; // OCUPADO: reintentar (§5)
            }
            else
            {
                // Guardar con audio sonando da OCUPADO (S6): reintentar no sirve, avisa.
                OrdenFallida?.Invoke(m, a.Resultado);
            }
            return;
        }
    }

    private void CambiarEstado(EstadoConexion e)
    {
        if (Estado == e)
        {
            return;
        }
        Estado = e;
        ConexionCambiada?.Invoke(e);
    }

    private static uint SesionAlAzar() => (uint)Random.Shared.NextInt64(1, uint.MaxValue);
}
