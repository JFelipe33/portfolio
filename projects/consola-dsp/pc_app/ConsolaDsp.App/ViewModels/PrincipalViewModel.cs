// Modelo de la ventana única (diseno.md §8). Lleva lo que ve el usuario y lo traduce
// a órdenes para la sesión del enlace, que corre en su propio hilo (ServicioEnlace): todo
// lo que va hacia la placa se encola, y lo que llega de ella vuelve por el Dispatcher.
// Mensajes cortos que dicen qué hacer; la aplicación recuerda puerto, preset y volumen.
using System.Collections.ObjectModel;
using System.IO;
using System.Windows;
using System.Windows.Threading;
using ConsolaDsp.App.Servicios;
using ConsolaDsp.Core;
using ConsolaDsp.Core.Audio;
using ConsolaDsp.Core.Enlace;
using ConsolaDsp.Core.Protocolo;
using Microsoft.Win32;

namespace ConsolaDsp.App.ViewModels;

public sealed record PresetItem(int Numero, string Nombre, bool EsUsuario);

/// <summary>Una canción de la lista: de la carpeta de música o agregada a mano.</summary>
public sealed record CancionItem(string Ruta, string Nombre, bool DeCarpeta);

public sealed class PrincipalViewModel : Observable, IDisposable
{
    private const int DuracionMensajeS = 6;

    private readonly Dispatcher _ui;
    private readonly AjustesApp _ajustes = AjustesApp.Cargar();
    private readonly DispatcherTimer _reloj;
    private readonly DispatcherTimer _borrarMensaje;
    private ServicioEnlace? _servicio;
    private ConversorConsola? _conversor;
    private EstadoConexion _conexion = EstadoConexion.Desconectado;
    private bool _esperandoPrimerEstado;
    private bool _desdeLaPlaca;    // cambios que llegan de la placa: no se reenvían
    private bool _desdeElReloj;    // avance de la barra: no es una búsqueda

    private string? _puertoElegido;
    private string _nombreArchivo = "Elige una canción de la lista";
    private bool _reproduciendo;
    private double _posicionS;
    private double _duracionS = 1;
    private int _volumenPct;
    private bool _silenciado;
    private bool _bypass;
    private bool _modoAvanzado;
    private PresetItem? _presetElegido;
    private CancionItem? _cancionElegida;
    private bool _cambiandoLista;  // se rehace la lista: la selección no abre canciones
    private string _mensaje = "";
    private bool _mensajeEsError;

    public PrincipalViewModel()
    {
        _ui = Dispatcher.CurrentDispatcher;
        for (int i = 0; i < Config.NumBandas; i++)
        {
            var b = new BandaViewModel(i);
            b.CambioDelUsuario += AlCambiarBanda;
            Bandas.Add(b);
        }
        for (int n = 0; n < Config.PresetsTotal; n++)
        {
            bool usuario = n >= Config.PresetsFabrica;
            Presets.Add(new PresetItem(n, usuario ? $"Usuario {n - Config.PresetsFabrica + 1}" : Config.PresetsDeFabrica[n], usuario));
        }
        _volumenPct = _ajustes.VolumenPct;
        _presetElegido = Presets[_ajustes.Preset];

        AbrirCmd = new Comando(Abrir);
        ElegirCarpetaCmd = new Comando(ElegirCarpeta);
        ActualizarBibliotecaCmd = new Comando(CargarBiblioteca);
        QuitarCancionCmd = new Comando(QuitarCancion, () => _cancionElegida is { DeCarpeta: false });
        AnteriorCmd = new Comando(() => Saltar(-1), () => Canciones.Count > 0);
        SiguienteCmd = new Comando(() => Saltar(+1), () => Canciones.Count > 0);
        ReproducirCmd = new Comando(ReproducirOPausar, () => _conversor != null);
        DetenerCmd = new Comando(Detener, () => _conversor != null);
        ConectarCmd = new Comando(ConectarODesconectar, () => _puertoElegido != null);
        ActualizarPuertosCmd = new Comando(ActualizarPuertos);
        GuardarPresetCmd = new Comando(p => GuardarPreset(p as PresetItem), p => p is PresetItem { EsUsuario: true } && Conectado);

        _reloj = new DispatcherTimer(TimeSpan.FromMilliseconds(100), DispatcherPriority.Background, (_, _) => AvanzarBarra(), _ui);
        _borrarMensaje = new DispatcherTimer(TimeSpan.FromSeconds(DuracionMensajeS), DispatcherPriority.Background,
            (_, _) => { Mensaje = ""; _borrarMensaje!.Stop(); }, _ui);
        _borrarMensaje.Stop();

        CargarBiblioteca();
        ActualizarPuertos();
        if (_ajustes.Puerto != null && Puertos.Contains(_ajustes.Puerto))
        {
            _puertoElegido = _ajustes.Puerto;
            Conectar();
        }
    }

