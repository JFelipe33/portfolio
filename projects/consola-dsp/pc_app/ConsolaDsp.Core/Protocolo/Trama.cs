// Trama (protocolo.md §3): tipo u8 | seq u16 | longitud u16 | carga | crc u16, little
// endian; en el enlace viaja COBS(trama) 00.
namespace ConsolaDsp.Core.Protocolo;

/// <summary>Trama ya validada por el decodificador de flujo (cabecera, carga y CRC correctos).</summary>
public readonly record struct TramaRecibida(byte Tipo, ushort Seq, byte[] Carga);

public static class Trama
{
    public const int Cabecera = 5;
    public const int Sobrecarga = Cabecera + 2;                    // 7
    public const int Maxima = Sobrecarga + Config.BytesAudio;       // 1771

    /// <summary>Tamaño máximo en el enlace: COBS más el 0x00 (1779 con AUDIO).</summary>
    public static readonly int MaximaEnlace = Cobs.TamanoMaximo(Maxima) + 1;

    /// <summary>Cabecera + carga + CRC, antes de COBS.</summary>
    public static byte[] Cruda(byte tipo, ushort seq, ReadOnlySpan<byte> carga)
    {
        var t = new byte[Sobrecarga + carga.Length];
        t[0] = tipo;
        Mensaje.U16(t, 1, seq);
        Mensaje.U16(t, 3, (ushort)carga.Length);
        carga.CopyTo(t.AsSpan(Cabecera));
        Mensaje.U16(t, Cabecera + carga.Length, Crc16.Calcular(t.AsSpan(0, Cabecera + carga.Length)));
        return t;
    }

    /// <summary>Bytes que viajan por el enlace: COBS(trama) y 0x00.</summary>
    public static byte[] Enlace(byte tipo, ushort seq, ReadOnlySpan<byte> carga)
    {
        var cruda = Cruda(tipo, seq, carga);
        var salida = new byte[Cobs.TamanoMaximo(cruda.Length) + 1];
        int n = Cobs.Codificar(cruda, salida);
        salida[n] = 0;
        return salida.AsSpan(0, n + 1).ToArray();
    }

    public static byte[] Enlace(Mensaje m, ushort seq) => Enlace((byte)m.Tipo, seq, m.Carga());

    /// <summary>Separa una trama cruda ya validada.</summary>
    public static TramaRecibida Partir(ReadOnlySpan<byte> cruda) =>
        new(cruda[0], Mensaje.U16(cruda, 1), cruda[Cabecera..^2].ToArray());
}
