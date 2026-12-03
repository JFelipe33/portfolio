// Conversión de audio con los WAV de tools/tonos.py (1 kHz, −6 dBFS, 2 s): cada uno debe
// salir como 96 kHz estéreo de 24 bits, en bloques de 960, con el tono en 1 kHz, la
// amplitud de origen y poco residuo (remuestreo limpio). El MP3 queda para Media
// Foundation en Windows.
using ConsolaDsp.Core;
using ConsolaDsp.Core.Audio;
using Xunit;
using Xunit.Abstractions;

namespace ConsolaDsp.Tests;

public class AudioTests(ITestOutputHelper salida)
{
    private const double FTono = 1000.0;
    private const double AmplitudTono = 0.5011872336; // −6 dBFS

    [Theory]
    [InlineData("tono_1k_44k1_estereo_16.wav", 44100, 2, 16)]
    [InlineData("tono_1k_44k1_mono_16.wav", 44100, 1, 16)]
    [InlineData("tono_1k_48k_estereo_16.wav", 48000, 2, 16)]
    [InlineData("tono_1k_96k_estereo_16.wav", 96000, 2, 16)]
    [InlineData("tono_1k_44k1_estereo_24.wav", 44100, 2, 24)]
    public void Tono_SaleA44k1EstereoEn1kHz(string archivo, int fs, int canales, int bits)
    {
        string ruta = Datos.Tono(archivo);
        Assert.True(File.Exists(ruta), $"falta {ruta}: ejecutar python tools/tonos.py");
        using var wav = new LectorWav(ruta);
        Assert.Equal(fs, wav.FrecuenciaHz);
        Assert.Equal(canales, wav.Canales);
        Assert.Equal(bits, wav.Bits);

        using var conv = new ConversorConsola(wav);
        var izq = new List<double>();
        var der = new List<double>();
        var bloque = new int[Config.MuestrasAudio];
        int bloques = 0;
        while (conv.Siguiente(bloque))
        {
            for (int i = 0; i < Config.MuestrasPorBloque; i++)
            {
                izq.Add(bloque[2 * i] / (double)Config.EscalaMuestra);
                der.Add(bloque[2 * i + 1] / (double)Config.EscalaMuestra);
            }
            bloques++;
        }
        // 2 s: 200 bloques de 10 ms (el remuestreo puede sumar uno de cola).
        Assert.InRange(bloques, 200, 201);

        // Se mide lejos de los bordes (transitorios del archivo y del filtro).
        var tramo = izq.Skip(Config.FsHz / 10).Take(Config.FsHz).ToArray();
        double f = FrecuenciaPorCruces(tramo, Config.FsHz);
        var (amp, snrDb) = Ajuste(tramo, f, Config.FsHz);
        salida.WriteLine($"{archivo}: f = {f:F4} Hz (error {f - FTono:E1} Hz), "
            + $"amplitud {20 * Math.Log10(amp / AmplitudTono):E1} dB, SNR {snrDb:F1} dB");
        Assert.InRange(f, FTono - 0.05, FTono + 0.05);
        Assert.InRange(20 * Math.Log10(amp / AmplitudTono), -0.1, 0.1);
        Assert.True(snrDb > 70, $"SNR {snrDb:F1} dB");
        if (canales == 1) // mono se duplica
        {
            Assert.Equal(izq, der);
        }
    }

    [Fact]
    public void Mezcla_51_NoSatura_YUsaCentro()
    {
        // FL, FR, FC, LFE, SL, SR a fondo de escala: cada lado queda en 1,0 exacto.
        var e = new float[] { 1, 1, 1, 1, 1, 1 };
        var s = new float[2];
        ConversorConsola.MezclarAEstereo(e, 1, 6, s);
        Assert.Equal(1f, s[0], 5);
        Assert.Equal(1f, s[1], 5);
        // solo el centro: igual en los dos lados
        ConversorConsola.MezclarAEstereo(new float[] { 0, 0, 1, 0, 0, 0 }, 1, 6, s);
        Assert.Equal(s[0], s[1]);
        Assert.True(s[0] > 0);
    }

    /// <summary>Frecuencia por cruces ascendentes por cero, interpolados linealmente.</summary>
    private static double FrecuenciaPorCruces(double[] x, double fs)
    {
        double primero = -1, ultimo = -1;
        int n = 0;
        for (int i = 1; i < x.Length; i++)
        {
            if (x[i - 1] < 0 && x[i] >= 0)
            {
                double t = i - 1 + x[i - 1] / (x[i - 1] - x[i]);
                if (primero < 0)
                {
                    primero = t;
                }
                ultimo = t;
                n++;
            }
        }
        return (n - 1) * fs / (ultimo - primero);
    }

    /// <summary>Mínimos cuadrados con seno, coseno y continua: amplitud y SNR del residuo.</summary>
    private static (double Amplitud, double SnrDb) Ajuste(double[] y, double f, double fs)
    {
        double w = 2 * Math.PI * f / fs;
        var m = new double[3, 3];
        var b = new double[3];
        for (int n = 0; n < y.Length; n++)
        {
            double[] fila = { Math.Sin(w * n), Math.Cos(w * n), 1 };
            for (int i = 0; i < 3; i++)
            {
                b[i] += fila[i] * y[n];
                for (int j = 0; j < 3; j++)
                {
                    m[i, j] += fila[i] * fila[j];
                }
            }
        }
        var c = Resolver3(m, b);
        double senal = 0, ruido = 0;
        for (int n = 0; n < y.Length; n++)
        {
            double modelo = c[0] * Math.Sin(w * n) + c[1] * Math.Cos(w * n) + c[2];
            senal += modelo * modelo;
            ruido += (y[n] - modelo) * (y[n] - modelo);
        }
        return (Math.Sqrt(c[0] * c[0] + c[1] * c[1]), 10 * Math.Log10(senal / Math.Max(ruido, 1e-300)));
    }

    private static double[] Resolver3(double[,] a, double[] b)
    {
        // Gauss con pivoteo parcial
        var m = (double[,])a.Clone();
        var v = (double[])b.Clone();
        for (int k = 0; k < 3; k++)
        {
            int p = k;
            for (int i = k + 1; i < 3; i++)
            {
                if (Math.Abs(m[i, k]) > Math.Abs(m[p, k]))
                {
                    p = i;
                }
            }
            for (int j = 0; j < 3; j++)
            {
                (m[k, j], m[p, j]) = (m[p, j], m[k, j]);
            }
            (v[k], v[p]) = (v[p], v[k]);
            for (int i = k + 1; i < 3; i++)
            {
                double f = m[i, k] / m[k, k];
                for (int j = k; j < 3; j++)
                {
                    m[i, j] -= f * m[k, j];
                }
                v[i] -= f * v[k];
            }
        }
        var x = new double[3];
        for (int i = 2; i >= 0; i--)
        {
            double s = v[i];
            for (int j = i + 1; j < 3; j++)
            {
                s -= m[i, j] * x[j];
            }
            x[i] = s / m[i, i];
        }
        return x;
    }
}