    // ---- lo que ve la ventana ---------------------------------------------------------

    public ObservableCollection<BandaViewModel> Bandas { get; } = new();
    public ObservableCollection<PresetItem> Presets { get; } = new();
    public ObservableCollection<string> Puertos { get; } = new();

    public ObservableCollection<CancionItem> Canciones { get; } = new();

    public Comando AbrirCmd { get; }
    public Comando ElegirCarpetaCmd { get; }
    public Comando ActualizarBibliotecaCmd { get; }
    public Comando QuitarCancionCmd { get; }
    public Comando AnteriorCmd { get; }
    public Comando SiguienteCmd { get; }

    /// <summary>La canción marcada en la lista; elegir otra la abre (y la hace sonar si hay placa).</summary>
    public CancionItem? CancionElegida
    {
        get => _cancionElegida;
        set
        {
            if (Fijar(ref _cancionElegida, value) && value != null && !_cambiandoLista)
            {
                Cargar(value);
            }
            CommandManagerInvalidar();
        }
    }

    public string TextoBiblioteca
    {
        get
        {
            string carpeta = _ajustes.CarpetaMusica is { } c ? Path.GetFileName(c.TrimEnd('\\', '/')) : "sin carpeta";
            return $"{Canciones.Count} canciones · carpeta: {carpeta}";
        }
    }
    public Comando ReproducirCmd { get; }
    public Comando DetenerCmd { get; }
    public Comando ConectarCmd { get; }
    public Comando ActualizarPuertosCmd { get; }
    public Comando GuardarPresetCmd { get; }

    public string? PuertoElegido
    {
        get => _puertoElegido;
        set
        {
            if (Fijar(ref _puertoElegido, value) && _servicio != null)
            {
                Desconectar(); // otro puerto: hay que volver a conectar
            }
        }
    }

    public bool Conectado => _conexion == EstadoConexion.Conectado;
    public bool Conectando => _conexion == EstadoConexion.Conectando;
    public string TextoConexion => _conexion switch
    {
        EstadoConexion.Conectado => "Conectado",
        EstadoConexion.Conectando => "Buscando la placa…",
        _ => "Sin conexión",
    };
    public string TextoBotonConectar => _servicio == null ? "Conectar" : "Desconectar";

    public string NombreArchivo { get => _nombreArchivo; private set => Fijar(ref _nombreArchivo, value); }

    public bool Reproduciendo
    {
        get => _reproduciendo;
        private set
        {
            if (Fijar(ref _reproduciendo, value))
            {
                Avisar(nameof(TextoReproducir));
            }
        }
    }

    public string TextoReproducir => _reproduciendo ? "Pausa" : "Reproducir";

    public double PosicionS
    {
        get => _posicionS;
        set
        {
            if (Fijar(ref _posicionS, value))
            {
                Avisar(nameof(TiempoActual));
                if (!_desdeElReloj)
                {
                    Buscar(TimeSpan.FromSeconds(value));
                }
            }
        }
    }

    public double DuracionS { get => _duracionS; private set { Fijar(ref _duracionS, value); Avisar(nameof(TiempoTotal)); } }
    public string TiempoActual => Formato.Tiempo(TimeSpan.FromSeconds(_posicionS));
    public string TiempoTotal => Formato.Tiempo(TimeSpan.FromSeconds(_duracionS));

    public int VolumenPct
    {
        get => _volumenPct;
        set
        {
            value = Math.Clamp(value, 0, 100);
            if (Fijar(ref _volumenPct, value))
            {
                Avisar(nameof(TextoVolumen));
                _ajustes.VolumenPct = value;
                EnviarVolumen();
            }
        }
    }

    public string TextoVolumen => $"{_volumenPct} %";

