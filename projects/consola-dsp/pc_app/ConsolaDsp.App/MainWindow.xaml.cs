// La ventana solo crea su modelo y lo libera al cerrar (guarda los ajustes y cierra el puerto).
using System.ComponentModel;
using System.Windows;
using ConsolaDsp.App.ViewModels;

namespace ConsolaDsp.App;

public partial class MainWindow : Window
{
    private readonly PrincipalViewModel _modelo = new();

    public MainWindow()
    {
        InitializeComponent();
        DataContext = _modelo;
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        _modelo.Dispose();
        base.OnClosing(e);
    }
}
