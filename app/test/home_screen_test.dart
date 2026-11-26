import 'package:material_ui/material_ui.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:targetsweep_app/device_api.dart';
import 'package:targetsweep_app/device_data.dart';
import 'package:targetsweep_app/main.dart';

class FakeApi implements DeviceApi {
  FakeApi(this.stateValue);

  DeviceState stateValue;
  final List<String> panCalls = [];
  final List<String> fanCalls = [];

  @override
  Future<DeviceState> state() async => stateValue;

  @override
  Future<void> pan(String cmd, {int? sps}) async => panCalls.add(cmd);

  @override
  Future<void> fan(String cmd, {int? pct}) async => fanCalls.add('$cmd:$pct');
}

DeviceState sample({
  int count = 1,
  bool fanOn = false,
  bool armed = true,
  int actual = 0,
}) {
  return DeviceState(
    uptimeMs: 120000,
    ageMs: 40,
    frames: 4000,
    bad: 0,
    rxBytes: 128000,
    level: 98,
    baud: 256000,
    pin: 16,
    phase: 'locked',
    mode: 'AP',
    ip: '192.168.4.1',
    pan: const PanReadout(steps: 240, deg: 13, dir: 0, sps: 480, auto: true),
    fan: FanReadout(on: fanOn, target: 25, actual: actual, us: 1250, armed: armed),
    targets: count == 0
        ? const []
        : const [
            RadarTarget(slot: 0, x: -430, y: 1900, speed: 42),
            RadarTarget(slot: 1, x: 120, y: 2600, speed: 0),
          ].take(count).toList(),
  );
}

void main() {
  testWidgets('renders live state and both targets', (tester) async {
    tester.view.physicalSize = const Size(390 * 3, 844 * 3);
    tester.view.devicePixelRatio = 3;
    addTearDown(tester.view.reset);

    final api = FakeApi(sample(count: 2));
    await tester.pumpWidget(TargetSweepApp(api: api));
    await tester.pump(const Duration(milliseconds: 210));

    expect(find.text('LIVE'), findsOneWidget);
    expect(tester.takeException(), isNull);
    expect(find.text('T1'), findsOneWidget);
    expect(find.text('T2'), findsOneWidget);
    expect(find.text('AUTO TRACK'), findsWidgets);
  });

  testWidgets('fan start sends an on command with the slider throttle',
      (tester) async {
    tester.view.physicalSize = const Size(390 * 3, 844 * 3);
    tester.view.devicePixelRatio = 3;
    addTearDown(tester.view.reset);

    final api = FakeApi(sample(fanOn: false));
    await tester.pumpWidget(TargetSweepApp(api: api));
    await tester.pump(const Duration(milliseconds: 210));

    await tester.tap(find.text('START FAN'));
    await tester.pump(const Duration(milliseconds: 60));

    expect(api.fanCalls.first, 'on:25');
  });

  testWidgets('fan panel never claims to run when it is off', (tester) async {
    tester.view.physicalSize = const Size(390 * 3, 844 * 3);
    tester.view.devicePixelRatio = 3;
    addTearDown(tester.view.reset);

    final api = FakeApi(sample(fanOn: true, actual: 0));
    await tester.pumpWidget(TargetSweepApp(api: api));
    await tester.pump(const Duration(milliseconds: 210));

    expect(find.text('SPINNING UP'), findsOneWidget);
    expect(find.text('RUNNING'), findsNothing);
  });

  testWidgets('pan hold switches to manual and stops on release',
      (tester) async {
    tester.view.physicalSize = const Size(390 * 3, 844 * 3);
    tester.view.devicePixelRatio = 3;
    addTearDown(tester.view.reset);

    final api = FakeApi(sample());
    await tester.pumpWidget(TargetSweepApp(api: api));
    await tester.pump(const Duration(milliseconds: 210));

    final left = find.text('LEFT');
    final gesture = await tester.startGesture(tester.getCenter(left));
    await tester.pump(const Duration(milliseconds: 60));
    expect(api.panCalls, contains('left'));

    await gesture.up();
    await tester.pump(const Duration(milliseconds: 60));
    expect(api.panCalls.last, 'stop');
  });
}
