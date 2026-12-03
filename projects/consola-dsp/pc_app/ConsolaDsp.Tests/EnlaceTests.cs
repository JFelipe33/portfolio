// Sesión del PC con un transporte en memoria que solo registra los bytes escritos (no
// emula la placa: las respuestas de la placa son tramas escritas a mano en cada prueba)
// y un reloj que avanza a mano. Comprueba conexión, regulación por créditos (§7),
// ACK con espera y reintento (§5) y el límite de 50 cambios/s por control.
using ConsolaDsp.Core;
using ConsolaDsp.Core.Enlace;
using ConsolaDsp.Core.Protocolo;
using Xunit;

namespace ConsolaDsp.Tests;

public class EnlaceTests
{
    private sealed class TransporteMemoria : ITransporte
    {
        public readonly List<byte> Escritos = new();
        public bool Abierto => true;
        public void Escribir(ReadOnlySpan<byte> datos) => Escritos.AddRange(datos.ToArray());
        public int Leer(Span<byte> destino, int esperaMs) => 0;
        public void Dispose() { }

        /// <summary>Decodifica y vacía lo escrito.</summary>
        public List<(ushort Seq, Mensaje M)> Tomar()
        {
            var lista = new List<(ushort, Mensaje)>();
            new DecodificadorFlujo().Alimentar(Escritos.ToArray(), t =>
            {
                Assert.Equal(Resultado.Ok, Mensaje.Interpretar(t.Tipo, t.Carga, out var m));
                lista.Add((t.Seq, m!));
            });
            Escritos.Clear();
            return lista;
        }
    }

    private sealed class RelojFalso : IReloj
    {
        public long AhoraMs { get; set; }
    }

    private sealed class Silencio : IFuenteBloques
    {
        public bool Siguiente(int[] destino)
        {
            Array.Clear(destino);
            return true;
        }
    }

    private readonly TransporteMemoria _t = new();
    private readonly RelojFalso _reloj = new();
    private readonly SesionEnlace _s;
    private uint _proximaSesion = 0x1000;
    private ushort _seqPlaca = 0x8000;

    public EnlaceTests()
    {
        _s = new SesionEnlace(_t, _reloj, () => _proximaSesion++);
    }

    private void Placa(Mensaje m) => _s.AlRecibir(Trama.Enlace(m, _seqPlaca++));

    private static MensajeEstado Estado(uint sesion) => new(MensajeEstado.VersionProtocolo, 0, 50, 0, sesion, Config.FsHz, Config.BytesAudio,
        25 * Config.BytesAudio, 13 * Config.BytesAudio, Config.NumBandas, Enumerable.Range(0, Config.NumBandas).Select(AjusteBanda.PorOmision).ToArray());

    /// <summary>Conecta y devuelve el seq del CONECTAR aceptado.</summary>
    private ushort Conectar()
    {
        _s.Iniciar();
        var (seq, m) = Assert.Single(_t.Tomar());
        var c = Assert.IsType<MensajeConectar>(m);
        Placa(Estado(c.Sesion));
        Assert.Equal(EstadoConexion.Conectado, _s.Estado);
        return seq;
    }

    private static int Audios(List<(ushort Seq, Mensaje M)> l) => l.Count(x => x.M is MensajeAudio);

    [Fact]
    public void Conexion_EmpiezaCon00YReintentaConSesionNueva()
    {
        _s.Iniciar();
        Assert.Equal(0, _t.Escritos[0]);
        var c1 = Assert.IsType<MensajeConectar>(Assert.Single(_t.Tomar()).M);
        _reloj.AhoraMs = 99;
        _s.Atender();
        Assert.Empty(_t.Tomar());
        _reloj.AhoraMs = 100; // sin ESTADO en 100 ms: CONECTAR con otra sesión
        _s.Atender();
        var c2 = Assert.IsType<MensajeConectar>(Assert.Single(_t.Tomar()).M);
        Assert.NotEqual(c1.Sesion, c2.Sesion);
        Placa(Estado(c1.Sesion)); // respuesta a la sesión vieja: se ignora
        Assert.Equal(EstadoConexion.Conectando, _s.Estado);
        Placa(Estado(c2.Sesion));
        Assert.Equal(EstadoConexion.Conectado, _s.Estado);
    }

