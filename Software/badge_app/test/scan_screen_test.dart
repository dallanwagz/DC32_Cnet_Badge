import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'package:fony_bitman/badge_link.dart';
import 'package:fony_bitman/main.dart';
import 'package:fony_bitman/protocol.dart';
import 'package:fony_bitman/screens/badge_screen.dart';
import 'package:fony_bitman/screens/scan_screen.dart';

const FoundBadge _first = FoundBadge(
  id: 'AA:BB:CC:DD:EE:01',
  name: 'FONY BITMAN',
  rssi: -48,
);
const FoundBadge _second = FoundBadge(
  id: 'AA:BB:CC:DD:EE:02',
  name: 'Fony Bitman 2',
  rssi: -71,
);

FakeBadgeLink _linkWithTwoBadges() {
  return FakeBadgeLink(badges: <FoundBadge>[_first, _second]);
}

/// A fake whose SETTINGS read is slow enough to observe the progress indicator.
class _SlowReadLink extends FakeBadgeLink {
  _SlowReadLink({super.badges});

  @override
  Future<BadgeSettings> readSettings() async {
    await Future<void>.delayed(const Duration(milliseconds: 50));
    return super.readSettings();
  }
}

Future<void> _pumpApp(WidgetTester tester, FakeBadgeLink link) async {
  await tester.pumpWidget(FonyBitmanApp(link: link));
  // The scan stream is a single event stream; give it one turn to deliver.
  await tester.pump();
}

/// Lets the chained connect / readStatus / readSettings futures resolve.
Future<void> _settleLink(WidgetTester tester) async {
  await tester.pump();
  await tester.pump();
}

void main() {
  testWidgets('lists nearby badges with name and signal strength', (
    tester,
  ) async {
    final link = _linkWithTwoBadges();
    addTearDown(link.close);

    await _pumpApp(tester, link);

    expect(find.textContaining('Fony Bitman'), findsWidgets);
    expect(find.text(_first.name), findsOneWidget);
    expect(find.text(_second.name), findsOneWidget);
    expect(find.text('-48 dBm'), findsOneWidget);
    expect(find.text('-71 dBm'), findsOneWidget);
    expect(find.byType(ListTile), findsNWidgets(2));
  });

  testWidgets('tapping a badge connects, reads and pushes BadgeScreen', (
    tester,
  ) async {
    final link = _SlowReadLink(badges: <FoundBadge>[_first, _second]);
    addTearDown(link.close);

    await _pumpApp(tester, link);
    await tester.tap(find.text(_first.name));
    await tester.pump();

    // Progress indicator while connecting.
    expect(find.byType(LinearProgressIndicator), findsOneWidget);
    expect(find.byType(BadgeScreen), findsNothing);

    await tester.pump(const Duration(milliseconds: 100));
    await _settleLink(tester);
    await tester.pumpAndSettle();

    expect(link.connectedId, _first.id);
    expect(link.connectCount, 1);
    expect(find.byType(BadgeScreen), findsOneWidget);
    expect(find.text('Connected'), findsOneWidget);
  });

  testWidgets('refused pairing shows the instructions and a Retry button', (
    tester,
  ) async {
    final link = _linkWithTwoBadges()..refusePairing = true;
    addTearDown(link.close);

    await _pumpApp(tester, link);
    await tester.tap(find.text(_first.name));
    await _settleLink(tester);
    await tester.pumpAndSettle();

    expect(
      find.text(
        'Hold Play for 3 seconds until the lights pulse blue, '
        'then tap Retry',
      ),
      findsOneWidget,
    );
    expect(find.widgetWithText(FilledButton, 'Retry'), findsOneWidget);
    expect(find.byType(BadgeScreen), findsNothing);
    expect(find.byType(LinearProgressIndicator), findsNothing);
  });

  testWidgets('Retry after the badge stops refusing opens BadgeScreen', (
    tester,
  ) async {
    final link = _linkWithTwoBadges()..refusePairing = true;
    addTearDown(link.close);

    await _pumpApp(tester, link);
    await tester.tap(find.text(_second.name));
    await _settleLink(tester);
    await tester.pumpAndSettle();
    expect(find.text('Retry'), findsOneWidget);

    link.refusePairing = false;
    await tester.tap(find.text('Retry'));
    await _settleLink(tester);
    await tester.pumpAndSettle();

    expect(find.byType(BadgeScreen), findsOneWidget);
    expect(find.text('Connected'), findsOneWidget);
    expect(find.text(ScanScreen.pairingInstructions), findsNothing);
  });
}
