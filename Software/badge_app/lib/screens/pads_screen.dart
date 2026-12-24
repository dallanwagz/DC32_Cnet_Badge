import 'dart:async';

import 'package:flutter/foundation.dart' show listEquals;
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/pad_calibration.dart';
import '../protocol.dart';
import '../ui/badge_illustration.dart';
import '../ui/catalog.dart';
import '../ui/components.dart';
import '../ui/icons.dart';
import '../ui/sliders.dart';
import '../ui/tokens.dart';
import 'home_shell.dart';

/// What the pads do (SPEC-PADS PA31..PA36), live readings, thresholds and guided calibration (U7, U8).
class PadsPage extends StatefulWidget {
  const PadsPage({super.key, required this.controller});

  final BadgeController controller;

  @override
  State<PadsPage> createState() => _PadsPageState();
}

class _PadsPageState extends State<PadsPage> {
  StreamSubscription<PadReadings>? _sub;
  int _subGeneration = -1;
  PadReadings? _pads;

  /// The pad whose actions are shown.
  int _chosen = 0;

  /// Pad being calibrated, or null.
  int? _pad;
  PadCalibration? _calibration;
  bool _noTouch = false;
  Timer? _touchLimit;
  Timer? _next;

  BadgeController get _c => widget.controller;

  @override
  void initState() {
    super.initState();
    _c.addListener(_onLink);
    _onLink();
  }

  @override
  void dispose() {
    _c.removeListener(_onLink);
    _sub?.cancel();
    _touchLimit?.cancel();
    _next?.cancel();
    super.dispose();
  }

  /// PADS is read only while this page is open and the badge connected (U7).
  void _onLink() {
    if (_c.connected && !_c.updating) {
      if (_sub != null && _subGeneration == _c.generation) return;
      _sub?.cancel();
      _subGeneration = _c.generation;
      _sub = _c.link.padReadings().listen(_onPads, onError: (Object _) {});
    } else if (_sub != null) {
      _sub!.cancel();
      _sub = null;
      _stopCalibration();
      if (mounted) setState(() => _pads = null);
    }
  }

  void _onPads(PadReadings pads) {
    if (!mounted) return;
    setState(() => _pads = pads);
    final pad = _pad, cal = _calibration;
    if (pad == null || cal == null || _noTouch || _next != null) return;
    final before = cal.step;
    cal.add(pads.raw[pad]);
    if (cal.step == before) return;
    switch (cal.step) {
      case CalibrationStep.touch:
        HapticFeedback.selectionClick();
        _touchLimit = Timer(const Duration(seconds: 10), () => setState(() => _noTouch = true));
      case CalibrationStep.done:
        _touchLimit?.cancel();
        HapticFeedback.successNotification();
        _c.edit((s) => s.touchThreshold[pad] = cal.threshold);
        _next = Timer(const Duration(milliseconds: 1200), () => _calibrate(pad + 1));
      case CalibrationStep.unclear:
        _touchLimit?.cancel();
        HapticFeedback.errorNotification();
      case CalibrationStep.rest:
        break;
    }
  }

  void _stopCalibration() {
    _touchLimit?.cancel();
    _next?.cancel();
    _next = null;
    _pad = null;
    _calibration = null;
    _noTouch = false;
  }

  void _calibrate(int pad) => setState(() {
        _stopCalibration();
        if (pad >= padCount) {
          showMessage(context, 'All pads are tuned.');
          return;
        }
        _pad = pad;
        _calibration = PadCalibration(hysteresis: _c.settings.touchHysteresis);
      });

  @override
  Widget build(BuildContext context) => ListenableBuilder(
        listenable: _c,
        builder: (context, _) => _pad == null ? _overview(context) : _guide(context, _pad!, _calibration!),
      );

  /// The pads where they are on the badge, lit while touched (BI6). The bars say the same to screen readers.
  Widget _badge({int? highlight}) => BadgeIllustration(
        touched: _pads?.pressed ?? const <bool>[],
        highlight: highlight,
        semanticLabel: 'Your badge. The pads from left to right: ${padLabels.join(', ')}.',
      );