    public bool Silenciado
    {
        get => _silenciado;
        set
        {
            if (Fijar(ref _silenciado, value) && !_desdeLaPlaca)
            {
                _servicio?.Encolar(s => s.PedirSilencio(value));
            }
        }
    }

    /// <summary>Ecualizador desactivado (modo avanzado).</summary>
    public bool Bypass
    {
        get => _bypass;
        set
        {
            if (Fijar(ref _bypass, value) && !_desdeLaPlaca)
            {
                EnviarVolumen();
            }
        }
    }

    public bool ModoAvanzado { get => _modoAvanzado; set => Fijar(ref _modoAvanzado, value); }

    public PresetItem? PresetElegido
    {
        get => _presetElegido;
        set
        {
            if (Fijar(ref _presetElegido, value) && value != null && !_desdeLaPlaca)
            {
                _ajustes.Preset = value.Numero;
                _servicio?.Encolar(s => s.PedirPreset(OperacionPreset.Cargar, value.Numero));
            }
        }
    }

    public string Mensaje { get => _mensaje; private set { Fijar(ref _mensaje, value); Avisar(nameof(HayMensaje)); } }
    public bool HayMensaje => _mensaje.Length > 0;
    public bool MensajeEsError { get => _mensajeEsError; private set => Fijar(ref _mensajeEsError, value); }

    private void MostrarMensaje(string texto, bool error = false)
    {
        Mensaje = texto;
        MensajeEsError = error;
        _borrarMensaje.Stop();
        _borrarMensaje.Start();
    }

    // ---- conexión ---------------------------------------------------------------------

    private void ActualizarPuertos()
    {
        var actual = _puertoElegido;
        Puertos.Clear();
        foreach (var p in TransporteSerie.Puertos().Distinct().OrderBy(p => p, StringComparer.OrdinalIgnoreCase))
        {
            Puertos.Add(p);
        }
        if (actual != null && !Puertos.Contains(actual))
        {
            PuertoElegido = null;
        }
        var placa = TransporteSerie.PuertoDeLaPlaca();
        if (Puertos.Count == 0)
        {
            MostrarMensaje("No se ve ningún puerto. Conecta la placa por su conector USB y pulsa ⟳.");
        }
        else if (placa != null && _puertoElegido != placa)
        {
            PuertoElegido = placa; // la placa se reconoce por su VID/PID
        }
        else if (_puertoElegido == null && Puertos.Count == 1)
        {
            PuertoElegido = Puertos[0];
        }
    }

    private void ConectarODesconectar()
    {
        if (_servicio == null)
        {
            Conectar();
        }
        else
        {
            Desconectar();
        }
    }

    private void Conectar()
    {
        if (_puertoElegido == null)
        {
            return;
        }
        var transporte = new TransporteSerie(_puertoElegido);
        try
        {
            transporte.Abrir();
        }
        catch (Exception e) when (e is UnauthorizedAccessException or IOException or ArgumentException or InvalidOperationException)
        {
            transporte.Dispose();
            MostrarMensaje($"No se pudo abrir {_puertoElegido}. Cierra otros programas que lo usen y vuelve a intentar.", true);
            return;
        }
        _ajustes.Puerto = _puertoElegido;
        var servicio = new ServicioEnlace(transporte);
        var s = servicio.Sesion;
        s.ConexionCambiada += e => _ui.BeginInvoke(() => AlCambiarConexion(e));
        s.EstadoRecibido += e => _ui.BeginInvoke(() => AlRecibirEstado(e));
        s.AlarmaRecibida += a => _ui.BeginInvoke(() => AlRecibirAlarma(a));
        s.OrdenFallida += (m, r) => _ui.BeginInvoke(() => AlFallarOrden(m, r));
        s.OrdenConfirmada += m => _ui.BeginInvoke(() => AlConfirmarOrden(m));
        s.FinDeAudio += () => _ui.BeginInvoke(AlTerminarAudio);
        s.ErrorDeAudio += _ => _ui.BeginInvoke(() =>
        {
            Reproduciendo = false;
            _reloj.Stop();
            MostrarMensaje("No se pudo leer el archivo: puede estar dañado. Prueba con otro.", true);
        });
        servicio.Fallo += _ => _ui.BeginInvoke(() =>
        {
            Desconectar();
            MostrarMensaje("Se perdió la conexión. Revisa el cable USB y pulsa Conectar.", true);
        });
        _servicio = servicio;
        Avisar(nameof(TextoBotonConectar));
        servicio.Arrancar();
    }

