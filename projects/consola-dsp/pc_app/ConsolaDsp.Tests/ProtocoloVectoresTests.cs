// El protocolo del PC contra todos los vectores dorados de tests/vectores (los mismos que
// usa el C), generados por la referencia independiente en Python (protocolo.md §10).
using System.Text.Json;
using ConsolaDsp.Core;
using ConsolaDsp.Core.Enlace;
using ConsolaDsp.Core.Protocolo;
using Xunit;

namespace ConsolaDsp.Tests;

public class ProtocoloVectoresTests
{
    [Fact]
    public void Crc16_TodosLosCasos()
    {
        var v = Datos.Vector("crc16.json");
        Assert.Equal(0x29B1, Crc16.Calcular("123456789"u8));
        int n = 0;
        foreach (var c in v.GetProperty("casos").EnumerateArray())
        {
            Assert.Equal(c.GetProperty("crc").GetInt32(), Crc16.Calcular(Datos.Hex(c.GetProperty("datos").GetString()!)));
            n++;
        }
        Assert.True(n >= 20, $"solo {n} casos de CRC");
    }

    [Fact]
    public void Cobs_CodificaYDecodificaTodosLosCasos()
    {
        foreach (var c in Datos.Vector("cobs.json").GetProperty("casos").EnumerateArray())
        {
            var entrada = Datos.Hex(c.GetProperty("entrada").GetString()!);
            var salida = Datos.Hex(c.GetProperty("salida").GetString()!);
            Assert.Equal(Convert.ToHexString(salida), Convert.ToHexString(Cobs.Codificar(entrada)));
            Assert.Equal(Convert.ToHexString(entrada), Convert.ToHexString(Cobs.Decodificar(salida)!));
        }
    }

    [Fact]
    public void MensajesValidos_SeArmanYSeDecodificanIgual()
    {
        int n = 0;
        foreach (var v in Datos.Vector("mensajes.json").GetProperty("validos").EnumerateArray())
        {
            string nombre = v.GetProperty("nombre").GetString()!;
            byte codigo = (byte)v.GetProperty("codigo").GetInt32();
            ushort seq = (ushort)v.GetProperty("seq").GetInt32();
            var campos = v.GetProperty("campos");
            var trama = Datos.Hex(v.GetProperty("trama").GetString()!);

            // armar desde los campos, byte a byte
            var m = Construir(codigo, campos);
            Assert.Equal(v.GetProperty("carga").GetString(), Convert.ToHexString(m.Carga()).ToLowerInvariant());
            Assert.True(trama.AsSpan().SequenceEqual(Trama.Enlace(m, seq)), nombre);

            // decodificar la trama a los mismos campos
            var tramas = new List<TramaRecibida>();
            var dec = new DecodificadorFlujo();
            dec.Alimentar(trama, tramas.Add);
            var t = Assert.Single(tramas);
            Assert.Equal(seq, t.Seq);
            Assert.Equal(Resultado.Ok, Mensaje.Interpretar(t.Tipo, t.Carga, out var d));
            Assert.Equal(Aplanar(campos), Aplanar(JsonSerializer.SerializeToElement(Campos(d!))));
            n++;
        }
        Assert.Equal(121, n);
    }

    [Fact]
    public void MensajesInvalidos_SeRechazanConSuResultado()
    {
        int n = 0;
        foreach (var v in Datos.Vector("mensajes.json").GetProperty("invalidos").EnumerateArray())
        {
            var tramas = new List<TramaRecibida>();
            new DecodificadorFlujo().Alimentar(Datos.Hex(v.GetProperty("trama").GetString()!), tramas.Add);
            var t = Assert.Single(tramas);
            Assert.Equal(v.GetProperty("codigo").GetInt32(), t.Tipo);
            var r = Mensaje.Interpretar(t.Tipo, t.Carga, out var m);
            Assert.Equal(v.GetProperty("resultado").GetString(), r.ToString().ToLowerInvariant());
            Assert.Null(m);
            n++;
        }
        Assert.Equal(62, n);
    }