  Widget _guide(BuildContext context, int pad, PadCalibration cal) {
    final name = padLabels[pad];
    final (title, body) = _noTouch
        ? ('No touch\nfelt.', 'Try again with your finger flat on $name.')
        : switch (cal.step) {
            CalibrationStep.rest => ('Hands off.', 'Measuring $name while nobody touches it.'),
            CalibrationStep.touch => (
                'Touch\n$name.',
                'Rest a finger on it until this changes. The pads keep working, so your music may react.'
              ),
            CalibrationStep.done => ('Got it.', '$name is tuned to your touch.'),
            CalibrationStep.unclear => (
                'Not clear\nenough.',
                'Touching $name hardly changes its reading. Nothing was changed. Try again, or skip it.'
              ),
          };
    final failed = _noTouch || cal.step == CalibrationStep.unclear;
    return SubPage(
      title: title,
      intro: body,
      children: <Widget>[
        const SizedBox(height: 20),
        _badge(highlight: failed || cal.step == CalibrationStep.done ? null : pad),
        const SizedBox(height: 24),
        Eyebrow('Pad ${pad + 1} of $padCount', color: AppColors.accent, header: false),
        const SizedBox(height: 14),
        PadBar(index: pad, reading: _pads, threshold: _c.settings.touchThreshold[pad]),
        const SizedBox(height: 24),
        if (failed)
          PrimaryButton(key: const Key('calibrate-retry'), label: 'Try again', onTap: () => _calibrate(pad)),
        QuietButton(
          key: const Key('calibrate-skip'),
          label: pad + 1 < padCount ? 'Skip $name' : 'Skip',
          onTap: () => _calibrate(pad + 1),
        ),
        QuietButton(
          key: const Key('calibrate-stop'),
          label: 'Stop calibrating',
          onTap: () => setState(_stopCalibration),
        ),
      ],
    );
  }

  static bool _repeats(int code) => PadAction.of(code)?.repeats ?? false;

  /// The pads to choose from, and the actions of the chosen one (PA34..PA36).
  List<Widget> _editor(BuildContext context) {
    final s = _c.settings, pad = _chosen;
    final tap = s.padTap(pad), hold = s.padHold(pad), repeats = _repeats(tap);
    return <Widget>[
      PadPicker(
        selected: pad,
        touched: _pads?.pressed ?? const <bool>[],
        labelOf: (i) => _repeats(s.padTap(i))
            ? '${padLabels[i]} pad. Tap or hold: ${padActionName(s.padTap(i))}'
            : '${padLabels[i]} pad. Tap: ${padActionName(s.padTap(i))}. Hold: ${padActionName(s.padHold(i))}',
        onSelect: (i) {
          HapticFeedback.selectionClick();
          setState(() => _chosen = i);
        },
      ),
      const SizedBox(height: 20),
      Semantics(
          header: true, child: Text('${padLabels[pad]} pad', key: const Key('pad-name'), style: AppText.cardTitle)),
      AppRow(
        key: const Key('pad-tap'),
        label: 'Tap',
        description: hold == 0 || pad == 0 ? null : 'Acts when you let go',
        value: padActionName(tap),
        onTap: () => _choose(context, pad, hold: false),
      ),
      if (pad == 0)
        AppRow(
          key: const Key('pad-hold-locked'),
          label: 'Hold for 3 seconds',
          description: 'Cannot be changed. It is the only way to pair a phone, or to get back in when none works.',
          value: padActionName(padActionPair),
          trailing: const Padding(
              padding: EdgeInsets.only(left: 6), child: AppIconView(AppIcon.lock, size: 20, color: AppColors.muted)),
        )
      else if (repeats)
        const AppRow(
          key: Key('pad-hold-repeats'),
          label: 'Hold',
          description: 'This tap repeats while you hold the pad',
          value: 'Repeats',
        )
      else
        AppRow(
          key: const Key('pad-hold'),
          label: 'Hold',
          value: padActionName(hold),
          onTap: () => _choose(context, pad, hold: true),
        ),
      if (!listEquals(s.padMap, defaultPadMap))
        QuietButton(key: const Key('pads-restore'), label: 'Restore default pads', onTap: () => _restore(context)),
      const SizedBox(height: 32),
      Semantics(header: true, child: const Text('Touch', style: AppText.cardTitle)),
      const SizedBox(height: 8),
      Text('If a pad misses taps or fires by itself, calibrate.', style: AppText.body.copyWith(color: AppColors.muted)),
    ];
  }

  Future<void> _restore(BuildContext context) async {
    final yes = await confirmSheet(
      context,
      title: 'Restore default pads?',
      message: 'Every pad does again what is printed on it. Your calibration stays.',
      confirmLabel: 'Restore',
    );
    if (yes) _c.edit((s) => s.padMap = defaultPadMap);
  }