    [Fact]
    public void Audio_ReguladoPorElCreditoAcumulado()
    {
        ushort sc = Conectar();
        uint ses = _s.Sesion;
        _s.Fuente = new Silencio();
        _s.Atender();
        Assert.Equal(0, Audios(_t.Tomar())); // sin CREDITO no hay crédito

        const uint B = Config.BytesAudio;
        Placa(new MensajeCredito(ses, 25 * B, 0, sc)); // búfer vacío: 25 bloques
        _s.Atender();
        var env = _t.Tomar().Where(x => x.M is MensajeAudio).ToList();
        Assert.Equal(25, env.Count);
        _s.Atender();
        Assert.Equal(0, Audios(_t.Tomar()));

        // La placa consumió 3 y recibió todo: 3 más.
        Placa(new MensajeCredito(ses, 28 * B, 25 * B, env[^1].Seq));
        _s.Atender();
        var mas = _t.Tomar().Where(x => x.M is MensajeAudio).ToList();
        Assert.Equal(3, mas.Count);

        // CREDITO atrasado (solo vio hasta la 10.ª): descuenta las 18 en tránsito.
        Placa(new MensajeCredito(ses, 30 * B, 10 * B, env[9].Seq));
        _s.Atender();
        var dos = _t.Tomar().Where(x => x.M is MensajeAudio).ToList();
        Assert.Equal(2, dos.Count); // 30 − (10 + 18)
        Assert.Equal(30 * B, _s.Creditos.Enviados);

        // Se perdió una trama: R real 29 de 30 enviadas; con L = 31 caben 2.
        Placa(new MensajeCredito(ses, 31 * B, 29 * B, dos[^1].Seq));
        _s.Atender();
        Assert.Equal(2, Audios(_t.Tomar()));
    }

    private sealed class FuenteDanada : IFuenteBloques
    {
        public bool Siguiente(int[] destino) => throw new EndOfStreamException("WAV truncado");
    }

    [Fact]
    public void Audio_ArchivoDanadoDetieneLaReproduccionSinCortarElEnlace()
    {
        ushort sc = Conectar();
        Exception? error = null;
        _s.ErrorDeAudio += e => error = e;
        _s.Fuente = new FuenteDanada();
        Placa(new MensajeCredito(_s.Sesion, 25 * Config.BytesAudio, 0, sc));
        _s.Atender(); // no lanza
        Assert.IsType<EndOfStreamException>(error);
        Assert.Null(_s.Fuente);
        Assert.Equal(EstadoConexion.Conectado, _s.Estado);
    }

    private const uint BloqueB = Config.BytesAudio;

    [Fact]
    public void Creditos_ContadoresQueDanLaVuelta()
    {
        const uint B = BloqueB;
        uint r0 = uint.MaxValue - B + 1;                      // R a un bloque de 2^32
        var c = new CreditosPc(7, uint.MaxValue - 2 * B + 1); // E a dos bloques de 2^32
        c.Enviada(1, 0);
        c.Recibir(7, unchecked(r0 + 25 * B), r0, 1);
        Assert.Equal((int)(25 * B), c.Disponible);
        for (ushort s = 2; s <= 4; s++)
        {
            c.Enviada(s, (int)B); // E da la vuelta en la segunda
        }
        Assert.Equal((int)(22 * B), c.Disponible);
        c.Recibir(7, unchecked(r0 + 26 * B), unchecked(r0 + 3 * B), 4); // R también da la vuelta
        Assert.Equal((int)(23 * B), c.Disponible);
    }

    [Fact]
    public void Creditos_SeqFueraDeLaHistoriaQuedaSinCredito()
    {
        var c = new CreditosPc(7);
        for (ushort s = 0; s < CreditosPc.Historia + 2; s++)
        {
            c.Enviada(s, 0);
        }
        Assert.False(c.Recibir(7, 25 * BloqueB, 0, 0)); // la trama 0 ya salió de la historia
        Assert.Equal(0, c.Disponible);
        Assert.True(c.Recibir(7, 25 * BloqueB, 0, CreditosPc.Historia + 1));
    }

