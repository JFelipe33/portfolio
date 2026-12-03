// Algoritmo de créditos del PC (protocolo.md §7). El PC lleva E (bytes de audio enviados)
// y la historia (seq, E tras la trama) de las últimas H tramas; un CREDITO (sesión, L, R, S)
// fija el ajuste A = R − E_S, y lo disponible es D = max(0, Δ(L, E + A)). Así descuenta
// los bytes en tránsito y nunca desborda el búfer de la placa aunque se pierdan tramas.
namespace ConsolaDsp.Core.Enlace;

public sealed class CreditosPc
{
    public const int Historia = 128;

    private readonly (ushort Seq, uint Enviados)[] _hist = new (ushort, uint)[Historia];
    private int _inicio;
    private int _cuenta;
    private uint _ajuste;
    private uint _limite;

    public CreditosPc(uint sesion, uint enviados = 0)
    {
        Sesion = sesion;
        Enviados = enviados;
    }

    public uint Sesion { get; }
    public uint Enviados { get; private set; }
    public bool Sincronizado { get; private set; }

    /// <summary>a − b con signo para contadores de 32 bits que dan la vuelta.</summary>
    public static int Diferencia(uint a, uint b) => unchecked((int)(a - b));

    /// <summary>Registra una trama enviada de cualquier tipo; bytesAudio es 2646 o 0.</summary>
    public void Enviada(ushort seq, int bytesAudio)
    {
        Enviados = unchecked(Enviados + (uint)bytesAudio);
        int pos = (_inicio + _cuenta) % Historia;
        _hist[pos] = (seq, Enviados);
        if (_cuenta < Historia)
        {
            _cuenta++;
        }
        else
        {
            _inicio = (_inicio + 1) % Historia;
        }
    }

    /// <summary>Procesa un CREDITO; false si es de otra sesión o su seq ya no está en la historia.</summary>
    public bool Recibir(uint sesion, uint limite, uint recibidos, ushort ultimaSeq)
    {
        Sincronizado = false;
        if (sesion != Sesion)
        {
            return false;
        }
        for (int k = _cuenta - 1; k >= 0; k--) // de la más reciente a la más antigua
        {
            var (seq, enviados) = _hist[(_inicio + k) % Historia];
            if (seq == ultimaSeq)
            {
                _ajuste = unchecked(recibidos - enviados);
                _limite = limite;
                Sincronizado = true;
                return true;
            }
        }
        return false;
    }

    /// <summary>Bytes de audio que se pueden enviar ahora.</summary>
    public int Disponible => Sincronizado ? Math.Max(0, Diferencia(_limite, unchecked(Enviados + _ajuste))) : 0;
}
