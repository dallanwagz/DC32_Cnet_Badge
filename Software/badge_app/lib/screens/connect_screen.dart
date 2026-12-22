import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/phone_access.dart';
import '../badge_link.dart';
import '../ui/components.dart';
import '../ui/icons.dart';
import '../ui/tokens.dart';

/// Finds a badge and pairs with it: first run, after forgetting, or when the known badge is out of reach (U1, N6).
class ConnectScreen extends StatelessWidget {
  const ConnectScreen({super.key, required this.controller});

  final BadgeController controller;

  @override
  Widget build(BuildContext context) => Scaffold(
        body: SafeArea(
          child: ReadableWidth(
            child: ListenableBuilder(
              listenable: controller,
              builder: (context, _) => LayoutBuilder(
                builder: (context, box) => SingleChildScrollView(
                  child: ConstrainedBox(
                    constraints: BoxConstraints(minHeight: box.maxHeight),
                    child: Padding(
                      padding: const EdgeInsets.fromLTRB(kSide, 40, kSide, 8),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        mainAxisAlignment: MainAxisAlignment.spaceBetween,
                        children: <Widget>[_intro(context), const SizedBox(height: 32), _nearby(context)],
                      ),
                    ),
                  ),
                ),
              ),
            ),
          ),
        ),
      );

  /// Step 2 is the sound (AC5); without it there is nothing to count.
  String get _step => controller.soundKnown ? 'Pair your badge' : 'Step 1 of 2';

  /// Eyebrow, headline and explanation for the state we are in.
  (String, String, String) _words() {
    if (controller.bluetoothProblem case final problem?) return _problemWords(problem);
    if (controller.stage == ConnectStage.pairing) {
      return controller.outOfReach
          ? ('Found it', 'Welcome\nback.', 'Connecting to your badge.')
          : (_step, 'Say yes on\nyour phone.', 'If your phone asks to pair with Fony Bitman, tap Pair.');
    }
    if (controller.stage == ConnectStage.refused && controller.pairingSeconds == 0) {
      return (
        'Not paired',
        'Hold Play,\nthen try\nagain.',
        'Your badge only accepts a new phone for a minute. Hold Play for three seconds until the lights pulse '
            'blue.',
      );
    }
    if (controller.outOfReach) {
      return (
        'Out of reach',
        'Can’t find\nyour badge.',
        'Switch it on and keep it close. It connects by itself as soon as it’s in range.',
      );
    }
    return (
      _step,
      'Hold Play\nfor three\nseconds.',
      'The lights pulse blue when your badge is ready to pair. You only do this once.',
    );
  }

  /// What stops the phone, in words for people (SR5).
  (String, String, String) _problemWords(PhoneBluetooth problem) {
    final android = controller.access.port.isAndroid;
    switch (problem) {
      case PhoneBluetooth.off:
        return (
          'Bluetooth',
          'Bluetooth\nis off.',
          android
              ? 'Your phone talks to the badge over Bluetooth. Turn it on to go on.'
              : 'Turn it on in Control Center or in Settings. This screen goes on by itself.',
        );
      case PhoneBluetooth.locationOff:
        return (
          'Location',
          'Turn on\nlocation.',
          'On this version of Android, finding Bluetooth devices only works while location is on. '
              'The app never looks at where you are.',
        );
      case PhoneBluetooth.unsupported:
        return (
          'Bluetooth',
          'This phone\ncan’t do it.',
          'Your badge needs Bluetooth Low Energy, and this device doesn’t have it. Try the app on another phone.',
        );
      case PhoneBluetooth.notAllowed || PhoneBluetooth.unknown || PhoneBluetooth.ready:
        final legacy = controller.access.legacy;
        final what = legacy ? 'location' : 'nearby devices';
        return switch (controller.accessStep) {
          AccessStep.askAgain => (
              'Permission',
              'It needs\nyour OK.',
              legacy
                  ? 'Without location, Android doesn’t let the app find your badge. The app never looks at where '
                      'you are.'
                  : 'Without nearby devices, the app can’t find your badge or talk to it. It’s used for nothing else.',
            ),
          AccessStep.settings => (
              'Permission',
              'Allow it in\nSettings.',
              android
                  ? 'Open Settings, tap Permissions, then allow $what. The app can’t reach your badge without it.'
                  : 'Open Settings and switch on Bluetooth for Fony Bitman. The app can’t reach your badge without it.',
            ),
          _ => (
              'Before we start',
              'Let’s find\nyour badge.',
              legacy
                  ? 'Android asks for your location next, because it counts finding Bluetooth devices as that. '
                      'The app never looks at where you are.'
                  : 'Android asks next if the app may find and connect to nearby devices. It’s only used for your '
                      'badge.',
            ),
        };
    }
  }

  /// The one thing that solves [problem], if the app can help (SR5).
  Widget? _problemButton(PhoneBluetooth problem) {
    final port = controller.access.port;
    final (String label, VoidCallback onTap)? action = switch (problem) {
      PhoneBluetooth.off when port.isAndroid => ('Turn on Bluetooth', port.turnOnBluetooth),
      PhoneBluetooth.locationOff => ('Open location settings', port.openLocationSettings),
      PhoneBluetooth.notAllowed => switch (controller.accessStep) {
          AccessStep.ask => ('Continue', controller.askForAccess),
          AccessStep.askAgain => ('Ask again', controller.askForAccess),
          AccessStep.settings => ('Open Settings', port.openAppSettings),
          AccessStep.granted || null => null,
        },
      _ => null,
    };
    if (action == null) return null;
    return PrimaryButton(key: const Key('bluetooth-button'), label: action.$1, onTap: action.$2);
  }

  Widget _problem(BuildContext context, PhoneBluetooth problem) {
    final button = _problemButton(problem);
    return Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
      if (button != null)
        button
      else if (problem == PhoneBluetooth.off)
        const WaitingCard('Waiting for Bluetooth'),
      _helpButton(context),
    ]);
  }

  Widget _helpButton(BuildContext context) => QuietButton(
        key: const Key('help-button'),
        label: 'Can’t see it? Get help',
        onTap: () => _showHelp(context),
      );

  Widget _intro(BuildContext context) {
    final (eyebrow, title, body) = _words();
    return Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
      AnimatedSwitcher(
        duration: motion(context),
        switchInCurve: kEase,
        layoutBuilder: (current, previous) =>
            Stack(alignment: Alignment.topLeft, children: <Widget>[...previous, ?current]),
        child: Column(
          key: ValueKey<String>(title),
          crossAxisAlignment: CrossAxisAlignment.start,
          spacing: 14,
          children: <Widget>[
            Eyebrow(eyebrow, color: AppColors.accent, header: false),
            Semantics(
              header: true,
              liveRegion: true,
              label: title.replaceAll('\n', ' '),
              excludeSemantics: true,
              child: Text(title, style: AppText.display),
            ),
            ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 320),
              child: Text(body, style: AppText.body.copyWith(color: AppColors.muted)),
            ),
          ],
        ),
      ),
      if (controller.bluetoothProblem == null) ...<Widget>[
        const SizedBox(height: 44),
        HoldPlayDiagram(active: controller.stage != ConnectStage.pairing && controller.pairingSeconds == 0),
        const SizedBox(height: 22),
      ],
    ]);
  }

  Widget _nearby(BuildContext context) {
    if (controller.bluetoothProblem case final problem?) return _problem(context, problem);
    final found = controller.found;
    final pairing = controller.stage == ConnectStage.pairing;
    final retry = controller.stage == ConnectStage.refused;
    return Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
      const Eyebrow('Nearby'),
      const SizedBox(height: 14),
      if (found.isEmpty)
        const WaitingCard('Looking for badges…')
      else
        for (final (i, badge) in found.indexed)
          Padding(padding: EdgeInsets.only(top: i == 0 ? 0 : 8), child: _badgeRow(badge, only: found.length == 1)),
      const SizedBox(height: 14),
      PrimaryButton(
        key: const Key('pair-button'),
        label: pairing ? 'Pairing…' : (retry ? 'Try again' : (controller.outOfReach ? 'Connect' : 'Pair this badge')),
        busy: pairing,
        onTap: controller.selected == null ? null : controller.pair,
      ),
      _helpButton(context),
    ]);
  }

  Widget _badgeRow(FoundBadge badge, {required bool only}) {
    final selected = badge.id == controller.selected?.id;
    final name = displayName(badge.name);
    final state = selected && controller.pairingSeconds > 0
        ? 'Ready to pair · ${controller.pairingSeconds} s left'
        : (selected && controller.stage != ConnectStage.pairing && !controller.outOfReach
            ? 'Hold Play to get it ready'
            : signalWords(badge.rssi));
    return Pressable(
      key: Key('badge-${badge.id}'),
      label: '$name, $state',
      selected: selected,
      inGroup: !only,
      onTap: () => controller.select(badge),
      child: _Card(
        outlined: selected && !only,
        child: Row(spacing: 14, children: <Widget>[
          _Bars(level: signalLevel(badge.rssi)),
          Expanded(
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, spacing: 3, children: <Widget>[
              Text(name, style: AppText.itemTitle.copyWith(fontSize: 18)),
              Text(state, style: AppText.secondary.copyWith(height: 18 / 14)),
            ]),
          ),
        ]),
      ),
    );
  }

  void _showHelp(BuildContext context) => showModalBottomSheet<void>(
        context: context,
        isScrollControlled: true,
        builder: (context) => SafeArea(
          child: SingleChildScrollView(
            padding: const EdgeInsets.fromLTRB(kSide, 0, kSide, 16),
            child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
              Semantics(header: true, child: const Text('Finding your badge', style: AppText.cardTitle)),
              const SizedBox(height: 8),
              for (final (title, body) in _help)
                AppRow(label: title, description: body, divider: title != _help.last.$1),
              const SizedBox(height: 8),
              PrimaryButton(label: 'Got it', onTap: () => Navigator.of(context).pop()),
            ]),
          ),
        ),
      );

  static const List<(String, String)> _help = <(String, String)>[
    ('Not in the list?', 'Switch the badge off and on again, and hold your phone next to it.'),
    ('Lights don’t pulse blue?', 'Keep your finger flat on Play for a full three seconds, then let go.'),
    (
      'Pairing keeps failing?',
      'Open your phone’s Bluetooth settings, choose FONY BITMAN and forget it. Then hold Play and pair again here.',
    ),
    ('Playing music is separate', 'To play music, also pick FONY BITMAN in your phone’s Bluetooth settings.'),
  ];
}

