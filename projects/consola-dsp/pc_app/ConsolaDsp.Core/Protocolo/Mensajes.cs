// Los 12 mensajes de protocolo.md §4: cargas de tamaño fijo, little endian, y la
// validación de rangos de §4–§5 (tipo, luego longitud, luego rangos). El PC valida
// también las órdenes que él mismo arma, para no enviar nunca algo que la placa rechace.
using System.Buffers.Binary;

namespace ConsolaDsp.Core.Protocolo;

public enum TipoMensaje : byte
{
    Audio = 0x01,
    SetBanda = 0x02,
    SetVolumen = 0x03,
    Silencio = 0x04,
    Preset = 0x05,
    Ping = 0x06,
    Conectar = 0x07,
    Pong = 0x81,
    Credito = 0x82,
    Estado = 0x83,
    Alarma = 0x84,
    Ack = 0x85,
}

public enum Resultado : byte
{
    Ok = 0,
    Rango = 1,
    Longitud = 2,
    Desconocido = 3,
    Ocupado = 4,
    Falla = 5,
}

public enum OperacionPreset : byte
{
    Cargar = 0,
    Guardar = 1,
}

public enum CodigoAlarma : byte
{
    BuferVacio = 1,
    AudioDetenido = 2,
}

/// <summary>Ajuste de una banda tal como viaja: tipo, f0 en Hz, ganancia en cdB, Q en milésimas.</summary>
public readonly record struct AjusteBanda(TipoBanda Tipo, ushort F0Hz, short GananciaCdb, ushort QMil)
{
    public bool EsValido(int banda)
    {
        if (banda < 0 || banda >= Config.NumBandas)
        {
            return false;
        }
        var d = Config.Bandas[banda];
        return Tipo == d.Tipo && F0Hz >= d.F0MinHz && F0Hz <= d.F0MaxHz
            && GananciaCdb >= -Config.GananciaMaxCdb && GananciaCdb <= Config.GananciaMaxCdb
            && GananciaCdb % Config.GananciaPasoCdb == 0
            && QMil >= d.QMinMil && QMil <= d.QMaxMil;
    }

    public static AjusteBanda PorOmision(int banda)
    {
        var d = Config.Bandas[banda];
        return new AjusteBanda(d.Tipo, (ushort)d.F0DefHz, 0, (ushort)d.QDefMil);
    }
}

public abstract record Mensaje
{
    public abstract TipoMensaje Tipo { get; }
    public abstract int LargoCarga { get; }

    /// <summary>Escribe la carga en <paramref name="destino"/> (exactamente LargoCarga bytes).</summary>
    public abstract void EscribirCarga(Span<byte> destino);

    public byte[] Carga()
    {
        var c = new byte[LargoCarga];
        EscribirCarga(c);
        return c;
    }

    /// <summary>Largo fijo de la carga de cada tipo; -1 si el tipo es desconocido.</summary>
    public static int LargoDe(byte tipo) => (TipoMensaje)tipo switch
    {
        TipoMensaje.Audio => Config.BytesAudio,
        TipoMensaje.SetBanda => 8,
        TipoMensaje.SetVolumen => 2,
        TipoMensaje.Silencio => 1,
        TipoMensaje.Preset => 2,
        TipoMensaje.Ping => 4,
        TipoMensaje.Conectar => 4,
        TipoMensaje.Pong => 8,
        TipoMensaje.Credito => 14,
        TipoMensaje.Estado => MensajeEstado.Largo,
        TipoMensaje.Alarma => 5,
        TipoMensaje.Ack => 4,
        _ => -1,
    };

    /// <summary>Interpreta una carga recibida con las reglas de §4–§5.</summary>
    public static Resultado Interpretar(byte tipo, ReadOnlySpan<byte> c, out Mensaje? mensaje)
    {
        mensaje = null;
        int largo = LargoDe(tipo);
        if (largo < 0)
        {
            return Resultado.Desconocido;
        }
        if (c.Length != largo)
        {
            return Resultado.Longitud;
        }
        mensaje = (TipoMensaje)tipo switch
        {
            TipoMensaje.Audio => MensajeAudio.Leer(c),
            TipoMensaje.SetBanda => new MensajeSetBanda(c[0], new AjusteBanda((TipoBanda)c[1], U16(c, 2), I16(c, 4), U16(c, 6))),
            TipoMensaje.SetVolumen => new MensajeSetVolumen(c[0], c[1]),
            TipoMensaje.Silencio => new MensajeSilencio(c[0]),
            TipoMensaje.Preset => new MensajePreset((OperacionPreset)c[0], c[1]),
            TipoMensaje.Ping => new MensajePing(U32(c, 0)),
            TipoMensaje.Conectar => new MensajeConectar(U32(c, 0)),
            TipoMensaje.Pong => new MensajePong(U32(c, 0), U32(c, 4)),
            TipoMensaje.Credito => new MensajeCredito(U32(c, 0), U32(c, 4), U32(c, 8), U16(c, 12)),
            TipoMensaje.Estado => MensajeEstado.Leer(c),
            TipoMensaje.Alarma => new MensajeAlarma((CodigoAlarma)c[0], U32(c, 1)),
            _ => new MensajeAck(U16(c, 0), c[2], (Resultado)c[3]),
        };
        if (!mensaje.EnRango())
        {
            mensaje = null;
            return Resultado.Rango;
        }
        return Resultado.Ok;
    }

