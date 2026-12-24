// SPEC-V3 in the app: palette lookups and previews (H2..H10), palettes and presets (A31..A38), older badges (V4).
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/app/palettes.dart';
import 'package:fony_bitman/app/presets.dart';
import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/ui/components.dart';
import 'package:fony_bitman/ui/led_frame.dart';
import 'package:fony_bitman/ui/led_preview.dart';
import 'package:fony_bitman/ui/sliders.dart';

import 'support.dart';

const List<int> _rbw = <int>[0xFF0000, 0x0000FF, 0xFFFFFF];

List<MeterFrame> _play(BadgeSettings s, PreviewKind kind, [int ms = 6000]) {
  final p = PreviewLedSource(settings: s, kind: kind);
  return <MeterFrame>[for (var t = 0; t <= ms; t += 20) p.frameAt(t)];
}

FakeBadgeLink _badge() => FakeBadgeLink(badges: const <FoundBadge>[badgeA], status: status());

/// Protocol v2 and no v3 features.
FakeBadgeLink _olderBadge() => _badge()
  ..settingsVersion = protoVersionV2
  ..playerState = const PlayerState(capabilities: 0x1F);

bool _selected(WidgetTester tester, String key) => tester.widget<PaletteSwatch>(find.byKey(Key(key))).selected;

