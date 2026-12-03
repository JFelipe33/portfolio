// Curva del ecualizador para dibujar (diseno.md §8): las mismas fórmulas RBJ que el
// firmware, en doble precisión, sin preamplificación ni volumen. Una banda a 0 dB es la
// identidad exacta, como en la placa. Se compara con la referencia scipy en ±0,1 dB.
using ConsolaDsp.Core.Protocolo;

namespace ConsolaDsp.Core.Ecualizador;

/// <summary>Biquad normalizado (a0 = 1).</summary>
public readonly record struct Biquad(double B0, double B1, double B2, double A1, double A2)
{
    public static readonly Biquad Identidad = new(1, 0, 0, 0, 0);

    /// <summary>Audio EQ Cookbook (R. Bristow-Johnson): shelf bajo, pico y shelf alto.</summary>
    public static Biquad Rbj(TipoBanda tipo, double f0, double gananciaDb, double q, double fs)
    {
        double a = Math.Pow(10, gananciaDb / 40);
        double w0 = 2 * Math.PI * f0 / fs;
        double cw = Math.Cos(w0), sw = Math.Sin(w0);
        double alfa = sw / (2 * q);
        double b0, b1, b2, a0, a1, a2;
        if (tipo == TipoBanda.Pico)
        {
            (b0, b1, b2) = (1 + alfa * a, -2 * cw, 1 - alfa * a);
            (a0, a1, a2) = (1 + alfa / a, -2 * cw, 1 - alfa / a);
        }
        else
        {
            double k = 2 * Math.Sqrt(a) * alfa;
            double s = tipo == TipoBanda.ShelfBajo ? 1 : -1; // el shelf alto cambia el signo de cw
            b0 = a * ((a + 1) - s * (a - 1) * cw + k);
            b1 = s * 2 * a * ((a - 1) - s * (a + 1) * cw);
            b2 = a * ((a + 1) - s * (a - 1) * cw - k);
            a0 = (a + 1) + s * (a - 1) * cw + k;
            a1 = -s * 2 * ((a - 1) + s * (a + 1) * cw);
            a2 = (a + 1) + s * (a - 1) * cw - k;
        }
        return new Biquad(b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0);
    }

    public static Biquad DeBanda(AjusteBanda b, double fs = Config.FsHz) =>
        b.GananciaCdb == 0 ? Identidad : Rbj(b.Tipo, b.F0Hz, b.GananciaCdb / 100.0, b.QMil / 1000.0, fs);

    /// <summary>|H(e^{jω})| en dB a la frecuencia f.</summary>
    public double MagnitudDb(double f, double fs = Config.FsHz)
    {
        double w = 2 * Math.PI * f / fs;
        double c1 = Math.Cos(w), s1 = Math.Sin(w), c2 = Math.Cos(2 * w), s2 = Math.Sin(2 * w);
        double nr = B0 + B1 * c1 + B2 * c2, ni = -(B1 * s1 + B2 * s2);
        double dr = 1 + A1 * c1 + A2 * c2, di = -(A1 * s1 + A2 * s2);
        return 10 * Math.Log10((nr * nr + ni * ni) / (dr * dr + di * di));
    }
}

public static class Curva
{
    /// <summary>Respuesta total en dB (suma de las bandas) a la frecuencia f.</summary>
    public static double RespuestaDb(IReadOnlyList<AjusteBanda> bandas, double f, double fs = Config.FsHz)
    {
        double total = 0;
        foreach (var b in bandas)
        {
            total += Biquad.DeBanda(b, fs).MagnitudDb(f, fs);
        }
        return total;
    }

    /// <summary>n frecuencias en escala logarítmica de 20 Hz a 20 kHz.</summary>
    public static double[] Frecuencias(int n)
    {
        var f = new double[n];
        double l0 = Math.Log(Config.CurvaFMinHz), l1 = Math.Log(Config.CurvaFMaxHz);
        for (int i = 0; i < n; i++)
        {
            f[i] = Math.Exp(l0 + (l1 - l0) * i / (n - 1));
        }
        return f;
    }

    public static double[] Calcular(IReadOnlyList<AjusteBanda> bandas, IReadOnlyList<double> frecuencias)
    {
        var biquads = bandas.Select(b => Biquad.DeBanda(b)).ToArray();
        var db = new double[frecuencias.Count];
        for (int i = 0; i < db.Length; i++)
        {
            foreach (var bq in biquads)
            {
                db[i] += bq.MagnitudDb(frecuencias[i]);
            }
        }
        return db;
    }
}

/// <summary>Límites de cada banda y conversiones de la interfaz.</summary>
public static class Limites
{
    /// <summary>Lleva un ajuste a lo que la placa acepta: f0 y Q en su rango, ganancia en pasos de 0,5 dB.</summary>
    public static AjusteBanda Limitar(int banda, double f0Hz, double gananciaDb, double q)
    {
        var d = Config.Bandas[banda];
        int cdb = (int)Math.Round(gananciaDb * 100 / Config.GananciaPasoCdb) * Config.GananciaPasoCdb;
        cdb = Math.Clamp(cdb, -Config.GananciaMaxCdb, Config.GananciaMaxCdb);
        int f0 = Math.Clamp((int)Math.Round(f0Hz), d.F0MinHz, d.F0MaxHz);
        int qMil = Math.Clamp((int)Math.Round(q * 1000), d.QMinMil, d.QMaxMil);
        return new AjusteBanda(d.Tipo, (ushort)f0, (short)cdb, (ushort)qMil);
    }

    /// <summary>Volumen de la placa: 0 % silencio; 1…100 % es −60…0 dB en línea recta en dB.</summary>
    public static double VolumenDb(int pct) =>
        pct <= 0 ? double.NegativeInfinity : Config.VolumenMinCdb / 100.0 * (100 - pct) / 99.0;
}
