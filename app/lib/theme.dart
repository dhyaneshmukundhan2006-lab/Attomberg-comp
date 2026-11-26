import 'package:material_ui/material_ui.dart';

/// The board's identity: a dark radar console, cyan instruments, honest
/// colour-coded link states.
abstract final class Ts {
  static const bg = Color(0xFF05090C);
  static const bgGlow = Color(0xFF0B1A21);
  static const panel = Color(0xFF0B1319);
  static const panelHi = Color(0xFF101E27);
  static const line = Color(0x2464E7F5);

  static const cyan = Color(0xFF35E3F2);
  static const green = Color(0xFF4ADE80);
  static const amber = Color(0xFFFBBF24);
  static const red = Color(0xFFF87171);
  static const violet = Color(0xFFA78BFA);

  static const text = Color(0xFFE6F3F7);
  static const dim = Color(0xFF7E97A3);

  static const targetColors = <Color>[cyan, amber, violet];

  static const radius = 18.0;

  static TextStyle label({Color color = dim}) => TextStyle(
        fontSize: 10,
        height: 1.2,
        letterSpacing: 1.6,
        fontWeight: FontWeight.w700,
        color: color,
      );

  /// Instrument numerals: monospace, tabular, tight — readable at arm's
  /// length and never shifting width as digits change.
  static TextStyle num(
    double size, {
    Color color = text,
    FontWeight weight = FontWeight.w700,
  }) =>
      TextStyle(
        fontFamily: 'monospace',
        fontFamilyFallback: const ['Roboto Mono', 'Menlo', 'Courier New'],
        fontSize: size,
        height: 1.05,
        fontWeight: weight,
        color: color,
        letterSpacing: -0.3,
        fontFeatures: const [FontFeature.tabularFigures()],
      );

  static TextStyle body({Color color = text, double size = 13}) => TextStyle(
        fontSize: size,
        height: 1.35,
        color: color,
        fontWeight: FontWeight.w500,
      );
}

ThemeData buildTheme() {
  final base = ThemeData(
    useMaterial3: true,
    brightness: Brightness.dark,
    scaffoldBackgroundColor: Ts.bg,
    colorScheme: const ColorScheme.dark(
      primary: Ts.cyan,
      onPrimary: Color(0xFF01232A),
      secondary: Ts.green,
      onSecondary: Color(0xFF04240F),
      surface: Ts.panel,
      onSurface: Ts.text,
      error: Ts.red,
    ),
  );

  return base.copyWith(
    textTheme: base.textTheme.apply(bodyColor: Ts.text, displayColor: Ts.text),
    splashFactory: InkSparkle.splashFactory,
    sliderTheme: base.sliderTheme.copyWith(
      trackHeight: 6,
      activeTrackColor: Ts.cyan,
      inactiveTrackColor: const Color(0xFF16303A),
      thumbColor: Ts.cyan,
      overlayColor: Ts.cyan.withValues(alpha: 0.12),
      thumbShape: const RoundSliderThumbShape(enabledThumbRadius: 11),
      overlayShape: const RoundSliderOverlayShape(overlayRadius: 22),
      valueIndicatorColor: Ts.panelHi,
      valueIndicatorTextStyle: Ts.num(13, color: Ts.cyan),
    ),
    dialogTheme: const DialogThemeData(backgroundColor: Ts.panelHi),
  );
}

/// Rounded instrument panel shared by the pan, fan and target sections.
class TsPanel extends StatelessWidget {
  const TsPanel({
    super.key,
    required this.child,
    this.padding = const EdgeInsets.fromLTRB(14, 12, 14, 14),
    this.accent,
    this.borderColor,
  });

  final Widget child;
  final EdgeInsets padding;
  final Color? accent;
  final Color? borderColor;

  @override
  Widget build(BuildContext context) {
    return DecoratedBox(
      decoration: BoxDecoration(
        color: Ts.panel,
        borderRadius: BorderRadius.circular(Ts.radius),
        border: Border.all(color: borderColor ?? Ts.line),
        gradient: accent == null
            ? null
            : LinearGradient(
                begin: Alignment.topCenter,
                end: Alignment.bottomCenter,
                colors: [accent!.withValues(alpha: 0.10), Ts.panel],
                stops: const [0, 0.7],
              ),
      ),
      child: Padding(padding: padding, child: child),
    );
  }
}

/// Small pill used for the link state and for units.
class StatePill extends StatelessWidget {
  const StatePill({
    super.key,
    required this.label,
    required this.color,
    this.blink = false,
    this.icon = true,
  });

  final String label;
  final Color color;
  final bool blink;
  final bool icon;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.12),
        borderRadius: BorderRadius.circular(999),
        border: Border.all(color: color.withValues(alpha: 0.45)),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          if (icon) ...[
            _Dot(color: color, blink: blink),
            const SizedBox(width: 7),
          ],
          Text(
            label,
            style: Ts.label(color: color).copyWith(letterSpacing: 1.3),
          ),
        ],
      ),
    );
  }
}

class _Dot extends StatefulWidget {
  const _Dot({required this.color, required this.blink});
  final Color color;
  final bool blink;

  @override
  State<_Dot> createState() => _DotState();
}

class _DotState extends State<_Dot> with SingleTickerProviderStateMixin {
  late final AnimationController _c = AnimationController(
    vsync: this,
    duration: const Duration(milliseconds: 1100),
  );

  @override
  void initState() {
    super.initState();
    if (widget.blink) _c.repeat(reverse: true);
  }

  @override
  void didUpdateWidget(covariant _Dot old) {
    super.didUpdateWidget(old);
    if (widget.blink && !_c.isAnimating) {
      _c.repeat(reverse: true);
    } else if (!widget.blink && _c.isAnimating) {
      _c.stop();
      _c.value = 1;
    }
  }

  @override
  void dispose() {
    _c.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return FadeTransition(
      opacity: widget.blink
          ? Tween<double>(begin: 0.25, end: 1).animate(_c)
          : const AlwaysStoppedAnimation(1),
      child: Container(
        width: 8,
        height: 8,
        decoration: BoxDecoration(
          color: widget.color,
          shape: BoxShape.circle,
          boxShadow: [
            BoxShadow(color: widget.color.withValues(alpha: 0.6), blurRadius: 6),
          ],
        ),
      ),
    );
  }
}

/// Label + big numeral pair used all over the instrument panels.
class Readout extends StatelessWidget {
  const Readout({
    super.key,
    required this.caption,
    required this.value,
    this.unit,
    this.color = Ts.text,
    this.size = 20,
    this.align = CrossAxisAlignment.start,
  });

  final String caption;
  final String value;
  final String? unit;
  final Color color;
  final double size;
  final CrossAxisAlignment align;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: align,
      mainAxisSize: MainAxisSize.min,
      children: [
        Text(caption.toUpperCase(), style: Ts.label()),
        const SizedBox(height: 4),
        RichText(
          text: TextSpan(
            children: [
              TextSpan(text: value, style: Ts.num(size, color: color)),
              if (unit != null)
                TextSpan(
                  text: ' $unit',
                  style: Ts.num(size * 0.55, color: Ts.dim),
                ),
            ],
          ),
        ),
      ],
    );
  }
}