    private void Desconectar()
    {
        var s = _servicio;
        _servicio = null;
        if (s != null)
        {
            // Cerrar espera al hilo del enlace (hasta 0,5 s): fuera del hilo de la UI.
            Task.Run(s.Dispose);
        }
        if (Reproduciendo)
        {
            Reproduciendo = false;
            _reloj.Stop();
        }
        AlCambiarConexion(EstadoConexion.Desconectado);
        Avisar(nameof(TextoBotonConectar));
    }

    private void AlCambiarConexion(EstadoConexion e)
    {
        _conexion = e;
        _esperandoPrimerEstado = e == EstadoConexion.Conectado;
        Avisar(nameof(Conectado));
        Avisar(nameof(Conectando));
        Avisar(nameof(TextoConexion));
        CommandManagerInvalidar();
    }

    private void AlRecibirEstado(MensajeEstado e)
    {
        _desdeLaPlaca = true;
        try
        {
            for (int i = 0; i < Config.NumBandas; i++)
            {
                Bandas[i].Aplicar(e.Bandas[i]);
            }
            Silenciado = e.Silencio;
            Bypass = e.Bypass;
            PresetElegido = e.Preset < Config.PresetsTotal ? Presets[e.Preset] : null;
        }
        finally
        {
            _desdeLaPlaca = false;
        }
        if (_esperandoPrimerEstado)
        {
            // Al conectar, la placa toma el volumen y el preset que se recordaron.
            _esperandoPrimerEstado = false;
            EnviarVolumen();
            if (e.Preset != _ajustes.Preset)
            {
                int n = _ajustes.Preset;
                _servicio?.Encolar(s => s.PedirPreset(OperacionPreset.Cargar, n));
            }
        }
    }

    private void AlRecibirAlarma(MensajeAlarma a) => MostrarMensaje(a.Codigo == CodigoAlarma.BuferVacio
        ? "El audio se cortó un momento. Si se repite, cierra programas pesados."
        : "La placa detuvo el audio. Pulsa Reproducir otra vez.", true);

    private void AlFallarOrden(Mensaje m, Resultado? r)
    {
        string texto = (m, r) switch
        {
            (MensajePreset { Operacion: OperacionPreset.Guardar }, Resultado.Ocupado) => "Pausa la reproducción para guardar.",
            (MensajePreset { Operacion: OperacionPreset.Guardar }, _) => "No se pudo guardar el preset. Inténtalo de nuevo.",
            (_, null) => "La placa no responde. Revisa el cable USB.",
            _ => "La placa no aceptó el cambio. Inténtalo de nuevo.",
        };
        MostrarMensaje(texto, true);
    }

    private void AlConfirmarOrden(Mensaje m)
    {
        if (m is MensajePreset { Operacion: OperacionPreset.Guardar } p)
        {
            MostrarMensaje($"Guardado en {Presets[p.Numero].Nombre}.");
        }
    }

    // ---- ecualizador, volumen y presets -----------------------------------------------

    private void AlCambiarBanda(BandaViewModel b)
    {
        var ajuste = b.Ajuste;
        int i = b.Indice;
        _servicio?.Encolar(s => s.PedirBanda(i, ajuste));
        if (_presetElegido != null)
        {
            _desdeLaPlaca = true; // solo cambia lo que se muestra: ya no es el preset tal cual
            PresetElegido = null;
            _desdeLaPlaca = false;
        }
    }

    private void EnviarVolumen()
    {
        int pct = _volumenPct;
        bool bypass = _bypass;
        _servicio?.Encolar(s => s.PedirVolumen(pct, bypass));
    }

    private void GuardarPreset(PresetItem? p)
    {
        if (p is not { EsUsuario: true })
        {
            return;
        }
        int n = p.Numero;
        _servicio?.Encolar(s => s.PedirPreset(OperacionPreset.Guardar, n));
    }

    // ---- reproducción -----------------------------------------------------------------

    // ---- biblioteca: canciones agregadas y carpeta de música ----------------------------

