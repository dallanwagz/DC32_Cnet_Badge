import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:fony_bitman/protocol.dart';

List<int> hex(String s) {
  final parts = s.trim().split(RegExp(r'\s+'));
  return parts.map((p) => int.parse(p, radix: 16)).toList();
}

String toHex(List<int> bytes) =>
    bytes.map((b) => b.toRadixString(16).toUpperCase().padLeft(2, '0')).join(' ');

const String v1Hex = '01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03';
const String v2InHex = '01 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF';
// SPEC-IDLE Q4 supersedes the P7 encodings: v1 values still decode, and SPEC-V3 VV1 (2026-12-22)
// and SPEC-PADS PV1 (2026-12-22) supersede that: everything encodes as 48-byte v4, or in the version asked for.
const String v3Tail = ' 00 3A 1F FF C8 1F E0 FF 2E 88 FF 9A 2E 00 00 20';
const String defaultMapHex = '01 FF 03 0C 02 0B 05 00 04 00 06 00';
const String v4Tail = '$v3Tail $defaultMapHex';
const String v2OutHex = '04 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 0A 02 FF$v4Tail';
const String w1Hex = '02 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF';
const String w3InHex = '02 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF 09 00 00 00';
const String w3OutHex = '04 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08$v4Tail';
const String vv1Hex = '03 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF$v3Tail';
const String pv1Hex = '04 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF$v4Tail';
const String vv2InHex = '03 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF 09 00 00 00 '
    '05 01 02 03 04 05 06 07 08 09 0A 0B FF 02 F1 FF';
const String vv2Hex = '03 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08 '
    '04 01 02 03 04 05 06 07 08 09 0A 0B FF 01 F0 FF';

