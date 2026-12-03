// Una banda del ecualizador vista por la interfaz: la perilla y el punto de la curva
// escriben aquí; cada cambio se limita a lo que la placa acepta (pasos de 0,5 dB, f0 y Q
// en su rango) y se avisa al modelo principal para enviarlo.
using ConsolaDsp.Core;
using ConsolaDsp.Core.Ecualizador;
using ConsolaDsp.Core.Protocolo;

namespace ConsolaDsp.App.ViewModels;

public sealed class BandaViewModel : Observable
{
    private AjusteBanda _ajuste;

    public BandaViewModel(int indice)
    {
        Indice = indice;
        Definicion = Config.Bandas[indice];
        _ajuste = AjusteBanda.PorOmision(indice);
    }

    public int Indice { get; }
    public DefinicionBanda Definicion { get; }
    public string Nombre => Definicion.Nombre;
    public bool TieneQ => Definicion.QMinMil != Definicion.QMaxMil;

    /// <summary>Lo pidió el usuario (no un ESTADO de la placa): hay que enviarlo.</summary>
    public event Action<BandaViewModel>? CambioDelUsuario;

    public AjusteBanda Ajuste => _ajuste;

    public double GananciaDb
    {
        get => _ajuste.GananciaCdb / 100.0;
        set => Cambiar(Limites.Limitar(Indice, _ajuste.F0Hz, value, _ajuste.QMil / 1000.0));
    }

    public double F0Hz
    {
        get => _ajuste.F0Hz;
        set => Cambiar(Limites.Limitar(Indice, value, GananciaDb, _ajuste.QMil / 1000.0));
    }

    public double Q
    {
        get => _ajuste.QMil / 1000.0;
        set => Cambiar(Limites.Limitar(Indice, _ajuste.F0Hz, GananciaDb, value));
    }

    public string GananciaTexto => Formato.Db(GananciaDb);
    public string DetalleTexto => TieneQ
        ? $"{Formato.Hz(F0Hz)} · Q {Q.ToString("0.00", System.Globalization.CultureInfo.InvariantCulture).Replace('.', ',')}"
        : Formato.Hz(F0Hz);

    private void Cambiar(AjusteBanda nuevo)
    {
        if (Aplicar(nuevo))
        {
            CambioDelUsuario?.Invoke(this);
        }
    }

    /// <summary>Fija el ajuste sin enviarlo (llega de la placa).</summary>
    public bool Aplicar(AjusteBanda nuevo)
    {
        if (nuevo == _ajuste)
        {
            return false;
        }
        _ajuste = nuevo;
        Avisar(nameof(GananciaDb));
        Avisar(nameof(F0Hz));
        Avisar(nameof(Q));
        Avisar(nameof(GananciaTexto));
        Avisar(nameof(DetalleTexto));
        Avisar(nameof(Ajuste));
        return true;
    }
}
