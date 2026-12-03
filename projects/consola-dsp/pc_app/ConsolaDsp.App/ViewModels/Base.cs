// Piezas mínimas de MVVM, sin bibliotecas externas.
using System.ComponentModel;
using System.Globalization;
using System.Runtime.CompilerServices;
using System.Windows.Input;

namespace ConsolaDsp.App.ViewModels;

public abstract class Observable : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;

    protected void Avisar([CallerMemberName] string? nombre = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nombre));

    protected bool Fijar<T>(ref T campo, T valor, [CallerMemberName] string? nombre = null)
    {
        if (EqualityComparer<T>.Default.Equals(campo, valor))
        {
            return false;
        }
        campo = valor;
        Avisar(nombre);
        return true;
    }
}

public sealed class Comando(Action<object?> ejecutar, Func<object?, bool>? puede = null) : ICommand
{
    public Comando(Action ejecutar, Func<bool>? puede = null)
        : this(_ => ejecutar(), puede == null ? null : _ => puede()) { }

    public event EventHandler? CanExecuteChanged
    {
        add => CommandManager.RequerySuggested += value;
        remove => CommandManager.RequerySuggested -= value;
    }

    public bool CanExecute(object? parametro) => puede?.Invoke(parametro) ?? true;
    public void Execute(object? parametro) => ejecutar(parametro);
}

/// <summary>Números para la interfaz en español: coma decimal y signo explícito.</summary>
public static class Formato
{
    public static string Db(double db) =>
        db.ToString("+0.0;−0.0;0.0", CultureInfo.InvariantCulture).Replace('.', ',') + " dB";

    public static string Hz(double hz) => hz >= 1000
        ? (hz / 1000).ToString(hz >= 10000 ? "0.#" : "0.##", CultureInfo.InvariantCulture).Replace('.', ',') + " kHz"
        : hz.ToString("0", CultureInfo.InvariantCulture) + " Hz";

    public static string Tiempo(TimeSpan t) =>
        t.TotalHours >= 1 ? t.ToString(@"h\:mm\:ss", CultureInfo.InvariantCulture) : t.ToString(@"mm\:ss", CultureInfo.InvariantCulture);
}
