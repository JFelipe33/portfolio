// Ubicación de los datos compartidos con el C y Python (tests/vectores, tests/salidas):
// se busca subiendo desde la carpeta de la prueba hasta la raíz de consola-dsp.
using System.Text.Json;

namespace ConsolaDsp.Tests;

internal static class Datos
{
    public static readonly string Raiz = BuscarRaiz();

    private static string BuscarRaiz()
    {
        var d = new DirectoryInfo(AppContext.BaseDirectory);
        while (d != null && !Directory.Exists(Path.Combine(d.FullName, "tests", "vectores")))
        {
            d = d.Parent;
        }
        return d?.FullName ?? throw new DirectoryNotFoundException("no se encontró tests/vectores");
    }

    public static JsonElement Vector(string archivo) =>
        JsonDocument.Parse(File.ReadAllText(Path.Combine(Raiz, "tests", "vectores", archivo))).RootElement;

    public static string Tono(string archivo) => Path.Combine(Raiz, "tests", "salidas", "tonos", archivo);

    public static byte[] Hex(string s) => Convert.FromHexString(s);
}