    /// <summary>Agrega una o varias canciones a la lista y elige la primera agregada.</summary>
    private void Abrir()
    {
        var dialogo = new OpenFileDialog
        {
            Filter = FabricaDecodificador.Filtro,
            Title = "Agregar canciones",
            Multiselect = true,
            InitialDirectory = _ajustes.CarpetaAudio ?? Environment.GetFolderPath(Environment.SpecialFolder.MyMusic),
        };
        if (dialogo.ShowDialog() != true || dialogo.FileNames.Length == 0)
        {
            return;
        }
        _ajustes.CarpetaAudio = Path.GetDirectoryName(dialogo.FileNames[0]);
        CancionItem? primera = null;
        foreach (var ruta in dialogo.FileNames)
        {
            var item = Canciones.FirstOrDefault(c => string.Equals(c.Ruta, ruta, StringComparison.OrdinalIgnoreCase));
            if (item == null)
            {
                item = new CancionItem(ruta, Path.GetFileNameWithoutExtension(ruta), false);
                Canciones.Add(item);
                _ajustes.Canciones.Add(ruta);
            }
            primera ??= item;
        }
        _ajustes.Guardar();
        Avisar(nameof(TextoBiblioteca));
        CancionElegida = primera;
    }

    private void ElegirCarpeta()
    {
        var dialogo = new OpenFolderDialog
        {
            Title = "Carpeta de música",
            InitialDirectory = _ajustes.CarpetaMusica ?? Environment.GetFolderPath(Environment.SpecialFolder.MyMusic),
        };
        if (dialogo.ShowDialog() != true)
        {
            return;
        }
        _ajustes.CarpetaMusica = dialogo.FolderName;
        _ajustes.Guardar();
        CargarBiblioteca();
        MostrarMensaje(Canciones.Any(c => c.DeCarpeta)
            ? "Carpeta lista: elige una canción de la lista."
            : "En esa carpeta no hay canciones (MP3, WAV, FLAC, M4A, AAC, WMA u OGG).");
    }

