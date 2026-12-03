// Recepción por flujo de bytes (protocolo.md §6): decodifica COBS byte a byte en un
// búfer de capacidad fija y valida cada trama al llegar el 0x00, en el orden de la
// especificación. Se resincroniza en cada 0x00 pase lo que pase con la trama anterior.
namespace ConsolaDsp.Core.Protocolo;

public sealed class ContadoresError
{
    public long Cobs { get; internal set; }
    public long Longitud { get; internal set; }
    public long Crc { get; internal set; }
    public long Desconocido { get; internal set; }
}

public sealed class DecodificadorFlujo
{
    private readonly byte[] _bufer;
    private int _n;              // bytes decodificados de la trama en curso
    private bool _hayBytes;      // llegó algo desde el último 0x00
    private bool _sobredimensionada;
    private int _restantes;      // bytes de datos que faltan en el grupo actual
    private bool _hayGrupoPrevio;
    private byte _codigoPrevio;

    public DecodificadorFlujo(int capacidad = Trama.Maxima)
    {
        _bufer = new byte[capacidad];
    }

    public ContadoresError Errores { get; } = new();

    /// <summary>Alimenta bytes del enlace y llama a <paramref name="entregar"/> con cada trama válida.</summary>
    public void Alimentar(ReadOnlySpan<byte> datos, Action<TramaRecibida> entregar)
    {
        foreach (byte b in datos)
        {
            if (b == 0)
            {
                Cerrar(entregar);
                continue;
            }
            _hayBytes = true;
            if (_sobredimensionada)
            {
                continue;
            }
            if (_restantes == 0)
            {
                // byte de código: el grupo anterior aporta su cero implícito
                if (_hayGrupoPrevio && _codigoPrevio != 0xFF)
                {
                    Agregar(0);
                }
                _codigoPrevio = b;
                _hayGrupoPrevio = true;
                _restantes = b - 1;
            }
            else
            {
                Agregar(b);
                _restantes--;
            }
        }
    }

    /// <summary>Lista de tramas crudas (cabecera + carga + CRC); útil para pruebas.</summary>
    public List<byte[]> AlimentarCrudo(ReadOnlySpan<byte> datos)
    {
        var lista = new List<byte[]>();
        Alimentar(datos, t => lista.Add(Trama.Cruda(t.Tipo, t.Seq, t.Carga)));
        return lista;
    }

    private void Agregar(byte b)
    {
        if (_n >= _bufer.Length)
        {
            _sobredimensionada = true;
            return;
        }
        _bufer[_n++] = b;
    }

    private void Cerrar(Action<TramaRecibida> entregar)
    {
        bool hubo = _hayBytes;
        bool sobre = _sobredimensionada;
        bool cortada = _restantes != 0;
        int n = _n;
        _n = 0;
        _hayBytes = false;
        _sobredimensionada = false;
        _restantes = 0;
        _hayGrupoPrevio = false;

        if (!hubo)
        {
            return;
        }
        if (sobre)
        {
            Errores.Longitud++;
            return;
        }
        if (cortada)
        {
            Errores.Cobs++;
            return;
        }
        if (n < Trama.Sobrecarga)
        {
            Errores.Longitud++;
            return;
        }
        var t = _bufer.AsSpan(0, n);
        if (Crc16.Calcular(t[..^2]) != Mensaje.U16(t, n - 2))
        {
            Errores.Crc++;
            return;
        }
        if (Mensaje.U16(t, 3) != n - Trama.Sobrecarga)
        {
            Errores.Longitud++;
            return;
        }
        if (Mensaje.LargoDe(t[0]) < 0)
        {
            Errores.Desconocido++; // se entrega igual (§6, paso 7)
        }
        entregar(Trama.Partir(t));
    }
}
