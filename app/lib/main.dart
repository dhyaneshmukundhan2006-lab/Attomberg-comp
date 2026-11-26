import 'dart:async';
import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';

import 'device_api.dart';
import 'device_data.dart';
import 'radar_painter.dart';
import 'theme.dart';

void main() => runApp(const TargetSweepApp());

class TargetSweepApp extends StatelessWidget {
  const TargetSweepApp({super.key, this.api});

  /// Injected in tests; null means talk to the board.
  final DeviceApi? api;

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'TargetSweep',
      debugShowCheckedModeBanner: false,
      theme: buildTheme(),
      home: HomeScreen(api: api ?? HttpDeviceApi()),
    );
  }
}

class HomeScreen extends StatefulWidget {
  const HomeScreen({super.key, required this.api});

  final DeviceApi api;

  @override
  State<HomeScreen> createState() => _HomeScreenState();
}

class _HomeScreenState extends State<HomeScreen>
    with SingleTickerProviderStateMixin, WidgetsBindingObserver {
  /// One poll of `/api` every 200 ms: fast enough for a hand-held view, slow
  /// enough to leave the ESP32's single core alone. Never two in flight.
  static const _interval = Duration(milliseconds: 200);

  DeviceState? _state;
  Timer? _timer;
  bool _inFlight = false;
  bool _unreachable = false;
  DateTime _lastOk = DateTime.fromMillisecondsSinceEpoch(0);

  // Client-side derived numbers.
  int _fps = 0;
  int _prevFrames = 0;
  int _prevFramesMs = 0;

  // Trails, keyed by the board's target slot.
  final Map<int, List<Offset>> _trails = {};
  int _lastTrailMs = 0;

  // Optimistic pan direction so the button lights up on touch, not on poll.
  int _uiPanDir = 0;

  // Fan slider is only authoritative while the finger is down.
  double? _dragPct;
  int _lastFanSendMs = 0;

  late final AnimationController _sweep = AnimationController(
    vsync: this,
    duration: const Duration(seconds: 6),
  )..repeat();

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _startPolling();
    _poll();
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    _timer?.cancel();
    _sweep.dispose();
    super.dispose();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    // No polling in the background: the phone's radio should not be held by a
    // screen nobody is looking at.
    if (state == AppLifecycleState.resumed) {
      _startPolling();
      _poll();
    } else {
      _timer?.cancel();
      _timer = null;
    }
  }

  void _startPolling() {
    _timer?.cancel();
    _timer = Timer.periodic(_interval, (_) => _poll());
  }

  Future<void> _poll() async {
    if (_inFlight) return;
    _inFlight = true;
    try {
      final s = await widget.api.state();
      if (!mounted) return;
      _lastOk = DateTime.now();
      _ingest(s);
      setState(() {
        _state = s;
        _unreachable = false;
      });
    } catch (_) {
      if (!mounted) return;
      setState(() {
        _unreachable = DateTime.now().difference(_lastOk).inMilliseconds > 1200;
      });
    } finally {
      _inFlight = false;
    }
  }

  void _ingest(DeviceState s) {
    // Frame rate from the board's own frame counter, not from poll timing.
    if (_prevFramesMs == 0) {
      _prevFrames = s.frames;
      _prevFramesMs = s.uptimeMs;
    } else if (s.uptimeMs - _prevFramesMs >= 1000) {
      final dt = (s.uptimeMs - _prevFramesMs) / 1000;
      _fps = ((s.frames - _prevFrames) / dt).round().clamp(0, 99);
      _prevFrames = s.frames;
      _prevFramesMs = s.uptimeMs;
    }

    // Trails: one sample per slot per frame at most.
    if (s.uptimeMs - _lastTrailMs >= 120) {
      _lastTrailMs = s.uptimeMs;
      final live = s.targets.map((t) => t.slot).toSet();
      for (final t in s.targets) {
        final list = _trails.putIfAbsent(t.slot, () => <Offset>[]);
        list.add(Offset(t.x / 1000, t.y / 1000));
        if (list.length > 40) list.removeAt(0);
      }
      for (final slot in _trails.keys.toList()) {
        if (!live.contains(slot)) _trails.remove(slot);
      }
    }
  }

  Future<void> _fire(Future<void> Function() call) async {
    try {
      await call();
    } catch (_) {
      // A dropped control command surfaces as a stale poll; nothing to log on
      // a phone with no console the user can see.
    }
  }

  // ---------------------------------------------------------------- actions

  void _panHold(int dir) {
    if (_uiPanDir == dir) return;
    HapticFeedback.selectionClick();
    setState(() => _uiPanDir = dir);
    unawaited(_fire(() => widget.api.pan(dir > 0 ? 'right' : 'left')));
  }

  void _panRelease() {
    if (_uiPanDir == 0) return;
    setState(() => _uiPanDir = 0);
    unawaited(_fire(() => widget.api.pan('stop')));
  }

  void _panCommand(String cmd) {
    HapticFeedback.selectionClick();
    if (cmd == 'stop') setState(() => _uiPanDir = 0);
    unawaited(_fire(() => widget.api.pan(cmd)));
    _poll();
  }

  void _toggleFan(double pct) {
    final on = _state?.fan.on ?? false;
    HapticFeedback.mediumImpact();
    unawaited(_fire(() => widget.api.fan(on ? 'off' : 'on', pct: pct.round())));
    _poll();
  }

  void _setThrottle(double pct) {
    setState(() => _dragPct = pct);
    final now = DateTime.now().millisecondsSinceEpoch;
    if (now - _lastFanSendMs < 180) return;
    _lastFanSendMs = now;
    unawaited(_fire(() => widget.api.fan('set', pct: pct.round())));
  }

  void _commitThrottle(double pct) {
    _lastFanSendMs = DateTime.now().millisecondsSinceEpoch;
    unawaited(_fire(() => widget.api.fan('set', pct: pct.round())));
    _poll();
    setState(() => _dragPct = null);
  }

  // ------------------------------------------------------------------- view

  @override
  Widget build(BuildContext context) {
    final s = _state;
    return Scaffold(
      body: Container(
        decoration: const BoxDecoration(
          gradient: RadialGradient(
            center: Alignment(0, -0.85),
            radius: 1.1,
            colors: [Ts.bgGlow, Ts.bg],
          ),
        ),
        child: SafeArea(
          bottom: false,
          child: LayoutBuilder(
            builder: (context, cons) {
              return SingleChildScrollView(
                physics: const ClampingScrollPhysics(),
                padding: const EdgeInsets.fromLTRB(14, 10, 14, 16),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    _header(s),
                    const SizedBox(height: 12),
                    _radar(s, cons.maxWidth - 28),
                    const SizedBox(height: 12),
                    _statsStrip(s),
                    const SizedBox(height: 12),
                    _panPanel(s),
                    const SizedBox(height: 12),
                    _fanPanel(s),
                    if (s != null && s.targets.isNotEmpty) ...[
                      const SizedBox(height: 12),
                      _targetsPanel(s),
                    ],
                    const SizedBox(height: 14),
                    _footer(s),
                  ],
                ),
              );
            },
          ),
        ),
      ),
    );
  }

  Widget _header(DeviceState? s) {
    final (label, color, blink) = _stripState(s);
    return Row(
      crossAxisAlignment: CrossAxisAlignment.center,
      children: [
        Expanded(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            mainAxisSize: MainAxisSize.min,
            children: [
              FittedBox(
                fit: BoxFit.scaleDown,
                alignment: Alignment.centerLeft,
                child: Row(
                  crossAxisAlignment: CrossAxisAlignment.baseline,
                  textBaseline: TextBaseline.alphabetic,
                  children: [
                    Text(
                      'TARGET',
                      style: Ts.num(19, color: Ts.text).copyWith(letterSpacing: 1.0),
                    ),
                    Text(
                      'SWEEP',
                      style: Ts.num(19, color: Ts.cyan).copyWith(letterSpacing: 1.0),
                    ),
                  ],
                ),
              ),
              const SizedBox(height: 3),
              Text(
                'RADAR PEDESTAL FAN',
                style: Ts.label(),
                maxLines: 1,
                overflow: TextOverflow.clip,
              ),
            ],
          ),
        ),
        const SizedBox(width: 10),
        StatePill(label: label, color: color, blink: blink),
      ],
    );
  }

  (String, Color, bool) _stripState(DeviceState? s) {
    if (_unreachable) return ('NO LINK', Ts.red, true);
    if (s == null) return ('CONNECTING', Ts.dim, true);
    switch (s.link) {
      case LinkStatus.live:
        return ('LIVE', Ts.green, false);
      case LinkStatus.scanning:
        return (s.phase == 'baud-scan' ? 'BAUD SCAN' : 'PIN SCAN', Ts.amber, true);
      case LinkStatus.lost:
        return ('SIGNAL LOST', Ts.amber, true);
      case LinkStatus.waiting:
        return ('WAITING', Ts.cyan, true);
    }
  }

  Widget _radar(DeviceState? s, double width) {
    final height = math.min(width * 0.66, 250.0);
    final status = _unreachable ? LinkStatus.lost : (s?.link ?? LinkStatus.waiting);
    return SizedBox(
      height: height,
      child: Stack(
        clipBehavior: Clip.none,
        children: [
          Positioned.fill(
            child: CustomPaint(
              painter: RadarPainter(
                targets: s?.targets ?? const [],
                trails: _trails,
                animation: _sweep,
                status: status,
                scanning: s?.scanning ?? true,
                rangeMetres: 4,
              ),
            ),
          ),
          Positioned(
            left: 0,
            top: 0,
            child: _chip(
              '${s?.targets.length ?? 0} TARGET${(s?.targets.length ?? 0) == 1 ? '' : 'S'}',
              status == LinkStatus.live ? Ts.green : Ts.dim,
            ),
          ),
          Positioned(
            right: 0,
            top: 0,
            child: _chip('RANGE 4 m', Ts.dim),
          ),
          if (status == LinkStatus.scanning && s != null)
            Positioned(
              left: 0,
              right: 0,
              bottom: 4,
              child: Center(
                child: Text(
                  'searching radar on GPIO${s.pin} · ${s.baud} baud',
                  style: Ts.body(color: Ts.amber, size: 11),
                ),
              ),
            ),
        ],
      ),
    );
  }

  Widget _chip(String text, Color color) => Container(
        padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 4),
        decoration: BoxDecoration(
          color: Ts.panel.withValues(alpha: 0.72),
          borderRadius: BorderRadius.circular(8),
          border: Border.all(color: color.withValues(alpha: 0.25)),
        ),
        child: Text(text, style: Ts.label(color: color).copyWith(letterSpacing: 1.1)),
      );

  Widget _statsStrip(DeviceState? s) {
    final uptime = s == null ? '—' : _fmtUptime(s.uptimeMs);
    return TsPanel(
      padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 11),
      child: Row(
        children: [
          Expanded(
            child: Readout(
              caption: 'live rate',
              value: s == null ? '—' : '$_fps',
              unit: 'fps',
              size: 18,
            ),
          ),
          _divider(),
          Expanded(
            child: Readout(
              caption: 'frames',
              value: s == null ? '—' : '${s.frames}',
              size: 18,
            ),
          ),
          _divider(),
          Expanded(
            child: Readout(
              caption: 'age',
              value: s == null ? '—' : '${s.ageMs}',
              unit: 'ms',
              size: 18,
              color: (s == null || s.ageMs > 800) ? Ts.amber : Ts.text,
            ),
          ),
          _divider(),
          Expanded(
            child: Readout(caption: 'uptime', value: uptime, size: 18),
          ),
        ],
      ),
    );
  }

  Widget _divider() => Container(
        width: 1,
        height: 26,
        margin: const EdgeInsets.symmetric(horizontal: 6),
        color: Ts.line,
      );

  // -------------------------------------------------------------------- pan

  Widget _panPanel(DeviceState? s) {
    final pan = s?.pan;
    final auto = pan?.auto ?? false;
    final runningDir = _uiPanDir != 0 ? _uiPanDir : (pan?.dir ?? 0);
    final enabled = s != null;

    return TsPanel(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              Text('PAN', style: Ts.label(color: Ts.dim)),
              const SizedBox(width: 8),
              StatePill(
                label: auto ? 'AUTO TRACK' : 'MANUAL',
                color: auto ? Ts.amber : Ts.cyan,
                icon: false,
              ),
              const Spacer(),
              Text(
                pan == null ? '—' : '${pan.sps} steps/s',
                style: Ts.body(color: Ts.dim, size: 11),
              ),
            ],
          ),
          const SizedBox(height: 12),
          Row(
            children: [
              Expanded(
                child: _HoldButton(
                  icon: Icons.chevron_left,
                  label: 'LEFT',
                  active: runningDir < 0,
                  enabled: enabled,
                  onDown: () => _panHold(-1),
                  onUp: _panRelease,
                ),
              ),
              const SizedBox(width: 8),
              _SquareButton(
                label: 'STOP',
                enabled: enabled && runningDir != 0,
                onTap: () => _panCommand('stop'),
              ),
              const SizedBox(width: 8),
              Expanded(
                child: _HoldButton(
                  icon: Icons.chevron_right,
                  label: 'RIGHT',
                  active: runningDir > 0,
                  enabled: enabled,
                  onDown: () => _panHold(1),
                  onUp: _panRelease,
                ),
              ),
            ],
          ),
          const SizedBox(height: 10),
          Row(
            children: [
              Expanded(
                child: Readout(
                  caption: 'position',
                  value: pan == null ? '—' : '${pan.steps}',
                  unit: 'steps',
                  size: 17,
                ),
              ),
              Expanded(
                child: Readout(
                  caption: 'angle',
                  value: pan == null ? '—' : '${pan.deg >= 0 ? '+' : ''}${pan.deg}',
                  unit: '°',
                  size: 17,
                  color: ((pan?.deg ?? 0).abs() > 70) ? Ts.amber : Ts.text,
                ),
              ),
            ],
          ),
          const SizedBox(height: 12),
          Row(
            children: [
              Expanded(
                child: _FlatButton(
                  label: 'AUTO TRACK',
                  icon: Icons.radar,
                  active: auto,
                  enabled: enabled,
                  onTap: () => _panCommand('auto'),
                ),
              ),
              const SizedBox(width: 8),
              Expanded(
                child: _FlatButton(
                  label: 'SET ZERO',
                  icon: Icons.my_location,
                  enabled: enabled,
                  onTap: () => _showZeroConfirm(context),
                ),
              ),
            ],
          ),
        ],
      ),
    );
  }

  Future<void> _showZeroConfirm(BuildContext context) async {
    final ok = await showDialog<bool>(
      context: context,
      builder: (c) => AlertDialog(
        title: Text('Set zero here?', style: Ts.body(size: 16)),
        content: Text(
          'The pan has no home switch, so this becomes 0° and the ±75° soft '
          'limit is measured from it. Stop the head first.',
          style: Ts.body(color: Ts.dim, size: 13),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(c, false),
            child: Text('Cancel', style: Ts.body(color: Ts.dim)),
          ),
          TextButton(
            onPressed: () => Navigator.pop(c, true),
            child: Text('Set zero', style: Ts.body(color: Ts.cyan)),
          ),
        ],
      ),
    );
    if (ok == true) _panCommand('zero');
  }

  // -------------------------------------------------------------------- fan

  Widget _fanPanel(DeviceState? s) {
    final fan = s?.fan;
    final armed = fan?.armed ?? false;
    final running = (fan?.on ?? false) && (fan?.actual ?? 0) > 0;
    final spinningUp = (fan?.on ?? false) && (fan?.actual ?? 0) == 0;
    final pct = _dragPct ?? (fan?.target.toDouble() ?? 25).clamp(0, 100);

    final Color accent = running
        ? Ts.green
        : spinningUp
            ? Ts.amber
            : Ts.cyan;
    final String stateText = !armed
        ? 'ARMING ESC'
        : running
            ? 'RUNNING'
            : spinningUp
                ? 'SPINNING UP'
                : 'OFF';

    return TsPanel(
      accent: running ? Ts.green.withValues(alpha: 0.5) : null,
      borderColor: running ? Ts.green.withValues(alpha: 0.35) : null,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              Text('FAN', style: Ts.label()),
              const SizedBox(width: 8),
              StatePill(
                label: stateText,
                color: armed ? accent : Ts.amber,
                blink: !armed,
                icon: true,
              ),
              const Spacer(),
              Text(
                fan == null ? '— µs' : '${fan.us} µs',
                style: Ts.num(13, color: armed ? accent : Ts.dim),
              ),
            ],
          ),
          const SizedBox(height: 12),
          Row(
            children: [
              Expanded(
                flex: 3,
                child: _BigAction(
                  label: !armed
                      ? 'WAIT FOR ARM'
                      : running || spinningUp
                          ? 'STOP FAN'
                          : 'START FAN',
                  icon: running || spinningUp ? Icons.stop_rounded : Icons.play_arrow_rounded,
                  color: running || spinningUp ? Ts.red : Ts.green,
                  enabled: armed,
                  onTap: () => _toggleFan(pct),
                ),
              ),
              const SizedBox(width: 10),
              Expanded(
                flex: 2,
                child: Readout(
                  caption: 'throttle',
                  value: '${fan?.actual ?? 0}',
                  unit: '%',
                  size: 22,
                  color: running ? Ts.green : Ts.text,
                ),
              ),
            ],
          ),
          const SizedBox(height: 6),
          Slider(
            value: pct.toDouble(),
            max: 100,
            divisions: 100,
            label: '${pct.round()}%',
            onChanged: armed ? _setThrottle : null,
            onChangeEnd: armed ? _commitThrottle : null,
          ),
          Row(
            mainAxisAlignment: MainAxisAlignment.spaceBetween,
            children: [
              Text('0', style: Ts.body(color: Ts.dim, size: 10)),
              Text(
                'target ${fan?.target ?? 0}%  ·  cap 100%',
                style: Ts.body(color: Ts.dim, size: 10),
              ),
              Text('100', style: Ts.body(color: Ts.dim, size: 10)),
            ],
          ),
        ],
      ),
    );
  }

  // ---------------------------------------------------------------- targets

  Widget _targetsPanel(DeviceState s) {
    return TsPanel(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Text('TARGETS', style: Ts.label()),
          const SizedBox(height: 8),
          for (var i = 0; i < s.targets.length; i++) ...[
            if (i > 0) const Divider(height: 14, color: Ts.line, thickness: 1),
            _targetRow(s.targets[i], i),
          ],
        ],
      ),
    );
  }

  Widget _targetRow(RadarTarget t, int i) {
    final color = Ts.targetColors[t.slot % Ts.targetColors.length];
    final bearing = t.bearingDeg;
    final closing = t.speed < 0;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      mainAxisSize: MainAxisSize.min,
      children: [
        Row(
          children: [
            Container(
              width: 9,
              height: 9,
              decoration: BoxDecoration(
                color: color,
                shape: BoxShape.circle,
                boxShadow: [
                  BoxShadow(color: color.withValues(alpha: 0.5), blurRadius: 6),
                ],
              ),
            ),
            const SizedBox(width: 9),
            Text('T${i + 1}', style: Ts.num(14, color: color)),
            const Spacer(),
            _miniNum('${t.distanceM.toStringAsFixed(2)} m', Ts.text),
            const SizedBox(width: 12),
            _miniNum(
              '${bearing >= 0 ? '+' : ''}${bearing.toStringAsFixed(0)}°',
              Ts.dim,
            ),
            const SizedBox(width: 12),
            _miniNum(
              '${t.speedMs.toStringAsFixed(2)} m/s',
              closing ? Ts.green : Ts.dim,
            ),
          ],
        ),
        const SizedBox(height: 3),
        Padding(
          padding: const EdgeInsets.only(left: 18),
          child: Text(
            'x ${t.x} mm   ·   y ${t.y} mm',
            style: Ts.body(color: Ts.dim.withValues(alpha: 0.9), size: 11),
          ),
        ),
      ],
    );
  }

  Widget _miniNum(String s, Color color) => Text(s, style: Ts.num(13, color: color));

  Widget _footer(DeviceState? s) {
    final text = s == null
        ? 'waiting for the board at $kDefaultHost'
        : 'LD2450 · GPIO${s.pin} · ${s.baud} baud · lvl ${s.level}% · '
            'bad ${s.bad} · ${s.mode} ${s.ip}';
    return Text(
      text,
      textAlign: TextAlign.center,
      style: Ts.body(color: Ts.dim.withValues(alpha: 0.85), size: 10),
    );
  }

  String _fmtUptime(int ms) {
    final total = ms ~/ 1000;
    final h = total ~/ 3600;
    final m = (total % 3600) ~/ 60;
    final sec = total % 60;
    if (h > 0) return '$h:${m.toString().padLeft(2, '0')}';
    return '$m:${sec.toString().padLeft(2, '0')}';
  }
}

