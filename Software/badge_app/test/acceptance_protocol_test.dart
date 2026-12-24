// Director-written acceptance test: the P7 vectors of SPEC-BLE.md, byte for byte.
// SPEC-IDLE Q4 supersedes the P7 encodings (protocol v2): V1/V2 stay valid decode inputs, their re-encodings
// are the longer value of the current protocol, and STATUS is 10 bytes (W5).
// SPEC-V3 (2026-12-22): that is now the 36-byte v3 value (byte 0 = 03, V1's defaults appended).
import 'package:flutter_test/flutter_test.dart';
import 'package:fony_bitman/protocol.dart';

List<int> hex(String s) => s.split(' ').map((h) => int.parse(h, radix: 16)).toList();

void main() {
  test('P1 UUIDs', () {
    expect(badgeServiceUuid, '3be38360-8c57-4f88-8836-1d8f82cade6e');
    expect(statusCharacteristicUuid, '3be38361-8c57-4f88-8836-1d8f82cade6e');
    expect(settingsCharacteristicUuid, '3be38362-8c57-4f88-8836-1d8f82cade6e');
    expect(padsCharacteristicUuid, '3be38363-8c57-4f88-8836-1d8f82cade6e');
    expect(commandCharacteristicUuid, '3be38364-8c57-4f88-8836-1d8f82cade6e');
    expect(commandResetSettings, 1);
    expect(commandForgetAllPhones, 2);
  });
  test('V1 encode(defaults)', () {
    expect(BadgeSettings.defaults().encode().toList(),
        hex('04 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF 00 3A 1F FF C8 1F E0 FF 2E 88 FF 9A 2E 00 00 20'
            ' 01 FF 03 0C 02 0B 05 00 04 00 06 00')); // SPEC-PADS PV1
  });
  test('V2 decode clamps, re-encode', () {
    final r = BadgeSettings.decode(hex('01 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF'));
    expect(r.isOk, isTrue);
    expect(r.settings!.encode().toList(),
        hex('04 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 0A 02 FF 00 3A 1F FF C8 1F E0 FF 2E 88 FF 9A 2E 00 00 20'
            ' 01 FF 03 0C 02 0B 05 00 04 00 06 00'));
  });
  test('V3 errors', () {
    final v1 = hex('01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03');
    expect(BadgeSettings.decode(v1.sublist(0, 15)).status, DecodeStatus.badLength);
    expect(BadgeSettings.decode([...v1, 0]).status, DecodeStatus.badLength);
    expect(BadgeSettings.decode(<int>[]).status, DecodeStatus.badLength);
    expect(BadgeSettings.decode([2, ...v1.sublist(1)]).status, DecodeStatus.badVersion);
  });
  test('V4 pads decode', () {
    final p = PadReadings.decode(hex('3D 00 4B 00 39 00 E8 03 FF FF 00 00 21'))!;
    expect(p.raw, [61, 75, 57, 1000, 65535, 0]);
    expect(p.pressed, [true, false, false, false, false, true]);
    expect(PadReadings.decode(hex('3D 00')), isNull);
  });
  test('V5 status decode', () {
    final s = BadgeStatus.decode(hex('02 02 01 00 01 7F 3C 04 08 05'))!; // W5
    expect([s.mode, s.a2dpConnected, s.playing, s.muted, s.volume, s.pairingSecondsLeft, s.modes, s.idleAnimations,
        s.idleAnim], [2, true, false, true, 127, 60, 4, 8, 5]);
    expect(BadgeStatus.decode(hex('01 02 01')), isNull);
  });
  test('V6 decode(V1) == defaults and round trip', () {
    final d = BadgeSettings.decode(hex('01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03')).settings!;
    expect(d.encode().toList(), BadgeSettings.defaults().encode().toList());
    for (var m = 0; m < 7; m++) {
      for (final b in [8, 100, 255]) {
        final s = BadgeSettings.defaults()..mode = m..brightness = b..touchThreshold = [5, 6, 7, 118, 119, 120];
        expect(BadgeSettings.decode(s.encode()).settings!.encode().toList(), s.encode().toList());
      }
    }
  });
}
