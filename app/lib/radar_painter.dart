import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import 'device_data.dart';
import 'theme.dart';

/// The hero: a bottom-anchored half-disc radar, 0° straight ahead, ±60° field
/// of view, rings per metre. Drawn from the same numbers the firmware tracks,
/// so the picture never flatters the sensor.
class RadarPainter extends CustomPainter {
  RadarPainter({
    required this.targets,
    required this.trails,
    required this.animation,
    required this.status,
    required this.scanning,
    required this.rangeMetres,
  }) : super(repaint: animation);

  final List<RadarTarget> targets;

  /// Slot index -> recent positions in metres (x right, y forward).
  final Map<int, List<Offset>> trails;
  final Animation<double> animation;
  final LinkStatus status;
  final bool scanning;
  final double rangeMetres;

  static const double fovDeg = 62;

  @override
  void paint(Canvas canvas, Size size) {
    final cx = size.width / 2;
    final cy = size.height - 10;
    final r = math.min(size.width * 0.47, size.height - 26);

    _drawBackdrop(canvas, size, Offset(cx, cy), r);
    _drawGrid(canvas, Offset(cx, cy), r);
    _drawSweep(canvas, Offset(cx, cy), r);
    _drawTrails(canvas, Offset(cx, cy), r);
    _drawTargets(canvas, Offset(cx, cy), r);

    if (targets.isEmpty) _drawEmpty(canvas, Offset(cx, cy), r);
  }

  void _drawBackdrop(Canvas canvas, Size size, Offset c, double r) {
    final rect = Rect.fromCircle(center: c, radius: r);
    final disc = Paint()
      ..shader = RadialGradient(
        center: const Alignment(0, 0.55),
        radius: 0.95,
        colors: [
          Ts.cyan.withValues(alpha: 0.055),
          Ts.bg.withValues(alpha: 0.0),
        ],
      ).createShader(rect);
    canvas.drawArc(rect, math.pi, math.pi, true, disc);
  }

  void _drawGrid(Canvas canvas, Offset c, double r) {
    final thin = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1
      ..color = Ts.cyan.withValues(alpha: 0.10);
    final mid = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1
      ..color = Ts.cyan.withValues(alpha: 0.18);

    // Range rings, one per metre.
    for (var m = 1; m <= rangeMetres.ceil(); m++) {
      final rr = r * (m / rangeMetres);
      canvas.drawArc(
        Rect.fromCircle(center: c, radius: rr),
        math.pi,
        math.pi,
        false,
        m == rangeMetres.ceil() ? mid : thin,
      );
    }

    // Bearing ticks every 15°, longer every 30°.
    for (var deg = -60; deg <= 60; deg += 15) {
      final a = deg * math.pi / 180;
      final major = deg % 30 == 0;
      final inner = Offset(
        c.dx + math.sin(a) * r * (major ? 0.93 : 0.965),
        c.dy - math.cos(a) * r * (major ? 0.93 : 0.965),
      );
      final outer = Offset(c.dx + math.sin(a) * r, c.dy - math.cos(a) * r);
      canvas.drawLine(inner, outer, major ? mid : thin);
      if (major) {
        _text(
          canvas,
          deg == 0 ? '0°' : '${deg.abs()}°',
          Offset(
            c.dx + math.sin(a) * (r + 8),
            c.dy - math.cos(a) * (r + 8),
          ),
          Ts.dim,
          9,
          center: true,
        );
      }
    }

    // Range labels along boresight.
    for (var m = 1; m <= rangeMetres.ceil(); m++) {
      _text(
        canvas,
        '${m}m',
        Offset(c.dx + 7, c.dy - r * (m / rangeMetres) - 6),
        Ts.dim.withValues(alpha: 0.7),
        9,
      );
    }

    // Baseline and the head marker.
    canvas.drawLine(
      Offset(c.dx - r, c.dy),
      Offset(c.dx + r, c.dy),
      Paint()..color = Ts.cyan.withValues(alpha: 0.22),
    );
    canvas.drawCircle(c, 3, Paint()..color = Ts.cyan);
    canvas.drawCircle(
      c,
      7,
      Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = 1
        ..color = Ts.cyan.withValues(alpha: 0.35),
    );
  }