    /// <summary>Todos los campos dentro de su rango (§4).</summary>
    public virtual bool EnRango() => true;

    internal static ushort U16(ReadOnlySpan<byte> c, int o) => BinaryPrimitives.ReadUInt16LittleEndian(c[o..]);
    internal static short I16(ReadOnlySpan<byte> c, int o) => BinaryPrimitives.ReadInt16LittleEndian(c[o..]);
    internal static uint U32(ReadOnlySpan<byte> c, int o) => BinaryPrimitives.ReadUInt32LittleEndian(c[o..]);
    internal static void U16(Span<byte> c, int o, ushort v) => BinaryPrimitives.WriteUInt16LittleEndian(c[o..], v);
    internal static void I16(Span<byte> c, int o, short v) => BinaryPrimitives.WriteInt16LittleEndian(c[o..], v);
    internal static void U32(Span<byte> c, int o, uint v) => BinaryPrimitives.WriteUInt32LittleEndian(c[o..], v);
}

/// <summary>
/// Un bloque de 960 muestras estéreo intercaladas (izquierda, derecha) de 24 bits con
/// signo (−2^23 … 2^23 − 1), 3 bytes little endian cada una (protocolo v2).
/// </summary>
public sealed record MensajeAudio(int[] Muestras) : Mensaje
{
    public const int Minimo = -(1 << 23);
    public const int Maximo = (1 << 23) - 1;

    public override TipoMensaje Tipo => TipoMensaje.Audio;
    public override int LargoCarga => Config.BytesAudio;

    public override void EscribirCarga(Span<byte> d)
    {
        for (int i = 0; i < Config.MuestrasAudio; i++)
        {
            int v = Muestras[i];
            d[3 * i] = (byte)v;
            d[3 * i + 1] = (byte)(v >> 8);
            d[3 * i + 2] = (byte)(v >> 16);
        }
    }

    internal static MensajeAudio Leer(ReadOnlySpan<byte> c)
    {
        var m = new int[Config.MuestrasAudio];
        for (int i = 0; i < m.Length; i++)
        {
            int u = c[3 * i] | (c[3 * i + 1] << 8) | (c[3 * i + 2] << 16);
            m[i] = (u ^ 0x800000) - 0x800000; // extensión de signo desde el bit 23
        }
        return new MensajeAudio(m);
    }

    public override bool EnRango() =>
        Muestras.Length == Config.MuestrasAudio && Muestras.All(v => v >= Minimo && v <= Maximo);
}

public sealed record MensajeSetBanda(byte Banda, AjusteBanda Ajuste) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.SetBanda;
    public override int LargoCarga => 8;

    public override void EscribirCarga(Span<byte> d)
    {
        d[0] = Banda;
        d[1] = (byte)Ajuste.Tipo;
        U16(d, 2, Ajuste.F0Hz);
        I16(d, 4, Ajuste.GananciaCdb);
        U16(d, 6, Ajuste.QMil);
    }

    public override bool EnRango() => Ajuste.EsValido(Banda);
}

/// <summary>Volumen 0…100 % y bypass (0 o 1; se guarda como byte para poder rechazar otro valor).</summary>
public sealed record MensajeSetVolumen(byte VolumenPct, byte Bypass) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.SetVolumen;
    public override int LargoCarga => 2;

    public override void EscribirCarga(Span<byte> d)
    {
        d[0] = VolumenPct;
        d[1] = Bypass;
    }

    public override bool EnRango() => VolumenPct <= 100 && Bypass <= 1;
}

public sealed record MensajeSilencio(byte Activo) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.Silencio;
    public override int LargoCarga => 1;
    public override void EscribirCarga(Span<byte> d) => d[0] = Activo;
    public override bool EnRango() => Activo <= 1;
}

public sealed record MensajePreset(OperacionPreset Operacion, byte Numero) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.Preset;
    public override int LargoCarga => 2;

    public override void EscribirCarga(Span<byte> d)
    {
        d[0] = (byte)Operacion;
        d[1] = Numero;
    }

    public override bool EnRango() => Operacion switch
    {
        OperacionPreset.Cargar => Numero < Config.PresetsTotal,
        OperacionPreset.Guardar => Numero >= Config.PresetsFabrica && Numero < Config.PresetsTotal,
        _ => false,
    };
}