    /// <summary>Lee la carpeta de música (con subcarpetas) y las canciones agregadas a mano.</summary>
    private void CargarBiblioteca()
    {
        var elegida = _cancionElegida?.Ruta;
        _cambiandoLista = true;
        try
        {
            Canciones.Clear();
            var vistas = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            string? carpeta = _ajustes.CarpetaMusica;
            if (carpeta != null && Directory.Exists(carpeta))
            {
                IEnumerable<string> archivos;
                try
                {
                    archivos = Directory.EnumerateFiles(carpeta, "*.*", new EnumerationOptions
                    {
                        RecurseSubdirectories = true,
                        IgnoreInaccessible = true,
                    }).Where(FabricaDecodificador.EsAudio).OrderBy(r => r, StringComparer.OrdinalIgnoreCase).ToList();
                }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException)
                {
                    archivos = Array.Empty<string>();
                }
                foreach (var r in archivos)
                {
                    if (vistas.Add(r))
                    {
                        Canciones.Add(new CancionItem(r, Path.GetFileNameWithoutExtension(r), true));
                    }
                }
            }
            _ajustes.Canciones.RemoveAll(r => !File.Exists(r));
            foreach (var r in _ajustes.Canciones)
            {
                if (vistas.Add(r))
                {
                    Canciones.Add(new CancionItem(r, Path.GetFileNameWithoutExtension(r), false));
                }
            }
            _cancionElegida = Canciones.FirstOrDefault(c => string.Equals(c.Ruta, elegida, StringComparison.OrdinalIgnoreCase));
        }
        finally
        {
            _cambiandoLista = false;
        }
        Avisar(nameof(CancionElegida));
        Avisar(nameof(TextoBiblioteca));
        CommandManagerInvalidar();
    }

    private void QuitarCancion()
    {
        var c = _cancionElegida;
        if (c == null)
        {
            return;
        }
        int i = Canciones.IndexOf(c);
        if (c.DeCarpeta)
        {
            MostrarMensaje("Esta canción es de la carpeta de música: para quitarla, sácala de la carpeta.");
            return;
        }
        _ajustes.Canciones.RemoveAll(r => string.Equals(r, c.Ruta, StringComparison.OrdinalIgnoreCase));
        _ajustes.Guardar();
        _cambiandoLista = true;
        Canciones.Remove(c);
        _cancionElegida = null;
        _cambiandoLista = false;
        Avisar(nameof(CancionElegida));
        Avisar(nameof(TextoBiblioteca));
        if (i >= 0 && i < Canciones.Count)
        {
            _cambiandoLista = true;
            CancionElegida = Canciones[i]; // queda marcada, sin cortar lo que suena
            _cambiandoLista = false;
        }
    }

    /// <summary>Pasa a la canción vecina (+1 siguiente, −1 anterior); devuelve si había.</summary>
    private bool Saltar(int paso)
    {
        if (Canciones.Count == 0)
        {
            return false;
        }
        int i = _cancionElegida == null ? -1 : Canciones.IndexOf(_cancionElegida);
        int j = i + paso;
        if (j < 0 || j >= Canciones.Count)
        {
            return false;
        }
        CancionElegida = Canciones[j]; // Cargar la hace sonar si la placa está conectada
        return true;
    }

    /// <summary>Abre la canción para reproducirla; si la placa está conectada, empieza a sonar.</summary>
    private void Cargar(CancionItem c)
    {
        IDecodificador dec;
        try
        {
            dec = FabricaDecodificador.Abrir(c.Ruta);
        }
        catch (Decodificadores.FormatoNoSoportadoException e)
        {
            MostrarMensaje(e.Message, true);
            return;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            MostrarMensaje("No se pudo leer el archivo. Comprueba que exista y que no esté abierto en otro programa.", true);
            return;
        }
        CerrarArchivo();
        _conversor = new ConversorConsola(dec);
        NombreArchivo = c.Nombre;
        DuracionS = Math.Max(1, dec.Duracion.TotalSeconds);
        MoverBarra(0);
        CommandManagerInvalidar();
        if (Conectado)
        {
            ReproducirOPausar();
        }
        else
        {
            MostrarMensaje("Canción lista. Conecta la placa para reproducir.");
        }
    }

    private void CerrarArchivo()
    {
        var viejo = _conversor;
        _conversor = null;
        Reproduciendo = false;
        _reloj.Stop();
        if (viejo == null)
        {
            return;
        }
        if (_servicio != null)
        {
            _servicio.Encolar(s => { s.Fuente = null; viejo.Dispose(); }); // lo usa el hilo del enlace
        }
        else
        {
            viejo.Dispose();
        }
    }

    private void ReproducirOPausar()
    {
        var conv = _conversor;
        if (conv == null)
        {
            return;
        }
        if (Reproduciendo)
        {
            _servicio?.Encolar(s => s.Fuente = null);
            Reproduciendo = false;
            _reloj.Stop();
            return;
        }
        if (_servicio == null || !Conectado)
        {
            MostrarMensaje("Conecta la placa para reproducir.", true);
            return;
        }
        _servicio.Encolar(s => s.Fuente = conv);
        Reproduciendo = true;
        _reloj.Start();
    }

    private void Detener()
    {
        var conv = _conversor;
        if (conv == null)
        {
            return;
        }
        Reproduciendo = false;
        _reloj.Stop();
        if (_servicio != null)
        {
            _servicio.Encolar(s => { s.Fuente = null; conv.Posicionar(TimeSpan.Zero); });
        }
        else
        {
            conv.Posicionar(TimeSpan.Zero);
        }
        MoverBarra(0);
    }

    private void Buscar(TimeSpan t)
    {
        var conv = _conversor;
        if (conv == null)
        {
            return;
        }
        if (_servicio != null)
        {
            _servicio.Encolar(_ => conv.Posicionar(t));
        }
        else
        {
            conv.Posicionar(t);
        }
    }

    private void AlTerminarAudio()
    {
        // Al terminar una canción sigue la próxima de la lista; tras la última, se detiene.
        if (!Saltar(+1))
        {
            Detener();
        }
    }

    private void AvanzarBarra()
    {
        if (_conversor != null)
        {
            MoverBarra(_conversor.Posicion.TotalSeconds);
        }
    }

    private void MoverBarra(double s)
    {
        _desdeElReloj = true;
        PosicionS = Math.Min(s, _duracionS);
        _desdeElReloj = false;
    }

    // ---- utilidades -------------------------------------------------------------------

    private static void CommandManagerInvalidar() => System.Windows.Input.CommandManager.InvalidateRequerySuggested();

    public void Dispose()
    {
        _ajustes.Guardar();
        _reloj.Stop();
        _servicio?.Dispose();
        _servicio = null;
        _conversor?.Dispose();
    }
}