    [Fact]
    public void Creditos_TramaAudioPerdidaSeRecalculaConElSiguienteCredito()
    {
        const uint B = BloqueB;
        var c = new CreditosPc(7);
        c.Enviada(0, 0);
        c.Recibir(7, 3 * B, 0, 0);
        for (ushort s = 1; s <= 3; s++)
        {
            c.Enviada(s, (int)B);
        }
        Assert.Equal(0, c.Disponible);
        c.Recibir(7, 5 * B, 2 * B, 3); // la placa vio la 3 pero aceptó solo 2: una se perdió
        Assert.Equal((int)(3 * B), c.Disponible); // L − (R + 0) = 5 − 2
    }

    [Fact]
    public void Audio_CreditoDeOtraSesionReconecta()
    {
        ushort sc = Conectar();
        _s.Fuente = new Silencio();
        Placa(new MensajeCredito(0, 25 * Config.BytesAudio, 0, sc)); // la placa se reinició
        _s.Atender();
        var l = _t.Tomar();
        Assert.Equal(0, Audios(l));
        Assert.Contains(l, x => x.M is MensajeConectar);
        Assert.Equal(EstadoConexion.Conectando, _s.Estado);
    }

    [Fact]
    public void Orden_SinAckSeReintentaComoTramaNueva()
    {
        Conectar();
        _s.PedirVolumen(70, false);
        _s.Atender();
        var (seq1, m1) = Assert.Single(_t.Tomar());
        Assert.Equal(new MensajeSetVolumen(70, 0), m1);
        _reloj.AhoraMs = 99;
        _s.Atender();
        Assert.Empty(_t.Tomar());
        _reloj.AhoraMs = 100;
        _s.Atender();
        var (seq2, m2) = Assert.Single(_t.Tomar());
        Assert.Equal(m1, m2);
        Assert.NotEqual(seq1, seq2);
        Placa(new MensajeAck(seq2, (byte)TipoMensaje.SetVolumen, Resultado.Ok));
        _reloj.AhoraMs = 300;
        _s.Atender();
        Assert.Empty(_t.Tomar());
    }

    [Fact]
    public void Orden_GuardarConAudioSonandoAvisaOcupadoSinReintentar()
    {
        Conectar();
        (Mensaje, Resultado?)? fallo = null;
        _s.OrdenFallida += (m, r) => fallo = (m, r);
        _s.PedirPreset(OperacionPreset.Guardar, 5);
        _s.Atender();
        var (seq, _) = Assert.Single(_t.Tomar());
        Placa(new MensajeAck(seq, (byte)TipoMensaje.Preset, Resultado.Ocupado));
        Assert.Equal(Resultado.Ocupado, fallo?.Item2);
        _reloj.AhoraMs = 300;
        _s.Atender();
        Assert.Empty(_t.Tomar());
    }

    [Fact]
    public void Orden_Limite50CambiosPorSegundoYGanaElUltimo()
    {
        ushort sc = Conectar();
        int enviadas = 0;
        MensajeSetBanda? ultima = null;
        for (int ms = 0; ms < 1000; ms++)
        {
            _reloj.AhoraMs = ms;
            if (ms % 100 == 0)
            {
                Placa(new MensajeCredito(_s.Sesion, 0, 0, sc)); // mantiene viva la sesión
            }
            int cdb = (ms % 48 - 24) * 50;
            _s.PedirBanda(2, new AjusteBanda(TipoBanda.Pico, 1000, (short)cdb, 1000));
            _s.Atender();
            foreach (var (seq, m) in _t.Tomar())
            {
                if (m is MensajeSetBanda b)
                {
                    enviadas++;
                    ultima = b;
                    Placa(new MensajeAck(seq, (byte)TipoMensaje.SetBanda, Resultado.Ok));
                }
            }
        }
        Assert.InRange(enviadas, 45, 50);
        _reloj.AhoraMs = 1100;
        _s.Atender();
        var final = Assert.Single(_t.Tomar().Where(x => x.M is MensajeSetBanda)).M;
        Assert.Equal((short)((999 % 48 - 24) * 50), ((MensajeSetBanda)final).Ajuste.GananciaCdb); // el último pedido llega
        Assert.NotNull(ultima);
    }
}