/// "FONY BITMAN" is how the badge shouts its name on the air; the app writes it normally.
String displayName(String advertised) => advertised == 'FONY BITMAN' ? 'Fony Bitman' : advertised;

/// Signal bars, 1..3.
int signalLevel(int rssi) => rssi >= -60 || rssi == 0 ? 3 : (rssi >= -75 ? 2 : 1);

String signalWords(int rssi) => switch (signalLevel(rssi)) {
      3 => 'Right here',
      2 => 'Close by',
      _ => 'Further away',
    };

class _Card extends StatelessWidget {
  const _Card({required this.child, this.outlined = false});

  final Widget child;
  final bool outlined;

  @override
  Widget build(BuildContext context) => Container(
        constraints: const BoxConstraints(minHeight: 75),
        padding: const EdgeInsets.symmetric(horizontal: 18, vertical: 16),
        alignment: Alignment.centerLeft,
        decoration: BoxDecoration(
          color: AppColors.surface,
          borderRadius: BorderRadius.circular(20),
          border: Border.all(color: outlined ? AppColors.text : AppColors.surface, width: 2),
        ),
        child: child,
      );
}

/// Something that ends by itself.
class WaitingCard extends StatelessWidget {
  const WaitingCard(this.text, {super.key});

  final String text;

  @override
  Widget build(BuildContext context) => _Card(
        child: Row(spacing: 14, children: <Widget>[
          const _Bars(level: 0),
          Expanded(child: Text(text, style: AppText.label.copyWith(color: AppColors.muted))),
        ]),
      );
}