void main() {
  test('VV7 lookups', () {
    expect(<int>[for (final p in <int>[0, 64, 128, 255]) paletteLine(_rbw, p)],
        <int>[0xFF0000, 0x7F0080, 0x0000FD, 0x555555]);
    expect(<int>[for (final p in <int>[0, 64, 128, 255]) paletteLoop(_rbw, p)],
        <int>[0xFF0000, 0x3F00BF, 0x3F3F7F, 0xFB0101]);
    for (var p = 0; p < 256; p++) {
      expect(paletteLine(const <int>[0x0A141E], p), 0x0A141E);
      expect(paletteLoop(const <int>[0x0A141E], p), 0x0A141E);
    }
  });

  group('preview', () {
    final looks = <(String, PreviewKind, BadgeSettings Function())>[
      for (var m = 0; m < modeCount; m++) ('mode $m', PreviewKind.music, () => BadgeSettings(mode: m)),
      for (var a = 0; a < idleCycleAll; a++) ('idle $a', PreviewKind.idle, () => BadgeSettings(idleAnim: a)),
    ];
    for (final (name, kind, make) in looks) {
      test('$name takes its colors from the palette (H4), within the power cap', () {
        final plain = _play(make(), kind);
        final red = _play(make()..activePalette = <int>[0xFF0000], kind);
        // One red stop: nothing green or blue is left but the highlights of H5
        final highlights = kind == PreviewKind.music && <int>[0, 4, 6].contains(make().mode);
        if (!highlights) expect(red.every((f) => f.pixels.every((c) => c & 0xFFFF == 0)), isTrue);
        expect(red, isNot(plain));
        for (var n = 1; n <= 4; n++) {
          final s = make()
            ..activePalette = <int>[0xFFFFFF, 0xFF00FF, 0xFFFFFF, 0x80FFFF].sublist(0, n)
            ..beatFlash = true;
          for (final f in _play(s, kind)) {
            expect(f.pixels.every((c) => MeterFrame.r(c) + MeterFrame.g(c) + MeterFrame.b(c) <= 255), isTrue);
          }
        }
      });

      test('$name: Beat flash only where H10 says', () {
        final off = _play(make(), kind), on = _play(make()..beatFlash = true, kind);
        final changed = <int>{
          for (var i = 0; i < on.length; i++)
            for (var px = 0; px < ledCount; px++)
              if (on[i].pixels[px] != off[i].pixels[px]) px,
        };
        // Pixel 0 is the top one
        expect(changed, switch ((kind, make().mode)) {
          (PreviewKind.idle, _) || (_, 3) || (_, 5) => <int>{},
          (_, 6) => <int>{0, ledCount - 1},
          _ => <int>{0},
        });
      });
    }
  });

  group('presets (A36, VA3)', () {
    test('hold the stops in use and the flash', () {
      final s = BadgeSettings(beatFlash: true, dimAfterMin: 5)..activePalette = _rbw;
      final p = LightingPreset.fromJson(LightingPreset.capture('x', s, palette: true, beatFlash: true).toJson())!;
      expect(p.values, containsPair('palette2', 0xFFFFFF));
      expect(p.values.keys, isNot(contains('palette3')));
      expect(p.values.keys, isNot(contains('dimAfterMin')));
      final to = BadgeSettings();
      p.applyTo(to, palette: true, beatFlash: true);
      expect(to.activePalette, _rbw);
      expect(to.beatFlash, isTrue);
      expect(to.dimAfterMin, 0);
      expect(p.matches(to, palette: true, beatFlash: true), isTrue);
      expect(defaultPalette, <int>[0x3A1FFF, 0xC81FE0, 0xFF2E88, 0xFF9A2E]);
    });

    test('from a badge without them: another badge keeps its own; and the other way round', () {
      final s = BadgeSettings(mode: 2, beatFlash: true)..activePalette = _rbw;
      final old = LightingPreset.capture('old', BadgeSettings(mode: 1), palette: false, beatFlash: false);
      old.applyTo(s, palette: true, beatFlash: true);
      expect((s.mode, s.beatFlash, s.activePalette.length), (1, true, 3));

      final onOld = BadgeSettings();
      final p = LightingPreset.capture('new', s, palette: true, beatFlash: true)
        ..applyTo(onOld, palette: false, beatFlash: false);
      expect((onOld.mode, onOld.beatFlash, onOld.paletteStops), (1, false, 0));
      expect(p.matches(onOld, palette: false, beatFlash: false), isTrue);
    });
  });

  test('palette presets are valid and different', () {
    expect(palettePresets.every((p) => p.stops.length <= maxPaletteStops), isTrue);
    for (final p in palettePresets) {
      expect(presetOf(p.stops), same(p));
    }
  });

  testWidgets('an older badge has none of it and still takes changes (V4, A31)', (tester) async {
    final link = _olderBadge();
    await pumpApp(tester, link);
    await tapKey(tester, 'mode-card-2');
    expect(link.settingsWrites.last, hasLength(settingsLengthV2));
    expect(link.storedSettings.mode, 2);
    await tapKey(tester, 'tab-studio');
    expect(find.byKey(const Key('palette-rail')), findsNothing);
    expect(find.byKey(const Key('beat-flash-switch')), findsNothing);
    await tapKey(tester, 'segment-idle');
    expect(find.byKey(const Key('palette-rail')), findsNothing);
    await tapKey(tester, 'tab-device');
    expect(find.byKey(const Key('row-dim')), findsNothing);
  });

  for (final (bit, key, tab) in const <(int, String, String)>[
    (0x20, 'palette-rail', 'studio'), (0x40, 'beat-flash-switch', 'studio'), (0x80, 'row-dim', 'device'),
  ]) {
    testWidgets('$key follows its own bit (A31)', (tester) async {
      await pumpApp(tester, _badge()..playerState = PlayerState(capabilities: bit));
      for (final k in const <String>['palette-rail', 'beat-flash-switch', 'row-dim']) {
        await tapKey(tester, k == 'row-dim' ? 'tab-device' : 'tab-studio');
        expect(find.byKey(Key(k), skipOffstage: false), k == key ? findsOneWidget : findsNothing, reason: '$k $tab');
      }
    });
  }

  testWidgets('choose a palette on either tab, and go back to the original colors (A32, A33)', (tester) async {
    final link = _badge();
    await pumpApp(tester, link);
    await tapKey(tester, 'tab-studio');
    expect(_selected(tester, 'palette-Original'), isTrue);
    await tapKey(tester, 'palette-Ocean');
    expect(link.storedSettings.activePalette, palettePresets[3].stops);
    expect(_selected(tester, 'palette-Ocean'), isTrue);
    await tester.drag(find.byType(ListView), const Offset(0, 600)); // tapping scrolled the title away
    await settle(tester);
    await tapKey(tester, 'segment-idle');
    expect(_selected(tester, 'palette-Ocean'), isTrue);
    await tapKey(tester, 'palette-Original');
    expect(link.storedSettings.paletteStops, 0);
    expect(find.byKey(const Key('palette-edit')), findsNothing);
  });

  testWidgets('make a palette, change it, keep it on the phone (A33, A34)', (tester) async {
    final link = _badge();
    final store = rememberedStore();
    await pumpApp(tester, link, store: store);
    await tapKey(tester, 'tab-studio');
    await tapKey(tester, 'palette-own');
    expect(find.text('Your palette'), findsOneWidget);
    expect(link.storedSettings.activePalette, defaultPalette, reason: 'the badge shows what the editor shows');
    expect(find.byKey(const Key('color-add')), findsNothing, reason: 'four is the most');

    await tapKey(tester, 'color-3');
    await tapKey(tester, 'color-remove');
    await tapKey(tester, 'color-0');
    await tester.drag(find.byKey(const Key('color-hue-slider')), const Offset(-800, 0));
    await settle(tester);
    final red = link.storedSettings.palette[0];
    expect(MeterFrame.r(red), 255);
    expect(MeterFrame.g(red), MeterFrame.b(red));
    // No saturation is white; the hue is remembered while the person goes on
    final before = tester.widget<ColorSlider>(find.byKey(const Key('color-hue-slider'))).value;
    await tester.drag(find.byKey(const Key('color-saturation-slider')), const Offset(-800, 0));
    await settle(tester);
    expect(link.storedSettings.palette[0], 0xFFFFFF);
    expect(tester.widget<ColorSlider>(find.byKey(const Key('color-hue-slider'))).value, before);
    await tapKey(tester, 'color-add');
    expect(link.storedSettings.paletteStops, 4);
    final mine = link.storedSettings.activePalette;
    await tapKey(tester, 'palette-done');

    expect(_selected(tester, 'palette-own'), isTrue);
    expect(store.values['palette'], '[${mine.join(',')}]');
    await tapKey(tester, 'palette-Ember');
    expect(_selected(tester, 'palette-own'), isFalse);
    await tapKey(tester, 'palette-own');
    expect(link.storedSettings.activePalette, mine);
    expect(find.byKey(const Key('palette-edit')), findsOneWidget);
  });

  testWidgets('one color is enough; the last one cannot be removed', (tester) async {
    final link = _badge()..setStoredSettings(BadgeSettings()..activePalette = <int>[0x102030, 0x405060]);
    await pumpApp(tester, link);
    await tapKey(tester, 'tab-studio');
    await tapKey(tester, 'palette-edit');
    await tapKey(tester, 'color-remove');
    expect(link.storedSettings.activePalette, <int>[0x405060]);
    expect(find.byKey(const Key('color-remove')), findsNothing);
  });

  testWidgets('a palette from elsewhere is shown as Yours and kept when the phone has none (VA5)', (tester) async {
    final link = _badge()..setStoredSettings(BadgeSettings()..activePalette = _rbw);
    final store = rememberedStore();
    await pumpApp(tester, link, store: store);
    await tapKey(tester, 'tab-studio');
    expect(_selected(tester, 'palette-own'), isTrue);
    expect(store.values.containsKey('palette'), isFalse);
    await tapKey(tester, 'palette-Gold');
    expect(store.values['palette'], '[${_rbw.join(',')}]');
  });

  testWidgets('a palette from elsewhere does not replace the one kept here (VA5)', (tester) async {
    final link = _badge()..setStoredSettings(BadgeSettings()..activePalette = _rbw);
    final store = rememberedStore()..values['palette'] = '[255]';
    await pumpApp(tester, link, store: store);
    await tapKey(tester, 'tab-studio');
    await tapKey(tester, 'palette-Gold');
    expect(store.values['palette'], '[255]');
    await tapKey(tester, 'palette-own');
    expect(link.storedSettings.activePalette, <int>[255]);
  });

  testWidgets('the editor follows a palette changed by another phone', (tester) async {
    final link = _badge()..setStoredSettings(BadgeSettings()..activePalette = _rbw);
    await pumpApp(tester, link);
    await tapKey(tester, 'tab-studio');
    await tapKey(tester, 'palette-edit');
    await tapKey(tester, 'color-2');
    link
      ..setStoredSettings(BadgeSettings(mode: 1)..activePalette = <int>[0x00FF00])
      ..pushStatus(status(mode: 1));
    await settle(tester, 1500);
    expect(tester.takeException(), isNull);
    expect(tester.widget<ColorSlider>(find.byKey(const Key('color-hue-slider'))).value, 120);
    expect(find.byKey(const Key('color-1')), findsNothing);
  });

  testWidgets('Beat flash', (tester) async {
    final link = _badge();
    await pumpApp(tester, link);
    await tapKey(tester, 'tab-studio');
    await tapKey(tester, 'beat-flash-switch');
    expect(link.storedSettings.beatFlash, isTrue);
    await tapKey(tester, 'beat-flash-switch');
    expect(link.storedSettings.beatFlash, isFalse);
  });

  testWidgets('Dim lights when idle (A38)', (tester) async {
    final link = _badge();
    await pumpApp(tester, link);
    await tapKey(tester, 'tab-device');
    expect(find.text('Never'), findsOneWidget);
    await tapKey(tester, 'row-dim');
    expect(find.byKey(const Key('dim-level-slider')), findsNothing);
    await tapKey(tester, 'dim-after-5');
    expect(link.storedSettings.dimAfterMin, 5);
    await tester.ensureVisible(find.byKey(const Key('dim-level-slider')));
    await tester.drag(find.byKey(const Key('dim-level-slider')), const Offset(-600, 0));
    await settle(tester);
    expect(link.storedSettings.dimLevel, 0);
    await tapKey(tester, 'dim-done');
    expect(find.text('After 5 min'), findsOneWidget);
  });

  for (final (tab, open) in const <(String, List<String>)>[
    ('tab-studio', <String>['palette-edit']), ('tab-device', <String>['row-dim']),
  ]) {
    testWidgets('$open: labelled 44 pt targets, no overflow at 130 % (U10, U11)', (tester) async {
      final handle = tester.ensureSemantics();
      final link = _badge()..setStoredSettings(BadgeSettings(dimAfterMin: 7)..activePalette = _rbw);
      await pumpApp(tester, link, textScale: 1.3, size: const Size(320, 640));
      await tapKey(tester, tab);
      for (final k in open) {
        await tapKey(tester, k);
      }
      expect(tester.takeException(), isNull);
      await expectLater(tester, meetsGuideline(iOSTapTargetGuideline));
      await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
      handle.dispose();
    });
  }
}