public sealed record MensajePing(uint Marca) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.Ping;
    public override int LargoCarga => 4;
    public override void EscribirCarga(Span<byte> d) => U32(d, 0, Marca);
}

public sealed record MensajeConectar(uint Sesion) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.Conectar;
    public override int LargoCarga => 4;
    public override void EscribirCarga(Span<byte> d) => U32(d, 0, Sesion);
    public override bool EnRango() => Sesion != 0;
}

public sealed record MensajePong(uint Marca, uint TiempoPlacaUs) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.Pong;
    public override int LargoCarga => 8;

    public override void EscribirCarga(Span<byte> d)
    {
        U32(d, 0, Marca);
        U32(d, 4, TiempoPlacaUs);
    }
}

public sealed record MensajeCredito(uint Sesion, uint Limite, uint Recibidos, ushort UltimaSeq) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.Credito;
    public override int LargoCarga => 14;

    public override void EscribirCarga(Span<byte> d)
    {
        U32(d, 0, Sesion);
        U32(d, 4, Limite);
        U32(d, 8, Recibidos);
        U16(d, 12, UltimaSeq);
    }
}

public sealed record MensajeEstado(
    byte Version, byte Banderas, byte VolumenPct, byte Preset, uint Sesion, uint FsHz,
    ushort BytesPorBloque, uint CapacidadBytes, uint ArranqueBytes, byte NBandas,
    AjusteBanda[] Bandas) : Mensaje
{
    public const int Largo = 23 + 7 * Config.NumBandas; // 58
    public const byte VersionProtocolo = 3; // 2: AUDIO en PCM de 24 bits; 3: 96 kHz, bloques de 960

    public bool Silencio => (Banderas & 1) != 0;
    public bool Bypass => (Banderas & 2) != 0;

    public override TipoMensaje Tipo => TipoMensaje.Estado;
    public override int LargoCarga => Largo;

    public override void EscribirCarga(Span<byte> d)
    {
        d[0] = Version;
        d[1] = Banderas;
        d[2] = VolumenPct;
        d[3] = Preset;
        U32(d, 4, Sesion);
        U32(d, 8, FsHz);
        U16(d, 12, BytesPorBloque);
        U32(d, 14, CapacidadBytes);
        U32(d, 18, ArranqueBytes);
        d[22] = NBandas;
        for (int k = 0; k < Config.NumBandas; k++)
        {
            int o = 23 + 7 * k;
            d[o] = (byte)Bandas[k].Tipo;
            U16(d, o + 1, Bandas[k].F0Hz);
            I16(d, o + 3, Bandas[k].GananciaCdb);
            U16(d, o + 5, Bandas[k].QMil);
        }
    }

    internal static MensajeEstado Leer(ReadOnlySpan<byte> c)
    {
        var bandas = new AjusteBanda[Config.NumBandas];
        for (int k = 0; k < bandas.Length; k++)
        {
            int o = 23 + 7 * k;
            bandas[k] = new AjusteBanda((TipoBanda)c[o], U16(c, o + 1), I16(c, o + 3), U16(c, o + 5));
        }
        return new MensajeEstado(c[0], c[1], c[2], c[3], U32(c, 4), U32(c, 8), U16(c, 12),
            U32(c, 14), U32(c, 18), c[22], bandas);
    }

    public override bool EnRango()
    {
        if (Version != VersionProtocolo || (Banderas & ~3) != 0 || VolumenPct > 100
            || (Preset >= Config.PresetsTotal && Preset != Config.PresetNinguno)
            || NBandas != Config.NumBandas || Bandas.Length != Config.NumBandas)
        {
            return false;
        }
        for (int k = 0; k < Bandas.Length; k++)
        {
            if (!Bandas[k].EsValido(k))
            {
                return false;
            }
        }
        return true;
    }
}

public sealed record MensajeAlarma(CodigoAlarma Codigo, uint Contador) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.Alarma;
    public override int LargoCarga => 5;

    public override void EscribirCarga(Span<byte> d)
    {
        d[0] = (byte)Codigo;
        U32(d, 1, Contador);
    }

    public override bool EnRango() => Codigo is CodigoAlarma.BuferVacio or CodigoAlarma.AudioDetenido;
}

public sealed record MensajeAck(ushort Seq, byte TipoConfirmado, Resultado Resultado) : Mensaje
{
    public override TipoMensaje Tipo => TipoMensaje.Ack;
    public override int LargoCarga => 4;

    public override void EscribirCarga(Span<byte> d)
    {
        U16(d, 0, Seq);
        d[2] = TipoConfirmado;
        d[3] = (byte)Resultado;
    }

    public override bool EnRango() => Resultado <= Resultado.Falla;
}
