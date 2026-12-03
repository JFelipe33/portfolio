// CRC-16/CCITT-FALSE (protocolo.md §3). Con tabla de 256 entradas: el PC calcula unas
// 100 tramas de audio por segundo y la tabla sale de la misma regla bit a bit.
namespace ConsolaDsp.Core.Protocolo;

public static class Crc16
{
    public const ushort Inicial = 0xFFFF;
    private const ushort Polinomio = 0x1021;
    private static readonly ushort[] Tabla = CrearTabla();

    private static ushort[] CrearTabla()
    {
        var t = new ushort[256];
        for (int b = 0; b < 256; b++)
        {
            ushort crc = (ushort)(b << 8);
            for (int i = 0; i < 8; i++)
            {
                crc = (crc & 0x8000) != 0 ? (ushort)((crc << 1) ^ Polinomio) : (ushort)(crc << 1);
            }
            t[b] = crc;
        }
        return t;
    }

    public static ushort Calcular(ReadOnlySpan<byte> datos, ushort crc = Inicial)
    {
        foreach (byte b in datos)
        {
            crc = (ushort)((crc << 8) ^ Tabla[((crc >> 8) ^ b) & 0xFF]);
        }
        return crc;
    }
}