  void _choose(BuildContext context, int pad, {required bool hold}) {
    final now = hold ? _c.settings.padHold(pad) : _c.settings.padTap(pad);
    showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      builder: (context) => SafeArea(
        child: SingleChildScrollView(
          padding: const EdgeInsets.fromLTRB(kSide, 0, kSide, 16),
          child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
            Semantics(
                header: true,
                child: Text('${hold ? 'Hold' : 'Tap'}: ${padLabels[pad]} pad', style: AppText.cardTitle)),
            if (PadAction.of(now) == null) _action(context, padActionName(now), null, chosen: true),
            for (final (action, name, detail) in padActions)
              // Play has to be free for its hold (PM5)
              if (hold || pad != 0 || !action.repeats)
                _action(
                  context,
                  name,
                  action.repeats && !hold ? 'Repeats while you hold the pad' : detail,
                  key: Key('action-${action.name}'),
                  chosen: action.index == now,
                  onTap: () => _c.edit((s) => hold ? s.setPad(pad, hold: action) : s.setPad(pad, tap: action)),
                ),
          ]),
        ),
      ),
    );
  }

  static Widget _action(BuildContext context, String name, String? detail,
          {Key? key, required bool chosen, VoidCallback? onTap}) =>
      AppRow(
        key: key,
        label: name,
        description: detail,
        trailing: chosen
            ? const AppIconView(AppIcon.check, size: 20, color: AppColors.accent)
            : const SizedBox.square(dimension: 20),
        onTap: () {
          onTap?.call();
          Navigator.of(context).pop();
        },
      );

  Widget _overview(BuildContext context) {
    final s = _c.settings;
    final map = _c.player.hasPadMap;
    return SubPage(
      title: 'Touch pads',
      intro: map
          ? 'Pick a pad and choose what it does. A pad you touch on the badge lights up here.'
          : 'Touch a pad and watch it react. If one misses taps or fires by itself, calibrate.',
      children: <Widget>[
        LinkGate(
          controller: _c,
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            const SizedBox(height: 20),
            if (map) ..._editor(context) else _badge(),
            const SizedBox(height: 20),
            PrimaryButton(key: const Key('calibrate-button'), label: 'Calibrate', onTap: () => _calibrate(0)),
            const SizedBox(height: 12),
            for (var i = 0; i < padCount; i++) ...<Widget>[
              const SizedBox(height: 20),
              Row(children: <Widget>[
                Expanded(child: Text(padLabels[i], style: AppText.itemTitle)),
                Text('${_pads?.raw[i] ?? '–'}',
                    key: Key('pad-raw-$i'),
                    semanticsLabel: 'Reading ${_pads?.raw[i] ?? 'not known'}',
                    style: AppText.readout),
              ]),
              const SizedBox(height: 10),
              PadBar(index: i, reading: _pads, threshold: s.touchThreshold[i]),
              LineSlider(
                key: Key('pad-threshold-slider-$i'),
                label: 'Sensitivity',
                value: s.touchThreshold[i],
                limits: SettingsLimits.touchThreshold,
                valueText: (v) => '$v',
                onChanged: (v) => _c.edit((s) => s.touchThreshold[i] = v, done: false),
                onEnd: (v) => _c.edit((s) => s.touchThreshold[i] = v),
              ),
            ],
            const SizedBox(height: 12),
            LineSlider(
              key: const Key('hysteresis-slider'),
              label: 'Release margin',
              description: 'How clearly you let go before a tap ends, for all pads',
              value: s.touchHysteresis,
              limits: SettingsLimits.touchHysteresis,
              valueText: (v) => '$v',
              divider: false,
              onChanged: (v) => _c.edit((s) => s.touchHysteresis = v, done: false),
              onEnd: (v) => _c.edit((s) => s.touchHysteresis = v),
            ),
          ]),
        ),
      ],
    );
  }
}

/// One pad's live reading with its threshold. Touching lowers the reading; below the mark counts as touched.
class PadBar extends StatelessWidget {
  const PadBar({super.key, required this.index, required this.reading, required this.threshold});

  final int index;
  final PadReadings? reading;
  final int threshold;

  /// Full scale, in raw counts: the highest threshold.
  static const int scale = 120;

  @override
  Widget build(BuildContext context) {
    final raw = reading?.raw[index] ?? 0;
    final pressed = reading?.pressed[index] ?? false;
    return Semantics(
      container: true,
      label: padLabels[index],
      value: pressed ? 'Touched' : 'Not touched',
      excludeSemantics: true,
      child: CustomPaint(
        key: Key(pressed ? 'pad-pressed-$index' : 'pad-released-$index'),
        size: const Size.fromHeight(28),
        painter: _PadPainter((raw / scale).clamp(0.0, 1.0), (threshold / scale).clamp(0.0, 1.0), pressed),
      ),
    );
  }
}

class _PadPainter extends CustomPainter {
  const _PadPainter(this.raw, this.threshold, this.pressed);

  final double raw;
  final double threshold;
  final bool pressed;

  @override
  void paint(Canvas canvas, Size size) {
    final bar = RRect.fromLTRBR(0, 6, size.width, size.height - 6, const Radius.circular(8));
    canvas.drawRRect(bar, Paint()..color = AppColors.surface);
    canvas.save();
    canvas.clipRRect(bar);
    canvas.drawRect(Rect.fromLTRB(0, 0, size.width * raw, size.height),
        Paint()..color = pressed ? AppColors.accent : AppColors.muted);
    canvas.restore();
    final x = (size.width * threshold).clamp(1.5, size.width - 1.5);
    canvas.drawRRect(RRect.fromLTRBR(x - 1.5, 0, x + 1.5, size.height, const Radius.circular(1.5)),
        Paint()..color = AppColors.text);
  }

  @override
  bool shouldRepaint(_PadPainter old) => old.raw != raw || old.threshold != threshold || old.pressed != pressed;
}