  void _drawSweep(Canvas canvas, Offset c, double r) {
    final angle = animation.value * 2 * math.pi;
    final rect = Rect.fromCircle(center: c, radius: r);
    final sweepRad = 0.55;

    final wedge = Paint()
      ..shader = SweepGradient(
        startAngle: angle - sweepRad,
        endAngle: angle,
        colors: [
          Ts.cyan.withValues(alpha: 0),
          Ts.cyan.withValues(alpha: 0.001),
          Ts.cyan.withValues(alpha: status == LinkStatus.lost ? 0.06 : 0.16),
        ],
        stops: const [0, 0.55, 1],
        transform: GradientRotation(0),
      ).createShader(rect);

    canvas.save();
    canvas.translate(c.dx, c.dy);
    canvas.rotate(angle - math.pi / 2); // 0 rad points straight up
    canvas.translate(-c.dx, -c.dy);
    canvas.drawArc(rect, math.pi - sweepRad, sweepRad, true, wedge);
    canvas.restore();

    // Leading edge.
    final edge = Offset(
      c.dx + math.sin(angle) * r,
      c.dy - math.cos(angle) * r,
    );
    canvas.drawLine(
      c,
      edge,
      Paint()
        ..strokeWidth = 1.4
        ..shader = LinearGradient(
          colors: [
            Ts.cyan.withValues(alpha: 0.0),
            Ts.cyan.withValues(alpha: status == LinkStatus.lost ? 0.20 : 0.55),
          ],
        ).createShader(Rect.fromPoints(c, edge)),
    );
  }

  void _drawTrails(Canvas canvas, Offset c, double r) {
    for (final entry in trails.entries) {
      final pts = entry.value;
      if (pts.length < 2) continue;
      final color = Ts.targetColors[entry.key % Ts.targetColors.length];
      for (var i = 1; i < pts.length; i++) {
        final t = i / pts.length; // 0 = oldest
        final a = _toScreen(pts[i - 1], c, r);
        final b = _toScreen(pts[i], c, r);
        canvas.drawLine(
          a,
          b,
          Paint()
            ..strokeWidth = 1 + t * 1.6
            ..strokeCap = StrokeCap.round
            ..color = color.withValues(alpha: 0.06 + t * 0.28),
        );
      }
    }
  }

  void _drawTargets(Canvas canvas, Offset c, double r) {
    final pulse = 0.5 + 0.5 * math.sin(animation.value * 2 * math.pi * 3);

    for (final t in targets) {
      final color = Ts.targetColors[t.slot % Ts.targetColors.length];
      final p = _toScreen(Offset(t.x / 1000, t.y / 1000), c, r);

      // Glow.
      canvas.drawCircle(
        p,
        14 + pulse * 6,
        Paint()
          ..shader = RadialGradient(
            colors: [color.withValues(alpha: 0.22), color.withValues(alpha: 0)],
          ).createShader(Rect.fromCircle(center: p, radius: 20)),
      );
      canvas.drawCircle(
        p,
        4.5,
        Paint()..color = color,
      );
      canvas.drawCircle(
        p,
        10 + pulse * 2,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = 1.2
          ..color = color.withValues(alpha: 0.55),
      );

      _text(
        canvas,
        '${t.distanceM.toStringAsFixed(1)}m',
        p + const Offset(0, -22),
        color,
        11,
        center: true,
        bold: true,
      );
    }
  }

  void _drawEmpty(Canvas canvas, Offset c, double r) {
    if (scanning || status == LinkStatus.waiting) return;
    _text(
      canvas,
      'no targets in view',
      Offset(c.dx, c.dy - r * 0.52),
      Ts.dim.withValues(alpha: 0.85),
      12,
      center: true,
    );
  }

  Offset _toScreen(Offset metres, Offset c, double r) {
    final scale = r / rangeMetres;
    // Bearing measured from boresight (up), positive to the right.
    final dx = metres.dx * scale;
    final dy = -metres.dy * scale;
    final len = math.sqrt(dx * dx + dy * dy);
    // Keep points on the disc when a target is beyond the chosen range.
    if (len > r) {
      return c + Offset(dx, dy) * (r / len);
    }
    return c + Offset(dx, dy);
  }

  void _text(
    Canvas canvas,
    String s,
    Offset at,
    Color color,
    double size, {
    bool center = false,
    bool bold = false,
  }) {
    final tp = TextPainter(
      text: TextSpan(
        text: s,
        style: TextStyle(
          fontFamily: 'monospace',
          fontSize: size,
          color: color,
          fontWeight: bold ? FontWeight.w700 : FontWeight.w500,
          letterSpacing: 0.4,
        ),
      ),
      textDirection: TextDirection.ltr,
    )..layout();
    tp.paint(
      canvas,
      center ? at - Offset(tp.width / 2, tp.height / 2) : at,
    );
  }

  @override
  bool shouldRepaint(covariant RadarPainter old) =>
      old.targets != targets ||
      old.status != status ||
      old.scanning != scanning ||
      old.trails != trails ||
      old.rangeMetres != rangeMetres;
}
