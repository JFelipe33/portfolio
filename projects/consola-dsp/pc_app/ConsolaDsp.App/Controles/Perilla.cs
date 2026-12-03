// Perilla de ganancia: arrastrar arriba/abajo (150 px = todo el rango), rueda o flechas
// en pasos de 0,5 dB y doble clic para volver a 0. El arco va desde 0 dB (arriba) hasta
// el valor, así se ve de un vistazo si la banda sube o baja.
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;

namespace ConsolaDsp.App.Controles;

public sealed class Perilla : FrameworkElement
{
    private const double AnguloMax = 135;      // grados a cada lado de la vertical
    private const double PixelesRango = 150;

    public static readonly DependencyProperty ValorProperty = DependencyProperty.Register(
        nameof(Valor), typeof(double), typeof(Perilla),
        new FrameworkPropertyMetadata(0.0, FrameworkPropertyMetadataOptions.BindsTwoWayByDefault | FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty MinimoProperty = DependencyProperty.Register(
        nameof(Minimo), typeof(double), typeof(Perilla), new FrameworkPropertyMetadata(-12.0, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty MaximoProperty = DependencyProperty.Register(
        nameof(Maximo), typeof(double), typeof(Perilla), new FrameworkPropertyMetadata(12.0, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty PasoProperty = DependencyProperty.Register(
        nameof(Paso), typeof(double), typeof(Perilla), new PropertyMetadata(0.5));

    private Point _inicioArrastre;
    private double _valorInicial;

    public Perilla()
    {
        Focusable = true;
        Cursor = Cursors.SizeNS;
        ToolTip = "Arrastra arriba o abajo. Doble clic: 0 dB";
    }

    public double Valor { get => (double)GetValue(ValorProperty); set => SetValue(ValorProperty, value); }
    public double Minimo { get => (double)GetValue(MinimoProperty); set => SetValue(MinimoProperty, value); }
    public double Maximo { get => (double)GetValue(MaximoProperty); set => SetValue(MaximoProperty, value); }
    public double Paso { get => (double)GetValue(PasoProperty); set => SetValue(PasoProperty, value); }

    private void Fijar(double v) => Valor = Math.Clamp(Math.Round(v / Paso) * Paso, Minimo, Maximo);

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        Focus();
        if (e.ClickCount == 2)
        {
            Fijar(0);
            e.Handled = true;
            return;
        }
        _inicioArrastre = e.GetPosition(this);
        _valorInicial = Valor;
        CaptureMouse();
        e.Handled = true;
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        if (IsMouseCaptured)
        {
            double dy = _inicioArrastre.Y - e.GetPosition(this).Y;
            Fijar(_valorInicial + dy / PixelesRango * (Maximo - Minimo));
        }
    }

    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e) => ReleaseMouseCapture();

    protected override void OnMouseWheel(MouseWheelEventArgs e)
    {
        Fijar(Valor + Math.Sign(e.Delta) * Paso);
        e.Handled = true;
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        switch (e.Key)
        {
            case Key.Up or Key.Right: Fijar(Valor + Paso); break;
            case Key.Down or Key.Left: Fijar(Valor - Paso); break;
            case Key.Delete or Key.D0 or Key.NumPad0: Fijar(0); break;
            default: return;
        }
        e.Handled = true;
    }

    protected override void OnIsKeyboardFocusedChanged(DependencyPropertyChangedEventArgs e) => InvalidateVisual();

    protected override void OnRender(DrawingContext dc)
    {
        double r = Math.Min(ActualWidth, ActualHeight) / 2 - 4;
        if (r <= 0)
        {
            return;
        }
        var c = new Point(ActualWidth / 2, ActualHeight / 2);
        var acento = Recurso("Acento", Colors.DodgerBlue);
        var borde = Recurso("Borde", Colors.DimGray);

        dc.DrawRectangle(Brushes.Transparent, null, new Rect(RenderSize)); // toda el área recibe el ratón
        var pistaPen = new Pen(borde, 5) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round };
        dc.DrawGeometry(null, pistaPen, Arco(c, r, -AnguloMax, AnguloMax));

        double angulo = AnguloDe(Valor);
        if (Math.Abs(angulo) > 0.5)
        {
            var valorPen = new Pen(acento, 5) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round };
            dc.DrawGeometry(null, valorPen, Arco(c, r, Math.Min(0, angulo), Math.Max(0, angulo)));
        }

        // cuerpo con un degradado suave y el indicador
        double rc = r - 9;
        var cuerpo = new RadialGradientBrush(Colors.White, Color.FromRgb(0xE1, 0xE5, 0xEA))
        {
            GradientOrigin = new Point(0.35, 0.3),
        };
        dc.DrawEllipse(cuerpo, new Pen(new SolidColorBrush(Color.FromRgb(0xC9, 0xCF, 0xD8)), 1.5), c, rc, rc);
        if (IsKeyboardFocused)
        {
            dc.DrawEllipse(null, new Pen(Recurso("AcentoClaro", Colors.LightBlue), 1), c, rc + 2, rc + 2);
        }
        var p0 = Polar(c, rc * 0.35, angulo);
        var p1 = Polar(c, rc * 0.82, angulo);
        dc.DrawLine(new Pen(Recurso("Texto", Colors.Black), 3) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round }, p0, p1);
    }

    private double AnguloDe(double v)
    {
        double medio = (Maximo + Minimo) / 2, mitad = (Maximo - Minimo) / 2;
        return mitad <= 0 ? 0 : Math.Clamp((v - medio) / mitad, -1, 1) * AnguloMax;
    }

    /// <summary>Punto a <paramref name="grados"/> de la vertical, en sentido horario.</summary>
    private static Point Polar(Point c, double r, double grados)
    {
        double a = grados * Math.PI / 180;
        return new Point(c.X + r * Math.Sin(a), c.Y - r * Math.Cos(a));
    }

    private static StreamGeometry Arco(Point c, double r, double desde, double hasta)
    {
        var g = new StreamGeometry();
        using (var ctx = g.Open())
        {
            ctx.BeginFigure(Polar(c, r, desde), false, false);
            ctx.ArcTo(Polar(c, r, hasta), new Size(r, r), 0, hasta - desde > 180, SweepDirection.Clockwise, true, false);
        }
        g.Freeze();
        return g;
    }

    private Brush Recurso(string clave, Color respaldo) =>
        TryFindResource(clave) as Brush ?? new SolidColorBrush(respaldo);
}
