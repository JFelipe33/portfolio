// Convierte cualquier IDecodificador al formato de la consola (diseno.md §5): mezcla a
// estéreo, remuestrea a 44,1 kHz, limita suave los picos sobre −1 dBFS, pasa a 24 bits
// con dither TPDF y entrega bloques de 441 muestras
// estéreo, que es lo que lleva una trama AUDIO. El último bloque se completa con silencio.
using ConsolaDsp.Core.Protocolo;

namespace ConsolaDsp.Core.Audio;

public sealed class ConversorConsola : Enlace.IFuenteBloques, IDisposable
{
    private const int CuadrosPorLectura = 2048;
    private const float MenosTresDb = 0.70710678f;

    private readonly IDecodificador _dec;
    private readonly Remuestreador _rem;
    private readonly float[] _lectura;
    private readonly float[] _estereo = new float[CuadrosPorLectura * 2];
    private readonly List<float> _salida = new();
    private int _consumidas;   // muestras de _salida ya entregadas
    private bool _finEntrada;
    private bool _terminado;
    private long _cuadrosEntregados;

    public ConversorConsola(IDecodificador decodificador)
    {
        _dec = decodificador;
        _lectura = new float[CuadrosPorLectura * Math.Max(1, decodificador.Canales)];
        _rem = new Remuestreador(decodificador.FrecuenciaHz, Config.FsHz);
    }

    public TimeSpan Duracion => _dec.Duracion;

    /// <summary>Tiempo ya entregado (seguro de leer desde otro hilo).</summary>
    public TimeSpan Posicion => TimeSpan.FromSeconds((double)Interlocked.Read(ref _cuadrosEntregados) / Config.FsHz);

    public void Posicionar(TimeSpan tiempo)
    {
        _dec.Posicionar(tiempo);
        _rem.Reiniciar();
        _salida.Clear();
        _consumidas = 0;
        _finEntrada = false;
        _terminado = false;
        Interlocked.Exchange(ref _cuadrosEntregados, (long)(tiempo.TotalSeconds * Config.FsHz));
    }

    public bool Siguiente(int[] destino)
    {
        if (_terminado)
        {
            return false;
        }
        while (_salida.Count - _consumidas < Config.MuestrasAudio && !_finEntrada)
        {
            int n = _dec.Leer(_lectura, CuadrosPorLectura);
            if (n == 0)
            {
                _finEntrada = true;
                _rem.Vaciar(_salida);
                break;
            }
            MezclarAEstereo(_lectura, n, _dec.Canales, _estereo);
            _rem.Procesar(_estereo.AsSpan(0, 2 * n), _salida);
        }
        int disponibles = _salida.Count - _consumidas;
        if (disponibles <= 0)
        {
            _terminado = true;
            return false;
        }
        int copiar = Math.Min(disponibles, Config.MuestrasAudio);
        for (int i = 0; i < copiar; i++)
        {
            // Un valor de dither por cuadro (los dos canales): un archivo mono sigue
            // saliendo idéntico en izquierda y derecha.
            if ((i & 1) == 0)
            {
                _ditherCuadro = Dither();
            }
            destino[i] = A24Bits(LimitarSuave(_salida[_consumidas + i]) + _ditherCuadro);
        }
        Array.Clear(destino, copiar, Config.MuestrasAudio - copiar);
        _consumidas += copiar;
        if (_consumidas > 1 << 16)
        {
            _salida.RemoveRange(0, _consumidas);
            _consumidas = 0;
        }
        Interlocked.Add(ref _cuadrosEntregados, copiar / 2);
        return true;
    }

    /// <summary>Umbral del limitador suave: −1 dBFS.</summary>
    public const float UmbralLimitador = 0.891251f;

    /// <summary>
    /// Limitador suave para los picos por encima de 0 dBFS que dejan los decodificadores
    /// (MP3 y AAC devuelven float que pasa de ±1) y el remuestreo (sobrepaso del sinc).
    /// Hasta −1 dBFS no toca nada; por encima comprime con tanh y nunca pasa de ±1, en vez
    /// del recorte duro que sonaba a saturación con grabaciones fuertes.
    /// </summary>
    public static float LimitarSuave(float x)
    {
        float a = Math.Abs(x);
        if (a <= UmbralLimitador)
        {
            return x;
        }
        const float resto = 1f - UmbralLimitador;
        float y = UmbralLimitador + resto * MathF.Tanh((a - UmbralLimitador) / resto);
        return x < 0 ? -y : y;
    }

    // Dither TPDF de ±1 LSB de 24 bits (suma de dos uniformes): el error de cuantización
    // deja de depender de la señal (−144 dBFS, muy por debajo del ruido del DAC). Generador
    // xorshift con semilla fija, para que la conversión sea reproducible en las pruebas.
    private uint _azar = 0x9E3779B9u;
    private float _ditherCuadro;

    private float Dither()
    {
        float u1 = Siguiente24() - Siguiente24();
        return u1 / Config.EscalaMuestra; // ±1 LSB de 24 bits, densidad triangular
    }

    private float Siguiente24()
    {
        _azar ^= _azar << 13;
        _azar ^= _azar >> 17;
        _azar ^= _azar << 5;
        return (_azar >> 8) / 16777216f;
    }

    /// <summary>Redondeo a 24 bits con saturación; ±1,0 equivale a ±2^23.</summary>
    public static int A24Bits(float x) =>
        (int)Math.Clamp(Math.Round((double)x * Config.EscalaMuestra), MensajeAudio.Minimo, MensajeAudio.Maximo);

    /// <summary>Redondeo a 16 bits con saturación; ±1,0 equivale a ±32768.</summary>
    public static short A16Bits(float x) => (short)Math.Clamp(Math.Round(x * 32768.0), short.MinValue, short.MaxValue);

    /// <summary>
    /// Mono: se duplica. Estéreo: igual. Más canales (orden WAVE: FL, FR, FC, LFE, ...):
    /// el centro va a los dos lados a −3 dB, el LFE se descarta y el resto alterna
    /// izquierda/derecha a −3 dB; cada lado se normaliza por la suma de sus pesos para no saturar.
    /// </summary>
    public static void MezclarAEstereo(float[] entrada, int cuadros, int canales, float[] salida)
    {
        if (canales == 1)
        {
            for (int i = 0; i < cuadros; i++)
            {
                salida[2 * i] = salida[2 * i + 1] = entrada[i];
            }
            return;
        }
        if (canales == 2)
        {
            Array.Copy(entrada, salida, 2 * cuadros);
            return;
        }
        Span<float> pesoI = stackalloc float[canales];
        Span<float> pesoD = stackalloc float[canales];
        for (int c = 0; c < canales; c++)
        {
            (pesoI[c], pesoD[c]) = c switch
            {
                0 => (1f, 0f),
                1 => (0f, 1f),
                2 => (MenosTresDb, MenosTresDb),
                3 when canales >= 6 => (0f, 0f),
                _ => c % 2 == 0 ? (MenosTresDb, 0f) : (0f, MenosTresDb),
            };
        }
        float sumaI = 0, sumaD = 0;
        for (int c = 0; c < canales; c++)
        {
            sumaI += pesoI[c];
            sumaD += pesoD[c];
        }
        for (int i = 0; i < cuadros; i++)
        {
            float l = 0, r = 0;
            for (int c = 0; c < canales; c++)
            {
                float v = entrada[i * canales + c];
                l += pesoI[c] * v;
                r += pesoD[c] * v;
            }
            salida[2 * i] = l / sumaI;
            salida[2 * i + 1] = r / sumaD;
        }
    }

    public void Dispose() => _dec.Dispose();
}