void main() {
  group('UUIDs and constants', () {
    test('P1 uuids are lower case and share the base', () {
      expect(badgeServiceUuid, '3be38360-8c57-4f88-8836-1d8f82cade6e');
      expect(statusCharacteristicUuid, '3be38361-8c57-4f88-8836-1d8f82cade6e');
      expect(settingsCharacteristicUuid, '3be38362-8c57-4f88-8836-1d8f82cade6e');
      expect(padsCharacteristicUuid, '3be38363-8c57-4f88-8836-1d8f82cade6e');
      expect(commandCharacteristicUuid, '3be38364-8c57-4f88-8836-1d8f82cade6e');
      expect(badgeAdvertisedName, 'FONY BITMAN');
    });

    test('version and command bytes', () {
      expect(protoVersion, 4);
      expect(protoVersionV3, 3);
      expect(protoVersionV2, 2);
      expect(statusVersion, 2); // SPEC-V3 V7
      expect(protoVersionV1, 1);
      expect(settingsLength, 48);
      expect(settingsLengthV3, 36);
      expect(settingsLengthV2, 20);
      expect(settingsLengthV1, 16);
      expect(statusLength, 10);
      expect(commandResetSettings, 0x01);
      expect(commandForgetAllPhones, 0x02);
    });
  });

  group('SPEC-IDLE Q4 vectors', () {
    test('W2 a 16-byte v1 value decodes to defaults; W1 decodes to defaults', () {
      for (final h in [v1Hex, w1Hex]) {
        final r = BadgeSettings.decode(hex(h));
        expect(r.status, DecodeStatus.ok);
        expect(toHex(r.settings!.encode()), pv1Hex);
      }
    });

    test('W3 clamps the idle fields', () {
      final r = BadgeSettings.decode(hex(w3InHex));
      expect(r.status, DecodeStatus.ok);
      expect(r.settings!.idleAnim, 8);
      expect(r.settings!.idleSpeedX10, 2);
      expect(r.settings!.idleCycleMin, 1);
      expect(r.settings!.idleBrightness, 8);
      expect(toHex(r.settings!.encode()), w3OutHex);
    });

    test('W4 lengths and versions', () {
      final w1 = hex(w1Hex);
      expect(BadgeSettings.decode(w1.sublist(0, 19)).status, DecodeStatus.badLength);
      expect(BadgeSettings.decode([...w1, 0]).status, DecodeStatus.badLength);
      final v1Twenty = [...w1]..[0] = 0x01;
      expect(BadgeSettings.decode(v1Twenty).status, DecodeStatus.badVersion);
      final v2Sixteen = hex(v1Hex)..[0] = 0x02;
      expect(BadgeSettings.decode(v2Sixteen).status, DecodeStatus.badVersion);
    });
  });

  group('SPEC-PADS vectors', () {
    List<int> map(String s) => hex(s);
    const input = '04 00 63 10 0D 07 05 01 00 00 FF 63';
    const base = '02 FF 0F 09 10 0F 01 06 07 08 0B 0E';
    const corrected = '01 FF 03 10 0D 00 05 00 00 00 06 00';

    test('PV1 every version of the defaults', () {
      for (final h in <String>[pv1Hex, vv1Hex, w1Hex, v1Hex]) {
        expect(toHex(BadgeSettings.decode(hex(h)).settings!.encode()), pv1Hex);
      }
    });

    test('PV3 what the badge corrects', () {
      expect(toHex(correctPadMap(map(input), defaultPadMap)), corrected);
      expect(toHex(correctPadMap(map(input), map(base))), '02 FF 0F 10 0D 00 05 00 00 00 0B 0E');
      expect(toHex(correctPadMap(map(base), defaultPadMap)), base);
    });

    test('PV5, PA32 a map is kept byte by byte, also actions this app does not know', () {
      for (final m in <String>[corrected, input]) {
        final bytes = '04 ${pv1Hex.substring(3, pv1Hex.length - defaultMapHex.length)}$m';
        final s = BadgeSettings.decode(hex(bytes)).settings!;
        expect(toHex(s.padMap), m);
        expect(toHex(s.copy().encode()), bytes);
        expect(toHex(s.encode(3)), vv1Hex);
      }
    });

    test('PV6 PLAYER', () {
      const pv6 = '01 FF 07 00 00 00 00 00 00 02 05';
      final p = PlayerState.decode(hex(pv6))!;
      expect((p.hasPadMap, p.lightsOff, p.switchedOff, p.padChanges), (true, false, true, 5));
      expect(toHex(p.encode()), pv6);
      final old = PlayerState.decode(hex(pv6).sublist(0, 9))!;
      expect((old.switchedOff, old.padChanges), (false, 0));
      expect(PlayerState.decode(hex('01 FF 03 00 00 00 00 00 00 00'))!.hasPadMap, isFalse);
    });

    test('PM4 choosing a tap that repeats takes the hold away; other pads stay', () {
      final s = BadgeSettings()..setPad(1, tap: PadAction.brighter);
      expect(toHex(s.padMap), '01 FF 0D 00 02 0B 05 00 04 00 06 00');
      s
        ..setPad(1, tap: PadAction.sleepTimer)
        ..setPad(1, hold: PadAction.volumeUp)
        ..setPad(0, tap: PadAction.lights);
      expect(toHex(s.padMap), '0F FF 10 04 02 0B 05 00 04 00 06 00');
      expect(toHex(defaultPadMap), defaultMapHex);
    });
  });

  group('SPEC-V3 vectors', () {
    test('VV1, VV2: defaults, clamping, every field', () {
      expect(toHex(BadgeSettings.decode(hex(vv1Hex)).settings!.encode(3)), vv1Hex);
      final s = BadgeSettings.decode(hex(vv2InHex)).settings!;
      expect(toHex(s.encode(3)), vv2Hex);
      expect(s.activePalette, [0x010203, 0x040506, 0x070809, 0x0A0BFF]);
      expect([s.beatFlash, s.dimAfterMin, s.dimLevel], [true, 240, 255]);
      expect(toHex(s.copy().encode(3)), vv2Hex);
    });

    test('VV3 lengths and versions', () {
      for (final n in [0, 15, 17, 19, 21, 35, 37, 47, 49]) {
        expect(BadgeSettings.decode(List.filled(n, 3)).status, DecodeStatus.badLength, reason: '$n');
      }
      for (final (n, version) in [(16, 1), (20, 2), (36, 3), (48, 4)]) {
        for (var v = 0; v < 6; v++) {
          expect(BadgeSettings.decode([v, ...List.filled(n - 1, 0)]).isOk, v == version, reason: '$n bytes, v$v');
        }
      }
    });

    test('VV5 and V4: written back in the version it was read in', () {
      final s = BadgeSettings.decode(hex(vv2Hex)).settings!;
      expect(toHex(s.encode(2)), '02 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08');
      expect(toHex(s.encode(1)), '01 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14');
    });

    test('VV6 capability bits', () {
      final p = PlayerState.decode(hex('01 FF 00 00 00 00 00 00 00'))!;
      expect(p.capabilities, 0xFF);
      expect([p.hasPalette, p.hasBeatFlash, p.hasIdleDim], [true, true, true]);
      final old = PlayerState.decode(hex('01 1F 00 00 00 00 00 00 00'))!;
      expect([old.hasSleepTimer, old.hasPalette, old.hasBeatFlash, old.hasIdleDim], [true, false, false, false]);
    });

    test('VV8 lights resting; older firmware does not say', () {
      const vv8 = '01 FF 00 00 00 00 00 00 00 01';
      expect(PlayerState.decode(hex(vv8))!.lightsOff, isTrue);
      expect(toHex(const PlayerState(capabilities: 0xFF, lightsOff: true).encode()), '$vv8 00');
      expect(PlayerState.decode(hex(vv8).sublist(0, 9))!.lightsOff, isFalse);
      expect(PlayerState.decode([...hex(vv8).sublist(0, 9), 0xFE])!.lightsOff, isFalse);
    });

    test('VA4 choosing stops leaves the others alone', () {
      final s = BadgeSettings()..activePalette = [1, 2];
      expect(s.palette, [1, 2, 0xFF2E88, 0xFF9A2E]);
      expect((s..activePalette = []).palette, [1, 2, 0xFF2E88, 0xFF9A2E]);
      expect(s.paletteStops, 0);
    });
  });

  group('P7 vectors', () {
    test('PV1 encode(defaults) (SPEC-PADS, replaces VV1)', () {
      expect(toHex(BadgeSettings.defaults().encode()), pv1Hex);
    });

    test('V2 decode clamps, and re-encode matches', () {
      final result = BadgeSettings.decode(hex(v2InHex));
      expect(result.status, DecodeStatus.ok);
      final s = result.settings!;
      expect(s.mode, 0); // 7 -> 0
      expect(s.brightness, 8); // 0 -> min
      expect(s.fallPxPerS, 100);
      expect(s.peakHold10ms, 200);
      expect(s.cometPxPerS, 60);
      expect(s.beatRatioX10, 40);
      expect(s.classicColor100ms, 100);
      expect(s.volStep, 32);
      expect(s.touchThreshold, [5, 120, 5, 120, 120, 5]);
      expect(s.touchHysteresis, 20);
      expect(toHex(s.encode()), v2OutHex);
    });

    test('V3 bad lengths and bad version', () {
      final fifteen = hex(v1Hex).sublist(0, 15);
      expect(BadgeSettings.decode(fifteen).status, DecodeStatus.badLength);
      final seventeen = [...hex(v1Hex), 0x00];
      expect(BadgeSettings.decode(seventeen).status, DecodeStatus.badLength);
      final badVersion = hex(v1Hex);
      badVersion[0] = 0x02; // 16 bytes with version 2 (SPEC-IDLE W4)
      expect(BadgeSettings.decode(badVersion).status, DecodeStatus.badVersion);
      expect(BadgeSettings.decode(<int>[]).status, DecodeStatus.badLength);
      expect(BadgeSettings.decode(fifteen).settings, isNull);
      expect(BadgeSettings.decode(badVersion).settings, isNull);
    });

    test('V4 encodePads (decode of the given bytes)', () {
      const v4Hex = '3D 00 4B 00 39 00 E8 03 FF FF 00 00 21';
      final pads = PadReadings.decode(hex(v4Hex));
      expect(pads, isNotNull);
      expect(pads!.raw, [61, 75, 57, 1000, 65535, 0]);
      expect(pads.mask, 0x21);
      expect(pads.pressed, [true, false, false, false, false, true]);
    });

    test('W5 status (SPEC-IDLE Q4, replaces V5)', () {
      expect(BadgeStatus.decode(hex('01 02 01 00 01 7F 3C 04')), isNull); // 8 bytes is v1
      const w5Hex = '02 02 01 00 01 7F 3C 04 08 05';
      final status = BadgeStatus.decode(hex(w5Hex));
      expect(status, isNotNull);
      expect(status!.protoVersionValue, 2);
      expect(status.idleAnimations, 8);
      expect(status.idleAnim, 5);
      expect(status.mode, 2);
      expect(status.a2dpConnected, isTrue);
      expect(status.playing, isFalse);
      expect(status.muted, isTrue);
      expect(status.volume, 127);
      expect(status.pairingSecondsLeft, 60);
      expect(status.modes, 4); // a badge from before the band modes
    });

    test('X1 status with seven modes (SPEC.md, band modes)', () {
      final status = BadgeStatus.decode(hex('02 02 01 00 01 7F 3C 07 08 05'));
      expect(status!.mode, 2);
      expect(status.modes, modeCount);
      expect(modeCount, 7);
    });

    test('V6 decode(V1) = defaults, and round trip of many settings', () {
      final result = BadgeSettings.decode(hex(v1Hex));
      expect(result.status, DecodeStatus.ok);
      expect(toHex(result.settings!.encode()), pv1Hex); // v1 input -> idle, v3 and v4 defaults

      // Pseudo-random in-limit settings round trip exactly.
      var seed = 12345;
      int next(int min, int max) {
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF;
        return min + (seed % (max - min + 1));
      }

      for (var n = 0; n < 500; n++) {
        final s = BadgeSettings(
          mode: next(0, 6),
          brightness: next(8, 255),
          fallPxPerS: next(5, 100),
          peakHold10ms: next(0, 200),
          cometPxPerS: next(5, 60),
          beatRatioX10: next(11, 40),
          classicColor100ms: next(3, 100),
          volStep: next(1, 32),
          touchThreshold: [for (var i = 0; i < 6; i++) next(5, 120)],
          touchHysteresis: next(1, 20),
          idleAnim: next(0, 8),
          idleSpeedX10: next(2, 40),
          idleCycleMin: next(1, 60),
          idleBrightness: next(8, 255),
          paletteStops: next(0, 4),
          palette: [for (var i = 0; i < 4; i++) next(0, 0xFFFFFF)],
          beatFlash: next(0, 1) == 1,
          dimAfterMin: next(0, 240),
          dimLevel: next(0, 255),
        );
        final encoded = s.encode();
        expect(encoded.length, 48);
        final decoded = BadgeSettings.decode(encoded);
        expect(decoded.status, DecodeStatus.ok);
        final d = decoded.settings!;
        expect(d.mode, s.mode);
        expect(d.brightness, s.brightness);
        expect(d.fallPxPerS, s.fallPxPerS);
        expect(d.peakHold10ms, s.peakHold10ms);
        expect(d.cometPxPerS, s.cometPxPerS);
        expect(d.beatRatioX10, s.beatRatioX10);
        expect(d.classicColor100ms, s.classicColor100ms);
        expect(d.volStep, s.volStep);
        expect(d.touchThreshold, s.touchThreshold);
        expect(d.touchHysteresis, s.touchHysteresis);
        expect(toHex(d.encode()), toHex(encoded));
      }
    });
  });

  group('P4 clamping', () {
    // Base bytes: defaults.
    Uint8List baseBytes() => Uint8List.fromList(BadgeSettings.defaults().encode());

    void checkByte(int index, int written, int expected) {
      final b = baseBytes();
      b[index] = written & 0xFF;
      final result = BadgeSettings.decode(b);
      expect(result.status, DecodeStatus.ok);
      final s = result.settings!;
      final actual = <int>[
        s.brightness,
        s.fallPxPerS,
        s.peakHold10ms,
        s.cometPxPerS,
        s.beatRatioX10,
        s.classicColor100ms,
        s.volStep,
        s.touchHysteresis,
      ];
      int value;
      switch (index) {
        case 1:
          value = s.mode;
        case 2:
          value = actual[0];
        case 3:
          value = actual[1];
        case 4:
          value = actual[2];
        case 5:
          value = actual[3];
        case 6:
          value = actual[4];
        case 7:
          value = actual[5];
        case 8:
          value = actual[6];
        case 15:
          value = actual[7];
        default:
          value = s.touchThreshold[index - 9];
      }
      expect(value, expected);
    }

    void checkField(int index, int min, int max) {
      if (min - 1 >= 0) checkByte(index, min - 1, min);
      checkByte(index, min, min);
      checkByte(index, max, max);
      if (max + 1 <= 255) checkByte(index, max + 1, max);
    }

    test('mode: 0..6, out of range -> 0', () {
      checkByte(1, 0, 0);
      checkByte(1, 3, 3);
      checkByte(1, 6, 6); // X2
      checkByte(1, 7, 0);
      checkByte(1, 255, 0);
    });

    test('brightness 8..255', () {
      checkField(2, 8, 255);
      checkByte(2, 7, 8);
      checkByte(2, 0, 8);
    });

    test('fallPxPerS 5..100', () => checkField(3, 5, 100));
    test('peakHold10ms 0..200', () => checkField(4, 0, 200));
    test('cometPxPerS 5..60', () => checkField(5, 5, 60));
    test('beatRatioX10 11..40', () => checkField(6, 11, 40));
    test('classicColor100ms 3..100', () => checkField(7, 3, 100));
    test('volStep 1..32', () => checkField(8, 1, 32));
    test('touchHysteresis 1..20', () => checkField(15, 1, 20));

    test('touchThreshold[0..5] 5..120', () {
      for (var i = 0; i < 6; i++) {
        checkField(9 + i, 5, 120);
      }
    });

    test('encode clamps out-of-range values too', () {
      final s = BadgeSettings.defaults()
        ..mode = 9
        ..brightness = 0
        ..fallPxPerS = 999
        ..peakHold10ms = -5
        ..cometPxPerS = 1
        ..beatRatioX10 = 41
        ..classicColor100ms = 2
        ..volStep = 33
        ..touchThreshold = [0, 4, 5, 121, 1000, 120]
        ..touchHysteresis = 0;
      final b = s.encode();
      expect(b[0], 4); // SPEC-PADS PS1
      expect(b[1], 0);
      expect(b[2], 8);
      expect(b[3], 100);
      expect(b[4], 0);
      expect(b[5], 5);
      expect(b[6], 40);
      expect(b[7], 3);
      expect(b[8], 32);
      expect([b[9], b[10], b[11], b[12], b[13], b[14]], [5, 5, 5, 120, 120, 120]);
      expect(b[15], 1);
    });
  });

  group('limits table', () {
    test('matches P4', () {
      expect(SettingsLimits.mode.min, 0);
      expect(SettingsLimits.mode.max, 6);
      expect(SettingsLimits.mode.defaultValue, 0);

      expect(SettingsLimits.brightness.min, 8);
      expect(SettingsLimits.brightness.max, 255);
      expect(SettingsLimits.brightness.defaultValue, 255);

      expect(SettingsLimits.fallPxPerS.min, 5);
      expect(SettingsLimits.fallPxPerS.max, 100);
      expect(SettingsLimits.fallPxPerS.defaultValue, 25);

      expect(SettingsLimits.peakHold10ms.min, 0);
      expect(SettingsLimits.peakHold10ms.max, 200);
      expect(SettingsLimits.peakHold10ms.defaultValue, 60);

      expect(SettingsLimits.cometPxPerS.min, 5);
      expect(SettingsLimits.cometPxPerS.max, 60);
      expect(SettingsLimits.cometPxPerS.defaultValue, 20);

      expect(SettingsLimits.beatRatioX10.min, 11);
      expect(SettingsLimits.beatRatioX10.max, 40);
      expect(SettingsLimits.beatRatioX10.defaultValue, 15);

      expect(SettingsLimits.classicColor100ms.min, 3);
      expect(SettingsLimits.classicColor100ms.max, 100);
      expect(SettingsLimits.classicColor100ms.defaultValue, 15);

      expect(SettingsLimits.volStep.min, 1);
      expect(SettingsLimits.volStep.max, 32);
      expect(SettingsLimits.volStep.defaultValue, 10);

      expect(SettingsLimits.touchThreshold.min, 5);
      expect(SettingsLimits.touchThreshold.max, 120);
      expect(SettingsLimits.touchThreshold.defaultValue, 20);

      expect(SettingsLimits.touchHysteresis.min, 1);
      expect(SettingsLimits.touchHysteresis.max, 20);
      expect(SettingsLimits.touchHysteresis.defaultValue, 3);
    });

    test('every field has a label and is listed in all', () {
      expect(SettingsLimits.all.length, 18); // + 4 idle fields (SPEC-IDLE Q1), + 4 of SPEC-V3 V1
      for (final entry in SettingsLimits.all.entries) {
        expect(entry.value.label, isNotEmpty, reason: entry.key);
        expect(entry.value.min, lessThanOrEqualTo(entry.value.max));
        expect(entry.value.defaultValue,
            inInclusiveRange(entry.value.min, entry.value.max),
            reason: entry.key);
      }
    });
  });

  group('status and pads length checks', () {
    test('BadgeStatus.decode rejects wrong lengths', () {
      expect(BadgeStatus.decode(<int>[]), isNull);
      expect(BadgeStatus.decode(List<int>.filled(7, 0)), isNull);
      expect(BadgeStatus.decode(List<int>.filled(9, 0)), isNull);
      expect(BadgeStatus.decode(List<int>.filled(8, 0)), isNull); // v1 length (SPEC-IDLE Q2)
      expect(BadgeStatus.decode(List<int>.filled(11, 0)), isNull);
      expect(BadgeStatus.decode(List<int>.filled(10, 0)), isNotNull);
    });

    test('PadReadings.decode rejects wrong lengths', () {
      expect(PadReadings.decode(<int>[]), isNull);
      expect(PadReadings.decode(List<int>.filled(12, 0)), isNull);
      expect(PadReadings.decode(List<int>.filled(14, 0)), isNull);
      expect(PadReadings.decode(List<int>.filled(13, 0)), isNotNull);
    });

    test('PadReadings decode handles little-endian uint16 and mask bits', () {
      final bytes = [0x34, 0x12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x3F];
      final pads = PadReadings.decode(bytes)!;
      expect(pads.raw, [0x1234, 0, 0, 0, 0, 0]);
      expect(pads.pressed, [true, true, true, true, true, true]);
      final none = PadReadings.decode([...bytes.sublist(0, 12), 0x00])!;
      expect(none.pressed, [false, false, false, false, false, false]);
    });
  });
}
