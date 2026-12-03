// Lo que la aplicación recuerda entre sesiones (diseno.md §8): puerto, preset,
// volumen, carpeta de música y canciones agregadas, en %APPDATA%\ConsolaDsp\ajustes.json. Si el archivo falta o está dañado se
// usan los valores por omisión, sin molestar al usuario.
using System.IO;
using System.Text.Json;
using ConsolaDsp.Core;

namespace ConsolaDsp.App.Servicios;

public sealed class AjustesApp
{
    public string? Puerto { get; set; }
    public int Preset { get; set; } = 0;
    public int VolumenPct { get; set; } = Config.VolumenDefPct;
    public string? CarpetaAudio { get; set; }
    /// <summary>Carpeta de música: todas sus canciones (y las de sus subcarpetas) salen en la lista.</summary>
    public string? CarpetaMusica { get; set; }
    /// <summary>Canciones agregadas a mano (fuera de la carpeta de música).</summary>
    public List<string> Canciones { get; set; } = new();

    private static string Ruta => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "ConsolaDsp", "ajustes.json");

    public static AjustesApp Cargar()
    {
        try
        {
            if (File.Exists(Ruta))
            {
                var a = JsonSerializer.Deserialize<AjustesApp>(File.ReadAllText(Ruta)) ?? new AjustesApp();
                a.Preset = Math.Clamp(a.Preset, 0, Config.PresetsTotal - 1);
                a.VolumenPct = Math.Clamp(a.VolumenPct, 0, 100);
                a.Canciones ??= new();
                return a;
            }
        }
        catch (Exception e) when (e is IOException or JsonException or UnauthorizedAccessException)
        {
            // ajustes dañados: se empieza de cero
        }
        return new AjustesApp();
    }

    public void Guardar()
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Ruta)!);
            File.WriteAllText(Ruta, JsonSerializer.Serialize(this, new JsonSerializerOptions { WriteIndented = true }));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            // no poder recordar no impide usar la consola
        }
    }
}