class _Bars extends StatelessWidget {
  const _Bars({required this.level});

  final int level;

  @override
  Widget build(BuildContext context) => SizedBox(
        width: 26,
        child: Row(crossAxisAlignment: CrossAxisAlignment.end, spacing: 3, children: <Widget>[
          for (var i = 0; i < 3; i++)
            Container(
              width: 5,
              height: 10 + i * 6,
              decoration: BoxDecoration(
                  color: i < level ? AppColors.pairing : AppColors.surface2, borderRadius: BorderRadius.circular(2)),
            ),
        ]),
      );
}

/// The badge's pads with Play lit; a ring fills in three seconds to show how long to hold.
class HoldPlayDiagram extends StatefulWidget {
  const HoldPlayDiagram({super.key, required this.active});

  final bool active;

  @override
  State<HoldPlayDiagram> createState() => _HoldPlayDiagramState();
}

class _HoldPlayDiagramState extends State<HoldPlayDiagram> with SingleTickerProviderStateMixin {
  late final AnimationController _hold = AnimationController(vsync: this, duration: const Duration(seconds: 4));

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _sync();
  }

  @override
  void didUpdateWidget(HoldPlayDiagram old) {
    super.didUpdateWidget(old);
    _sync();
  }

  void _sync() {
    if (widget.active && !reduceMotion(context)) {
      if (!_hold.isAnimating) _hold.repeat();
    } else {
      _hold
        ..stop()
        ..value = 0;
    }
  }

  @override
  void dispose() {
    _hold.dispose();
    super.dispose();
  }

  Widget _pad(AppIcon icon) => Container(
        width: 46,
        height: 46,
        alignment: Alignment.center,
        decoration: BoxDecoration(shape: BoxShape.circle, border: Border.all(color: AppColors.line, width: 1.5)),
        child: AppIconView(icon, size: 18, color: AppColors.muted, stroke: 2.5),
      );

  @override
  Widget build(BuildContext context) => Semantics(
        image: true,
        label: 'The pads on the badge. Play is the second one, after Rewind.',
        excludeSemantics: true,
        child: Row(mainAxisAlignment: MainAxisAlignment.spaceBetween, children: <Widget>[
          _pad(AppIcon.rewind),
          CustomPaint(
            painter: _HoldPainter(_hold),
            child: Container(
              width: 76,
              height: 76,
              alignment: Alignment.center,
              decoration: const BoxDecoration(shape: BoxShape.circle, color: AppColors.accent),
              child: const AppIconView(AppIcon.play, size: 28, color: AppColors.ink),
            ),
          ),
          _pad(AppIcon.forward),
          _pad(AppIcon.minus),
          _pad(AppIcon.plus),
        ]),
      );
}

class _HoldPainter extends CustomPainter {
  _HoldPainter(this.hold) : super(repaint: hold);

  final Animation<double> hold;

  @override
  void paint(Canvas canvas, Size size) {
    final center = size.center(Offset.zero);
    final r = size.width / 2;
    canvas.drawCircle(center, r + 22, Paint()..color = const Color(0x12FF5A1F));
    canvas.drawCircle(center, r + 10, Paint()..color = const Color(0x26FF5A1F));
    // Three seconds of holding, then one of rest.
    final held = math.min(1.0, hold.value * 4 / 3);
    if (held == 0) return;
    canvas.drawArc(
        Rect.fromCircle(center: center, radius: r + 10),
        -math.pi / 2,
        2 * math.pi * held,
        false,
        Paint()
          ..color = AppColors.accent.withValues(alpha: hold.value < 0.75 ? 1 : (1 - hold.value) * 4)
          ..style = PaintingStyle.stroke
          ..strokeCap = StrokeCap.round
          ..strokeWidth = 3);
  }

  @override
  bool shouldRepaint(_HoldPainter old) => old.hold != hold;
}
