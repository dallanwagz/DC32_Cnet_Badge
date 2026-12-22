import 'dart:async';

import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/screens/badge_screen.dart';

BadgeSettings _defaults() => BadgeSettings.defaults();

/// Pushes [BadgeScreen] on top of a simple host page so that popping can be
/// observed.
Future<void> _pumpBadge(
  WidgetTester tester,
  FakeBadgeLink link, {
  BadgeSettings? settings,
}) async {
  await tester.pumpWidget(
    MaterialApp(
      home: Scaffold(
        body: Builder(
          builder: (context) => Center(
            child: ElevatedButton(
              onPressed: () => Navigator.of(context).push(
                MaterialPageRoute<void>(
                  builder: (_) => BadgeScreen(
                    link: link,
                    settings: settings ?? _defaults(),
                    firmwareLoader: () async => null, // asset loading never completes in widget tests
                  ),
                ),
              ),
              child: const Text('open badge'),
            ),
          ),
        ),
      ),
    ),
  );
  await tester.tap(find.text('open badge'));
  await tester.pumpAndSettle();
}

/// Lets queued writes resolve.
Future<void> _settle(WidgetTester tester) async {
  await tester.pump();
  await tester.pump();
  await tester.pump();
}

void main() {
  testWidgets('tapping the Rainbow card writes mode 2', (tester) async {
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    expect(link.settingsWrites, isEmpty);

    await tester.tap(find.byKey(const Key('mode-card-2')));
    await _settle(tester);

    expect(link.settingsWrites, isNotEmpty);
    final written = link.settingsWrites.last;
    expect(written.length, settingsLength);
    expect(written[1], 2);
    expect(link.storedSettings.mode, 2);
  });

  // SPEC.md Y12: older firmware turns a mode it does not have into Gradient
  testWidgets('only the modes the badge reports can be chosen', (tester) async {
    BadgeStatus withModes(int modes) => BadgeStatus(
          protoVersionValue: protoVersion,
          mode: 0,
          a2dpConnected: false,
          playing: false,
          muted: false,
          volume: 0,
          pairingSecondsLeft: 0,
          modes: modes,
          idleAnimations: 8,
          idleAnim: 0,
        );
    final link = FakeBadgeLink(status: withModes(4));
    addTearDown(link.close);
    await _pumpBadge(tester, link);
    expect(find.byKey(const Key('mode-card-3')), findsOneWidget);
    expect(find.byKey(const Key('mode-card-4')), findsNothing);
    expect(find.text('Spectrum'), findsNothing);

    // A badge with more modes than this app knows shows the ones it has names for
    link.pushStatus(withModes(9));
    await _settle(tester);
    expect(find.byKey(const Key('mode-card-7')), findsNothing);
    await tester.tap(find.byKey(const Key('mode-card-6')));
    await _settle(tester);
    expect(link.settingsWrites.last[1], 6);
  });

  // SPEC-IDLE K1: the idle animation cards and sliders
  testWidgets('tapping the Fire idle card writes idleAnim 5 in a 20-byte value', (tester) async {
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    final card = find.byKey(const Key('idle-mode-card-5'));
    await tester.dragUntilVisible(card, find.byType(ListView).first, const Offset(0, -200));
    await tester.ensureVisible(card);
    await tester.pumpAndSettle();
    await tester.tap(card);
    await _settle(tester);

    final written = link.settingsWrites.last;
    expect(written.length, 20);
    expect(written[16], 5);
    expect(link.storedSettings.idleAnim, 5);
  });

  testWidgets('Cycle all writes idleAnim 8 and enables minutes per animation', (tester) async {
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    // Pick a fixed animation first: the minutes slider is disabled.
    final fire = find.byKey(const Key('idle-mode-card-5'));
    await tester.dragUntilVisible(fire, find.byType(ListView).first, const Offset(0, -200));
    await tester.ensureVisible(fire);
    await tester.pumpAndSettle();
    await tester.tap(fire);
    await _settle(tester);
    final minutes = find.byKey(const Key('idle-cycle-min-slider'));
    await tester.dragUntilVisible(minutes, find.byType(ListView).first, const Offset(0, -200));
    expect(tester.widget<Slider>(minutes).onChanged, isNull);

    final cycle = find.byKey(const Key('idle-mode-card-cycle'));
    await tester.dragUntilVisible(cycle, find.byType(ListView).first, const Offset(0, 200));
    await tester.ensureVisible(cycle);
    await tester.pumpAndSettle();
    await tester.tap(cycle);
    await _settle(tester);
    expect(link.settingsWrites.last[16], 8);
    await tester.dragUntilVisible(minutes, find.byType(ListView).first, const Offset(0, -200));
    expect(tester.widget<Slider>(minutes).onChanged, isNotNull);
  });

  testWidgets('dragging brightness to the far left writes the clamp floor', (
    tester,
  ) async {
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    final slider = find.byKey(const Key('brightness-slider'));
    expect(slider, findsOneWidget);
    await tester.drag(slider, const Offset(-2000, 0));
    await _settle(tester);

    expect(link.settingsWrites, isNotEmpty);
    expect(link.settingsWrites.last[2], SettingsLimits.brightness.min);
    expect(link.settingsWrites.last[2], 8);
    expect(link.storedSettings.brightness, 8);
  });

  testWidgets('reset to defaults sends 0x01 only after confirming', (
    tester,
  ) async {
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    await tester.tap(find.text('Settings'));
    await tester.pumpAndSettle();

    // Cancel sends nothing.
    await tester.tap(find.byKey(const Key('reset-defaults-button')));
    await tester.pumpAndSettle();
    expect(find.byType(AlertDialog), findsOneWidget);
    await tester.tap(find.byKey(const Key('dialog-cancel')));
    await tester.pumpAndSettle();
    expect(link.commands, isEmpty);

    // Confirm sends 0x01 and re-reads the settings.
    await tester.tap(find.byKey(const Key('reset-defaults-button')));
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('dialog-confirm')));
    await tester.pumpAndSettle();

    expect(link.commands, <int>[commandResetSettings]);
    expect(find.byType(BadgeScreen), findsOneWidget);
  });

  testWidgets('forget all phones sends 0x02 after confirming and pops', (
    tester,
  ) async {
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    await tester.tap(find.text('Settings'));
    await tester.pumpAndSettle();

    await tester.tap(find.byKey(const Key('forget-phones-button')));
    await tester.pumpAndSettle();
    expect(find.byType(AlertDialog), findsOneWidget);
    await tester.tap(find.byKey(const Key('dialog-cancel')));
    await tester.pumpAndSettle();
    expect(link.commands, isEmpty);

    await tester.tap(find.byKey(const Key('forget-phones-button')));
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('dialog-confirm')));
    await tester.pumpAndSettle();

    expect(link.commands, <int>[commandForgetAllPhones]);
    expect(find.byType(BadgeScreen), findsNothing);
    expect(find.text('open badge'), findsOneWidget);
  });

  testWidgets('a pushed status updates the header', (tester) async {
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    // Initial readStatus() value: nothing connected yet.
    expect(find.text('Connected'), findsOneWidget);
    expect(find.text('Audio: waiting'), findsOneWidget);
    expect(find.text('Volume 0'), findsOneWidget);

    link.pushStatus(
      const BadgeStatus(
        protoVersionValue: protoVersion,
        mode: 2,
        a2dpConnected: true,
        playing: true,
        muted: true,
        volume: 63,
        pairingSecondsLeft: 30,
        modes: modeCount,
  idleAnimations: 8,
  idleAnim: 0,
      ),
    );
    await tester.pump();
    await tester.pump();

    expect(find.text('Audio: connected'), findsOneWidget);
    expect(find.text('Playing'), findsOneWidget);
    expect(find.text('Muted'), findsOneWidget);
    expect(find.text('Volume 63'), findsOneWidget);
  });

  testWidgets('the Pads tab shows a pushed pad reading', (tester) async {
    tester.view.physicalSize = const Size(800, 2000);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    await tester.tap(find.text('Pads'));
    await tester.pumpAndSettle();

    link.pushPads(
      PadReadings(
        raw: const <int>[61, 75, 57, 1000, 65535, 0],
        pressed: const <bool>[true, false, false, false, false, true],
        mask: 0x21,
      ),
    );
    await tester.pump();
    await tester.pump();

    expect(tester.widget<Text>(find.byKey(const Key('pad-raw-0'))).data, '61');
    expect(find.byKey(const Key('pad-pressed-0')), findsOneWidget);
    expect(find.byKey(const Key('pad-threshold-mark-0')), findsOneWidget);

    // Threshold sliders: one per pad plus the hysteresis slider.
    for (var i = 0; i < padCount; i++) {
      expect(find.byKey(Key('pad-threshold-slider-$i')), findsOneWidget);
    }
    expect(find.byKey(const Key('hysteresis-slider')), findsOneWidget);
    expect(
      tester.widget<Text>(find.byKey(const Key('pad-raw-4'))).data,
      '65535',
    );
  });

  testWidgets('the Pads tab subscribes to pad readings only while visible', (
    tester,
  ) async {
    final link = _CountingPadsLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);

    expect(link.padsSubscriptions, 0);

    await tester.tap(find.text('Pads'));
    await tester.pumpAndSettle();
    expect(link.padsSubscriptions, 1);

    await tester.tap(find.text('Lights'));
    await tester.pumpAndSettle();
    expect(link.padsStreamCancelled, isTrue);
  });

  testWidgets('a pairing refusal during a write shows a SnackBar', (
    tester,
  ) async {
    final link = FakeBadgeLink();
    addTearDown(link.close);
    await _pumpBadge(tester, link);
    link.refusePairing = true;

    await tester.tap(find.byKey(const Key('mode-card-2')));
    await _settle(tester);

    expect(find.text(BadgeScreen.pairingRefusedMessage), findsOneWidget);
  });
}

/// Fake that counts padReading subscriptions and their cancellation.
class _CountingPadsLink extends FakeBadgeLink {
  int padsSubscriptions = 0;
  bool padsStreamCancelled = false;

  final List<StreamController<PadReadings>> _controllers =
      <StreamController<PadReadings>>[];

  @override
  Stream<PadReadings> padReadings() {
    padsSubscriptions++;
    late final StreamController<PadReadings> controller;
    controller = StreamController<PadReadings>(
      onCancel: () {
        padsStreamCancelled = true;
      },
    );
    _controllers.add(controller);
    return controller.stream;
  }

  @override
  Future<void> close() async {
    for (final controller in _controllers) {
      await controller.close();
    }
    await super.close();
  }
}
