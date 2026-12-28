/// What the app keeps on the phone (SPEC-APP S1, S3).
library;

import 'dart:convert';

import 'package:shared_preferences/shared_preferences.dart';

import '../protocol.dart';
import 'presets.dart';

class RememberedBadge {
  const RememberedBadge(this.id, this.name);

  final String id;
  final String name;
}

/// Storage of small strings, so tests need no platform.
abstract interface class KeyValueStore {
  Future<String?> read(String key);

  /// Null removes the key.
  Future<void> write(String key, String? value);
}

class PrefsStore implements KeyValueStore {
  final SharedPreferencesAsync _prefs = SharedPreferencesAsync();

  @override
  Future<String?> read(String key) => _prefs.getString(key);

  @override
  Future<void> write(String key, String? value) =>
      value == null ? _prefs.remove(key) : _prefs.setString(key, value);
}

class MemoryStore implements KeyValueStore {
  MemoryStore([Map<String, String>? values]) : values = values ?? <String, String>{};

  final Map<String, String> values;

  @override
  Future<String?> read(String key) async => values[key];

  @override
  Future<void> write(String key, String? value) async {
    if (value == null) {
      values.remove(key);
    } else {
      values[key] = value;
    }
  }
}

/// Typed access. Anything unreadable counts as absent; a failed write only loses convenience, so it is ignored.
class AppStore {
  const AppStore(this._store);

  final KeyValueStore _store;

  static const String badgeKey = 'badge', settingsKey = 'settings', presetsKey = 'presets', paletteKey = 'palette', soundKey = 'sound';

  Future<T?> _load<T>(String key, T? Function(Object? json) parse) async {
    try {
      final text = await _store.read(key);
      return text == null ? null : parse(jsonDecode(text));
    } catch (_) {
      return null;
    }
  }

  Future<void> _save(String key, Object? json) async {
    try {
      await _store.write(key, json == null ? null : jsonEncode(json));
    } catch (_) {}
  }

  Future<RememberedBadge?> loadBadge() => _load(badgeKey, (j) {
        final map = j as Map;
        return RememberedBadge(map['id'] as String, map['name'] as String);
      });

  Future<void> saveBadge(RememberedBadge? b) =>
      _save(badgeKey, b == null ? null : <String, String>{'id': b.id, 'name': b.name});

  Future<BadgeSettings?> loadSettings() =>
      _load(settingsKey, (j) => BadgeSettings.decode((j as List).cast<int>().toList()).settings);

  Future<void> saveSettings(BadgeSettings? s) => _save(settingsKey, s?.encode().toList());

  /// The person's own palette (SPEC-V3 A33); empty when there is none.
  Future<List<int>> loadPalette() async =>
      await _load(paletteKey, (j) {
        final stops = (j as List).cast<int>().toList();
        return stops.length > maxPaletteStops ? null : stops;
      }) ??
      <int>[];

  Future<void> savePalette(List<int> stops) => _save(paletteKey, stops);

  /// Audio was seen, or its first-run step was skipped (AC6).
  Future<bool> loadSoundKnown() async => await _load(soundKey, (j) => j == true) ?? false;

  Future<void> saveSoundKnown() => _save(soundKey, true);

  Future<List<LightingPreset>> loadPresets() async =>
      await _load(presetsKey, (j) => <LightingPreset>[
            for (final item in j as List) ?LightingPreset.fromJson(item),
          ]) ??
      <LightingPreset>[];

  Future<void> savePresets(List<LightingPreset> p) =>
      _save(presetsKey, <Object>[for (final x in p) x.toJson()]);
}