// ------------------------------------------------------------------ buttons

class _HoldButton extends StatelessWidget {
  const _HoldButton({
    required this.icon,
    required this.label,
    required this.active,
    required this.enabled,
    required this.onDown,
    required this.onUp,
  });

  final IconData icon;
  final String label;
  final bool active;
  final bool enabled;
  final VoidCallback onDown;
  final VoidCallback onUp;

  @override
  Widget build(BuildContext context) {
    final fg = !enabled ? Ts.dim : (active ? Ts.bg : Ts.cyan);
    // Listener, not GestureDetector: a hold-to-run button must start on the
    // very first frame of contact, not after the tap deadline wins the arena.
    return Listener(
      behavior: HitTestBehavior.opaque,
      onPointerDown: enabled ? (_) => onDown() : null,
      onPointerUp: enabled ? (_) => onUp() : null,
      onPointerCancel: enabled ? (_) => onUp() : null,
      child: AnimatedContainer(
        duration: const Duration(milliseconds: 120),
        height: 62,
        decoration: BoxDecoration(
          color: active ? Ts.cyan : Ts.panelHi,
          borderRadius: BorderRadius.circular(14),
          border: Border.all(
            color: active ? Ts.cyan : Ts.cyan.withValues(alpha: enabled ? 0.30 : 0.10),
          ),
        ),
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          children: [
            Icon(icon, size: 26, color: fg),
            Text(label, style: Ts.label(color: fg).copyWith(letterSpacing: 1)),
          ],
        ),
      ),
    );
  }
}

