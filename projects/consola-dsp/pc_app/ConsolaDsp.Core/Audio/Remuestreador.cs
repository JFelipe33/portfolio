// Remuestreador administrado de cualquier frecuencia a 44,1 kHz, estéreo y por flujo.
// Interpolación con sinc de ventana de Kaiser (β = 8): el núcleo se tabula una vez con
// 512 fases por muestra y se interpola linealmente entre fases. Al bajar de frecuencia el
// corte baja a fs_salida/2 y el núcleo se ensancha en proporción, para no plegar
// (aliasing). Con fs igual a la entrada no toca las muestras.
namespace ConsolaDsp.Core.Audio;

public sealed class Remuestreador
{
    private const int Canales = 2;
    private const int MediaVentana = 16;       // muestras a cada lado, con corte 1
    private const int Fases = 512;             // resolución de la tabla por muestra
    private const double Beta = 8.0;           // Kaiser: lóbulos laterales ~ −80 dB
    private const double FraccionCorte = 0.95; // corte respecto al Nyquist más bajo

    private readonly bool _directo;
    private readonly double _paso;     // muestras de entrada por muestra de salida
    private readonly int _ancho;       // media ventana en muestras de entrada
    private readonly float[] _tabla;   // núcleo en d = k / Fases, k = 0 … _ancho·Fases
    private float[] _entrada = new float[4096 * Canales];
    private int _cuadros;              // cuadros válidos en _entrada
    private double _t;                 // posición de la próxima salida, en cuadros de _entrada

    public Remuestreador(int fsEntrada, int fsSalida)
    {
        FsEntrada = fsEntrada;
        FsSalida = fsSalida;
        _directo = fsEntrada == fsSalida;
        _paso = (double)fsEntrada / fsSalida;
        double corte = Math.Min(1.0, (double)fsSalida / fsEntrada) * FraccionCorte;
        _ancho = (int)Math.Ceiling(MediaVentana / corte);
        _tabla = new float[_ancho * Fases + 2];
        double i0Beta = BesselI0(Beta);
        for (int k = 0; k < _tabla.Length; k++)
        {
            double d = (double)k / Fases;
            double x = d / _ancho;
            double ventana = x >= 1 ? 0 : BesselI0(Beta * Math.Sqrt(1 - x * x)) / i0Beta;
            _tabla[k] = (float)(corte * Sinc(corte * d) * ventana);
        }
        Reiniciar();
    }

    public int FsEntrada { get; }
    public int FsSalida { get; }

    /// <summary>Olvida la historia (al buscar en el archivo o al empezar).</summary>
    public void Reiniciar()
    {
        // _ancho cuadros de silencio delante: la primera salida cae en la primera entrada.
        _cuadros = _directo ? 0 : _ancho;
        Array.Clear(_entrada);
        _t = _directo ? 0 : _ancho;
    }

    /// <summary>Procesa cuadros estéreo intercalados y agrega la salida a <paramref name="salida"/>.</summary>
    public void Procesar(ReadOnlySpan<float> estereo, List<float> salida)
    {
        if (_directo)
        {
            foreach (float v in estereo)
            {
                salida.Add(v);
            }
            return;
        }
        int nuevos = estereo.Length / Canales;
        Asegurar(_cuadros + nuevos);
        estereo.CopyTo(_entrada.AsSpan(_cuadros * Canales));
        _cuadros += nuevos;
        Generar(salida);
    }

    /// <summary>Al final del archivo: completa con silencio para sacar la cola.</summary>
    public void Vaciar(List<float> salida)
    {
        if (_directo)
        {
            return;
        }
        Asegurar(_cuadros + _ancho + 1);
        Array.Clear(_entrada, _cuadros * Canales, (_ancho + 1) * Canales);
        _cuadros += _ancho + 1;
        Generar(salida);
    }

    private void Generar(List<float> salida)
    {
        while ((int)_t + _ancho < _cuadros)
        {
            int centro = (int)_t;
            double l = 0, r = 0;
            for (int i = centro - _ancho + 1; i <= centro + _ancho; i++)
            {
                double w = Nucleo(Math.Abs(_t - i));
                l += w * _entrada[2 * i];
                r += w * _entrada[2 * i + 1];
            }
            salida.Add((float)l);
            salida.Add((float)r);
            _t += _paso;
        }
        // descarta lo que ya no hace falta, conservando la historia de la ventana
        int descartar = (int)_t - _ancho + 1;
        if (descartar > 0)
        {
            Array.Copy(_entrada, descartar * Canales, _entrada, 0, (_cuadros - descartar) * Canales);
            _cuadros -= descartar;
            _t -= descartar;
        }
    }

    private double Nucleo(double d)
    {
        double pos = d * Fases;
        int k = (int)pos;
        if (k >= _ancho * Fases)
        {
            return 0;
        }
        double a = pos - k;
        return _tabla[k] + a * (_tabla[k + 1] - _tabla[k]);
    }

    private void Asegurar(int cuadros)
    {
        if (cuadros * Canales > _entrada.Length)
        {
            Array.Resize(ref _entrada, Math.Max(cuadros * Canales, _entrada.Length * 2));
        }
    }

    private static double Sinc(double x) => Math.Abs(x) < 1e-12 ? 1.0 : Math.Sin(Math.PI * x) / (Math.PI * x);

    private static double BesselI0(double x)
    {
        double suma = 1, termino = 1, y = x * x / 4;
        for (int k = 1; k < 50 && termino > 1e-12 * suma; k++)
        {
            termino *= y / (k * k);
            suma += termino;
        }
        return suma;
    }
}
