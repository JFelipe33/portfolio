// COBS canónico (protocolo.md §2): sin 0x01 final tras un grupo de 254 bytes.
namespace ConsolaDsp.Core.Protocolo;

public static class Cobs
{
    /// <summary>Tamaño máximo codificado de n bytes, sin el 0x00 delimitador.</summary>
    public static int TamanoMaximo(int n) => n + n / 254 + 1;

    /// <summary>Codifica sin el 0x00 final.</summary>
    public static byte[] Codificar(ReadOnlySpan<byte> datos)
    {
        var salida = new byte[TamanoMaximo(datos.Length)];
        int n = Codificar(datos, salida);
        return salida.AsSpan(0, n).ToArray();
    }

    /// <summary>Codifica en <paramref name="destino"/> (sin 0x00 final); devuelve los bytes escritos.</summary>
    public static int Codificar(ReadOnlySpan<byte> datos, Span<byte> destino)
    {
        int codigoPos = 0; // posición del byte de código del grupo abierto
        int escritos = 1;
        byte codigo = 1;
        bool abierto = true; // tras 254 bytes el grupo siguiente se abre solo si llega otro
        foreach (byte b in datos)
        {
            if (!abierto)
            {
                codigoPos = escritos++;
                codigo = 1;
                abierto = true;
            }
            if (b == 0)
            {
                destino[codigoPos] = codigo;
                codigoPos = escritos++;
                codigo = 1;
                continue;
            }
            destino[escritos++] = b;
            codigo++;
            if (codigo == 0xFF)
            {
                destino[codigoPos] = codigo;
                abierto = false;
            }
        }
        if (abierto) // si el último grupo de 254 cerró justo al final, no hay 0x01 extra
        {
            destino[codigoPos] = codigo;
        }
        return escritos;
    }

    /// <summary>Decodifica un bloque sin 0x00 final; null si es inválido.</summary>
    public static byte[]? Decodificar(ReadOnlySpan<byte> datos)
    {
        if (datos.IsEmpty)
        {
            return null;
        }
        var salida = new List<byte>(datos.Length);
        int i = 0;
        while (i < datos.Length)
        {
            byte codigo = datos[i++];
            if (codigo == 0 || i + codigo - 1 > datos.Length)
            {
                return null;
            }
            for (int k = 0; k < codigo - 1; k++)
            {
                byte b = datos[i++];
                if (b == 0)
                {
                    return null;
                }
                salida.Add(b);
            }
            if (codigo < 0xFF && i < datos.Length)
            {
                salida.Add(0);
            }
        }
        return salida.ToArray();
    }
}