class _SquareButton extends StatelessWidget {
  const _SquareButton({
    required this.label,
    required this.enabled,
    required this.onTap,
  });

  final String label;
  final bool enabled;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      width: 62,
      height: 62,
      child: Material(
        color: Ts.panelHi,
        borderRadius: BorderRadius.circular(14),
        child: InkWell(
          borderRadius: BorderRadius.circular(14),
          onTap: enabled ? onTap : null,
          child: Center(
            child: Text(
              label,
              style: Ts.label(color: enabled ? Ts.red : Ts.dim),
            ),
          ),
        ),
      ),
    );
  }
}

class _FlatButton extends StatelessWidget {
  const _FlatButton({
    required this.label,
    required this.icon,
    required this.enabled,
    required this.onTap,
    this.active = false,
  });

  final String label;
  final IconData icon;
  final bool enabled;
  final bool active;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final color = !enabled ? Ts.dim : (active ? Ts.amber : Ts.text);
    return Opacity(
      opacity: enabled ? 1 : 0.5,
      child: Material(
        color: active ? Ts.amber.withValues(alpha: 0.14) : Ts.panelHi,
        borderRadius: BorderRadius.circular(12),
        child: InkWell(
          borderRadius: BorderRadius.circular(12),
          onTap: enabled ? onTap : null,
          child: Container(
            height: 46,
            alignment: Alignment.center,
            decoration: BoxDecoration(
              borderRadius: BorderRadius.circular(12),
              border: Border.all(
                color: active ? Ts.amber.withValues(alpha: 0.5) : Ts.line,
              ),
            ),
            child: Row(
              mainAxisAlignment: MainAxisAlignment.center,
              children: [
                Icon(icon, size: 15, color: color),
                const SizedBox(width: 6),
                Text(label, style: Ts.label(color: color)),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

class _BigAction extends StatelessWidget {
  const _BigAction({
    required this.label,
    required this.icon,
    required this.color,
    required this.enabled,
    required this.onTap,
  });

  final String label;
  final IconData icon;
  final Color color;
  final bool enabled;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    return Opacity(
      opacity: enabled ? 1 : 0.45,
      child: Material(
        color: color.withValues(alpha: 0.16),
        borderRadius: BorderRadius.circular(14),
        child: InkWell(
          borderRadius: BorderRadius.circular(14),
          onTap: enabled ? onTap : null,
          child: Container(
            height: 58,
            alignment: Alignment.center,
            decoration: BoxDecoration(
              borderRadius: BorderRadius.circular(14),
              border: Border.all(color: color.withValues(alpha: 0.55)),
            ),
            child: Row(
              mainAxisAlignment: MainAxisAlignment.center,
              children: [
                Icon(icon, size: 22, color: color),
                const SizedBox(width: 6),
                Text(label, style: Ts.label(color: color).copyWith(letterSpacing: 1.2)),
              ],
            ),
          ),
        ),
      ),
    );
  }
}
