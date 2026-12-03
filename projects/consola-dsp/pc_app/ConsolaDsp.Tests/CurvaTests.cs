// Curva de dibujo contra la referencia scipy (tests/ref/generar_curva.py → curva.json):
// presets de fábrica y ajustes al azar, en ±0,1 dB. También límites y volumen.
using ConsolaDsp.Core;
using ConsolaDsp.Core.Ecualizador;
using ConsolaDsp.Core.Protocolo;
using Xunit;
using Xunit.Abstractions;

namespace ConsolaDsp.Tests;

public class CurvaTests(ITestOutputHelper salida)
{
    [Fact]
    public void Curva_CoincideConScipy()
    {
        var v = Datos.Vector("curva.json");
        Assert.Equal(Config.FsHz, v.GetProperty("fs_hz").GetDouble());
        var f = v.GetProperty("frecuencias_hz").EnumerateArray().Select(x => x.GetDouble()).ToArray();
        double peor = 0;
        int puntos = 0;
        foreach (var caso in v.GetProperty("casos").EnumerateArray())
        {
            var bandas = caso.GetProperty("bandas").EnumerateArray().Select((b, i) =>
            {
                var a = b.EnumerateArray().Select(x => x.GetInt32()).ToArray();
                return new AjusteBanda(Config.Bandas[i].Tipo, (ushort)a[0], (short)a[1], (ushort)a[2]);
            }).ToArray();
            var esperado = caso.GetProperty("db").EnumerateArray().Select(x => x.GetDouble()).ToArray();
            var obtenido = Curva.Calcular(bandas, f);
            for (int i = 0; i < f.Length; i++)
            {
                peor = Math.Max(peor, Math.Abs(obtenido[i] - esperado[i]));
                puntos++;
            }
        }
        salida.WriteLine($"curva: {puntos} puntos, error máximo {peor:E2} dB");
        Assert.True(peor <= 0.1, $"error {peor} dB");
    }

    [Fact]
    public void Limites_RedondeanYRecortan()
    {
        var a = Limites.Limitar(1, 10, 3.26, 9);
        Assert.Equal(new AjusteBanda(TipoBanda.Pico, 50, 350, 4000), a);
        Assert.True(a.EsValido(1));
        var g = Limites.Limitar(0, 80, -20, 3);
        Assert.Equal(new AjusteBanda(TipoBanda.ShelfBajo, 80, -1200, 707), g); // Q del shelf fija
    }

    [Theory]
    [InlineData(100, 0.0)]
    [InlineData(1, -60.0)]
    [InlineData(50, -30.303030)]
    public void Volumen_LinealEnDb(int pct, double db) => Assert.Equal(db, Limites.VolumenDb(pct), 4);

    [Fact]
    public void Volumen_CeroEsSilencio() => Assert.True(double.IsNegativeInfinity(Limites.VolumenDb(0)));
}
