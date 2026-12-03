// Constantes del diseño en un solo lugar del lado del PC: espejo de
// firmware/lib/config/consola_config.h y de protocolo.md. Si cambian allá, cambian aquí;
// los vectores dorados lo detectan.
namespace ConsolaDsp.Core;

public enum TipoBanda : byte
{
    ShelfBajo = 0,
    Pico = 1,
    ShelfAlto = 2,
}

/// <summary>Límites de una banda (diseno.md §6, protocolo.md §4.2).</summary>
public sealed record DefinicionBanda(
    string Nombre, TipoBanda Tipo, int F0DefHz, int F0MinHz, int F0MaxHz,
    int QDefMil, int QMinMil, int QMaxMil);

public static class Config
{
    public const int FsHz = 44100;
    public const int MuestrasPorBloque = 441;
    public const int Canales = 2;
    public const int BytesPorMuestra = 3;   // PCM de 24 bits (protocolo v2)
    public const int BytesAudio = MuestrasPorBloque * Canales * BytesPorMuestra; // 2646
    public const int MuestrasAudio = MuestrasPorBloque * Canales;                // 882
    public const int Baudios = 4_000_000;
    /// <summary>Escala completa de una muestra de 24 bits: ±1,0 equivale a ±2^23.</summary>
    public const int EscalaMuestra = 1 << 23;

    public const int NumBandas = 5;
    public const int GananciaMaxCdb = 1200;
    public const int GananciaPasoCdb = 50;
    public const int QShelfMil = 707;
    public const int QPicoDefMil = 1000;

    public const int VolumenMinCdb = -6000;
    public const int VolumenDefPct = 50;

    public const int PresetsFabrica = 4;
    public const int PresetsUsuario = 4;
    public const int PresetsTotal = PresetsFabrica + PresetsUsuario;
    public const byte PresetNinguno = 0xFF;

    public const int CurvaFMinHz = 20;
    public const int CurvaFMaxHz = 20000;

    public static readonly IReadOnlyList<DefinicionBanda> Bandas = new[]
    {
        new DefinicionBanda("Graves", TipoBanda.ShelfBajo, 80, 20, 500, QShelfMil, QShelfMil, QShelfMil),
        new DefinicionBanda("Medios-graves", TipoBanda.Pico, 250, 50, 2000, QPicoDefMil, 500, 4000),
        new DefinicionBanda("Medios", TipoBanda.Pico, 1000, 200, 8000, QPicoDefMil, 500, 4000),
        new DefinicionBanda("Medios-agudos", TipoBanda.Pico, 4000, 1000, 16000, QPicoDefMil, 500, 4000),
        new DefinicionBanda("Agudos", TipoBanda.ShelfAlto, 10000, 2000, 20000, QShelfMil, QShelfMil, QShelfMil),
    };

    /// <summary>Nombres de los presets de fábrica (firmware/lib/eq_coef/presets.c).</summary>
    public static readonly IReadOnlyList<string> PresetsDeFabrica = new[] { "Plano", "Voz", "Graves+", "Brillante" };
}