    [Theory]
    [InlineData(0)]    // de una vez
    [InlineData(1)]    // byte a byte
    [InlineData(7)]
    [InlineData(500)]
    public void Flujos_EntreganLasTramasYCuentanErrores(int trozo)
    {
        var v = Datos.Vector("flujo.json");
        int cap = v.GetProperty("capacidad").GetInt32();
        foreach (var f in v.GetProperty("flujos").EnumerateArray())
        {
            var bytes = Datos.Hex(f.GetProperty("bytes").GetString()!);
            var dec = new DecodificadorFlujo(cap);
            var obtenidas = new List<string>();
            int paso = trozo == 0 ? Math.Max(1, bytes.Length) : trozo;
            for (int i = 0; i < bytes.Length; i += paso)
            {
                var parte = bytes.AsSpan(i, Math.Min(paso, bytes.Length - i));
                obtenidas.AddRange(dec.AlimentarCrudo(parte).Select(t => Convert.ToHexString(t).ToLowerInvariant()));
            }
            var esperadas = f.GetProperty("tramas").EnumerateArray().Select(t => t.GetString()!).ToList();
            string nombre = f.GetProperty("nombre").GetString()!;
            Assert.True(esperadas.SequenceEqual(obtenidas), nombre);
            var e = f.GetProperty("errores");
            Assert.Equal(e.GetProperty("cobs").GetInt64(), dec.Errores.Cobs);
            Assert.Equal(e.GetProperty("longitud").GetInt64(), dec.Errores.Longitud);
            Assert.Equal(e.GetProperty("crc").GetInt64(), dec.Errores.Crc);
            Assert.Equal(e.GetProperty("desconocido").GetInt64(), dec.Errores.Desconocido);
        }
    }

    [Fact]
    public void Creditos_ReproduceLosEscenarios()
    {
        var v = Datos.Vector("creditos.json");
        Assert.Equal(Config.BytesAudio, v.GetProperty("bytes_audio").GetInt32());
        Assert.Equal(CreditosPc.Historia, v.GetProperty("historia").GetInt32());
        int eventos = 0;
        foreach (var esc in v.GetProperty("escenarios").EnumerateArray())
        {
            CreditosPc? c = null;
            foreach (var ev in esc.GetProperty("eventos").EnumerateArray())
            {
                switch (ev.GetProperty("op").GetString())
                {
                    case "iniciar":
                        c = new CreditosPc(ev.GetProperty("sesion").GetUInt32(), ev.GetProperty("enviados").GetUInt32());
                        break;
                    case "enviada":
                        c!.Enviada((ushort)ev.GetProperty("seq").GetInt32(), ev.GetProperty("audio").GetInt32());
                        break;
                    default:
                        c!.Recibir(ev.GetProperty("sesion").GetUInt32(), ev.GetProperty("limite").GetUInt32(),
                            ev.GetProperty("recibidos").GetUInt32(), (ushort)ev.GetProperty("ultima_seq").GetInt32());
                        break;
                }
                string donde = $"{esc.GetProperty("nombre").GetString()} evento {eventos}";
                Assert.True(ev.GetProperty("sincronizado").GetBoolean() == c!.Sincronizado, donde);
                Assert.True(ev.GetProperty("disponible").GetInt32() == c.Disponible, donde);
                eventos++;
            }
        }
        Assert.Equal(99, eventos); // 6 escenarios; si se regeneran los vectores, actualizar
    }

    // ---- campos de protocolo.md §4 ↔ mensajes ------------------------------------------

    private static Mensaje Construir(byte codigo, JsonElement c)
    {
        int I(string k) => c.GetProperty(k).GetInt32();
        uint U(string k) => c.GetProperty(k).GetUInt32();
        AjusteBanda Banda(JsonElement b) => new((TipoBanda)b.GetProperty("tipo").GetInt32(),
            (ushort)b.GetProperty("f0_hz").GetInt32(), (short)b.GetProperty("ganancia_cdb").GetInt32(),
            (ushort)b.GetProperty("q_mil").GetInt32());
        return (TipoMensaje)codigo switch
        {
            TipoMensaje.Audio => new MensajeAudio(c.GetProperty("muestras").EnumerateArray().Select(x => (short)x.GetInt32()).ToArray()),
            TipoMensaje.SetBanda => new MensajeSetBanda((byte)I("banda"), Banda(c)),
            TipoMensaje.SetVolumen => new MensajeSetVolumen((byte)I("volumen_pct"), (byte)I("bypass")),
            TipoMensaje.Silencio => new MensajeSilencio((byte)I("activo")),
            TipoMensaje.Preset => new MensajePreset((OperacionPreset)I("operacion"), (byte)I("numero")),
            TipoMensaje.Ping => new MensajePing(U("marca")),
            TipoMensaje.Conectar => new MensajeConectar(U("sesion")),
            TipoMensaje.Pong => new MensajePong(U("marca"), U("tiempo_placa_us")),
            TipoMensaje.Credito => new MensajeCredito(U("sesion"), U("limite"), U("recibidos"), (ushort)I("ultima_seq")),
            TipoMensaje.Estado => new MensajeEstado((byte)I("version"), (byte)(I("silencio") | (I("bypass") << 1)),
                (byte)I("volumen_pct"), (byte)I("preset"), U("sesion"), U("fs_hz"), (ushort)I("bytes_por_bloque"),
                U("capacidad_bytes"), U("arranque_bytes"), (byte)I("n_bandas"),
                c.GetProperty("bandas").EnumerateArray().Select(Banda).ToArray()),
            TipoMensaje.Alarma => new MensajeAlarma((CodigoAlarma)I("codigo"), U("contador")),
            TipoMensaje.Ack => new MensajeAck((ushort)I("seq"), (byte)I("tipo"), (Resultado)I("resultado")),
            _ => throw new ArgumentException($"código {codigo}"),
        };
    }

