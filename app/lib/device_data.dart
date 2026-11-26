/// Wire format of the firmware's HTTP API (HANDOFF-CLAUDE.md §5).
///
/// Only the fields the screens actually draw are parsed; anything else the
/// board sends (and it sends a lot at 10 Hz) is ignored rather than decoded
/// into objects nobody reads.
library;

import 'dart:math' as math;

class RadarTarget {
  const RadarTarget({
    required this.slot,
    required this.x,
    required this.y,
    required this.speed,
  });

  /// Index in the board's target array, used for the colour and the trail.
  final int slot;

  /// Millimetres, negative = left of boresight.
  final int x;

  /// Millimetres, forward.
  final int y;

  /// Radial speed in cm/s; negative = closing.
  final int speed;

  double get speedMs => speed / 100;

  /// Metres from the head.
  double get distanceM => math.sqrt(x * x + y * y) / 1000;

  /// Bearing in degrees, 0 = straight ahead, negative = left.
  double get bearingDeg => math.atan2(x, y) * 180 / math.pi;
}

class PanReadout {
  const PanReadout({
    required this.steps,
    required this.deg,
    required this.dir,
    required this.sps,
    required this.auto,
  });

  final int steps;
  final int deg;

  /// -1 left, 0 idle, +1 right.
  final int dir;
  final int sps;
  final bool auto;
}

class FanReadout {
  const FanReadout({
    required this.on,
    required this.target,
    required this.actual,
    required this.us,
    required this.armed,
  });

  final bool on;
  final int target;
  final int actual;
  final int us;
  final bool armed;
}

class DeviceState {
  const DeviceState({
    required this.uptimeMs,
    required this.ageMs,
    required this.frames,
    required this.bad,
    required this.rxBytes,
    required this.level,
    required this.baud,
    required this.pin,
    required this.phase,
    required this.mode,
    required this.ip,
    required this.pan,
    required this.fan,
    required this.targets,
  });

  final int uptimeMs;
  final int ageMs;
  final int frames;
  final int bad;
  final int rxBytes;
  final int level;
  final int baud;
  final int pin;

  /// probe · pin-scan · baud-scan · locked · retry
  final String phase;
  final String mode;
  final String ip;
  final PanReadout pan;
  final FanReadout fan;

  /// Live targets only — stale slots are dropped while parsing.
  final List<RadarTarget> targets;

  bool get locked => phase == 'locked';
  bool get scanning => phase == 'pin-scan' || phase == 'baud-scan' || phase == 'probe';

  /// Link health as the user should read it, not as the radar reports it.
  LinkStatus get link {
    if (scanning) return LinkStatus.scanning;
    if (!locked) return LinkStatus.waiting;
    if (ageMs > 1500) return LinkStatus.lost;
    return LinkStatus.live;
  }

  static DeviceState? tryParse(Object? body) {
    if (body is! Map) return null;
    final pan = body['pan'];
    final fan = body['fan'];
    if (pan is! Map || fan is! Map) return null;

    final raw = body['targets'];
    final targets = <RadarTarget>[];
    if (raw is List) {
      for (var i = 0; i < raw.length; i++) {
        final t = raw[i];
        if (t is! Map) continue;
        if (_int(t['v']) == 0) continue; // stale slot, nothing to draw
        targets.add(RadarTarget(
          slot: i,
          x: _int(t['x']),
          y: _int(t['y']),
          speed: _int(t['s']),
        ));
      }
    }
    targets.sort((a, b) => a.distanceM.compareTo(b.distanceM));

    return DeviceState(
      uptimeMs: _int(body['ms']),
      ageMs: _int(body['age']),
      frames: _int(body['frames']),
      bad: _int(body['bad']),
      rxBytes: _int(body['rx']),
      level: _int(body['lvl']),
      baud: _int(body['baud']),
      pin: _int(body['pin']),
      phase: _str(body['phase'], 'retry'),
      mode: _str(body['mode'], 'AP'),
      ip: _str(body['ip'], ''),
      pan: PanReadout(
        steps: _int(pan['p']),
        deg: _int(pan['g']),
        dir: _int(pan['d']).clamp(-1, 1),
        sps: _int(pan['s']),
        auto: _str(pan['m'], 'manual') == 'auto',
      ),
      fan: FanReadout(
        on: _int(fan['on']) != 0,
        target: _int(fan['t']),
        actual: _int(fan['p']),
        us: _int(fan['us']),
        armed: _int(fan['arm']) != 0,
      ),
      targets: targets,
    );
  }
}

enum LinkStatus { waiting, scanning, live, lost }

int _int(Object? v) {
  if (v is int) return v;
  if (v is num) return v.round();
  return 0;
}

String _str(Object? v, String fallback) => v is String && v.isNotEmpty ? v : fallback;
