import 'dart:convert';

import 'package:http/http.dart' as http;

import 'device_data.dart';

/// Compile-time overridable address of the board.
///
/// Default is the board's own access point. In station mode point the app at
/// whatever IP `[wifi] STA ... ip=` printed on the serial console:
///
///   flutter run --dart-define=TS_HOST=192.168.1.42
const String kDefaultHost = String.fromEnvironment(
  'TS_HOST',
  defaultValue: '192.168.4.1',
);

abstract class DeviceApi {
  Future<DeviceState> state();
  Future<void> pan(String cmd, {int? sps});
  Future<void> fan(String cmd, {int? pct});
}

/// Talks to the ESP32 directly. One request per poll, no retries, no
/// background work: on a phone the only thing worth fetching is `/api`.
class HttpDeviceApi implements DeviceApi {
  HttpDeviceApi({String host = kDefaultHost, http.Client? client})
      : _base = Uri.parse('http://$host'),
        _client = client ?? http.Client();

  final Uri _base;
  final http.Client _client;

  static const _timeout = Duration(milliseconds: 1200);

  @override
  Future<DeviceState> state() async {
    final res = await _client
        .get(_base.resolve('/api'), headers: const {'Accept': 'application/json'})
        .timeout(_timeout);
    if (res.statusCode != 200) {
      throw http.ClientException('HTTP ${res.statusCode}');
    }
    final parsed = DeviceState.tryParse(jsonDecode(res.body));
    if (parsed == null) throw const FormatException('unexpected payload');
    return parsed;
  }

  @override
  Future<void> pan(String cmd, {int? sps}) async {
    final uri = _base.resolve('/api/pan').replace(queryParameters: {
      'cmd': cmd,
      if (sps != null) 'sps': '$sps',
    });
    await _client.get(uri).timeout(_timeout);
  }

  @override
  Future<void> fan(String cmd, {int? pct}) async {
    final uri = _base.resolve('/api/fan').replace(queryParameters: {
      'cmd': cmd,
      if (pct != null) 'pct': '$pct',
    });
    await _client.get(uri).timeout(_timeout);
  }

  void dispose() => _client.close();
}