    private static Dictionary<string, object> Banda(AjusteBanda b) => new()
    {
        ["tipo"] = (int)b.Tipo, ["f0_hz"] = (int)b.F0Hz, ["ganancia_cdb"] = (int)b.GananciaCdb, ["q_mil"] = (int)b.QMil,
    };

    private static Dictionary<string, object> Campos(Mensaje m) => m switch
    {
        MensajeAudio a => new() { ["muestras"] = a.Muestras.Select(x => (int)x).ToArray() },
        MensajeSetBanda s => new(Banda(s.Ajuste)) { ["banda"] = (int)s.Banda },
        MensajeSetVolumen v => new() { ["volumen_pct"] = (int)v.VolumenPct, ["bypass"] = (int)v.Bypass },
        MensajeSilencio s => new() { ["activo"] = (int)s.Activo },
        MensajePreset p => new() { ["operacion"] = (int)p.Operacion, ["numero"] = (int)p.Numero },
        MensajePing p => new() { ["marca"] = p.Marca },
        MensajeConectar c => new() { ["sesion"] = c.Sesion },
        MensajePong p => new() { ["marca"] = p.Marca, ["tiempo_placa_us"] = p.TiempoPlacaUs },
        MensajeCredito c => new() { ["sesion"] = c.Sesion, ["limite"] = c.Limite, ["recibidos"] = c.Recibidos, ["ultima_seq"] = (int)c.UltimaSeq },
        MensajeEstado e => new()
        {
            ["version"] = (int)e.Version, ["silencio"] = e.Silencio ? 1 : 0, ["bypass"] = e.Bypass ? 1 : 0,
            ["volumen_pct"] = (int)e.VolumenPct, ["preset"] = (int)e.Preset, ["sesion"] = e.Sesion, ["fs_hz"] = e.FsHz,
            ["bytes_por_bloque"] = (int)e.BytesPorBloque, ["capacidad_bytes"] = e.CapacidadBytes,
            ["arranque_bytes"] = e.ArranqueBytes, ["n_bandas"] = (int)e.NBandas,
            ["bandas"] = e.Bandas.Select(Banda).ToArray(),
        },
        MensajeAlarma a => new() { ["codigo"] = (int)a.Codigo, ["contador"] = a.Contador },
        MensajeAck a => new() { ["seq"] = (int)a.Seq, ["tipo"] = (int)a.TipoConfirmado, ["resultado"] = (int)a.Resultado },
        _ => throw new ArgumentException(m.GetType().Name),
    };

    /// <summary>"ruta=valor" ordenado: compara objetos JSON sin depender del orden de las claves.</summary>
    private static List<string> Aplanar(JsonElement e)
    {
        var lista = new List<string>();
        void Rec(JsonElement x, string ruta)
        {
            switch (x.ValueKind)
            {
                case JsonValueKind.Object:
                    foreach (var p in x.EnumerateObject())
                    {
                        Rec(p.Value, ruta + "." + p.Name);
                    }
                    break;
                case JsonValueKind.Array:
                    int i = 0;
                    foreach (var y in x.EnumerateArray())
                    {
                        Rec(y, $"{ruta}[{i++}]");
                    }
                    break;
                default:
                    lista.Add(ruta + "=" + x.GetRawText());
                    break;
            }
        }
        Rec(e, "");
        lista.Sort(StringComparer.Ordinal);
        return lista;
    }
}
