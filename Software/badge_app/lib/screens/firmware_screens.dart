/// Firmware details and the update screen (SPEC-OTA V2, V3, G9, G10). The update itself is `ota_updater.dart`.
library;

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/firmware_bundle.dart';
import '../badge_link.dart';
import '../ota_updater.dart';
import '../protocol.dart';
import '../ui/badge_illustration.dart';
import '../ui/components.dart';
import '../ui/led_frame.dart';
import '../ui/tokens.dart';
import 'device_screen.dart' show openPage;
import 'home_shell.dart';

/// Asks, then opens the update screen.
Future<void> startUpdate(
  BuildContext context,
  BadgeController controller, {
  bool reinstall = false,
  Future<void> Function(Duration)? sleep,
}) async {
  final bundle = controller.bundle;
  if (bundle == null) return;
  final yes = await confirmSheet(
    context,
    title: reinstall ? 'Install it again?' : 'Update your badge?',
    message: 'Stop the music, keep your phone next to the badge and leave this app open. '
        'Updating takes a few minutes.',
    confirmLabel: reinstall ? 'Reinstall' : 'Update now',
  );
  if (!yes || !context.mounted || !controller.connected) return;
  await openPage<void>(context, OtaScreen(controller: controller, bundle: bundle, sleep: sleep));
}

/// Versions, and reinstalling (G11).
class FirmwarePage extends StatelessWidget {
  const FirmwarePage({super.key, required this.controller, this.sleep});

  final BadgeController controller;
  final Future<void> Function(Duration)? sleep;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
        listenable: controller,
        builder: (context, _) {
          final info = controller.info;
          final bundle = controller.bundle;
          return SubPage(
            title: 'Firmware',
            intro: controller.updateAvailable
                ? 'A newer version is ready to install.'
                : (info != null && bundle != null ? 'Your badge is up to date.' : null),
            children: <Widget>[
              const SizedBox(height: 14),
              AppRow(
                label: 'On your badge',
                description: info?.imageState == 1 ? 'Waiting for confirmation' : null,
                value: info?.version ?? 'Not known',
              ),
              AppRow(
                label: 'In this app',
                value: bundle?.manifest.version ?? 'None',
                divider: false,
              ),
              if (controller.updatesUnavailable)
                Padding(
                  padding: const EdgeInsets.only(top: 8),
                  child: Text(OtaUnavailableException.help,
                      key: const Key('firmware-problem'), style: AppText.body.copyWith(color: AppColors.muted)),
                ),
              LinkGate(
                controller: controller,
                child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
                  const SizedBox(height: 24),
                  if (info == null)
                    QuietButton(label: 'Look again', onTap: controller.refreshInfo)
                  else if (controller.updateAvailable)
                    PrimaryButton(
                      key: const Key('firmware-update-button'),
                      label: 'Update now',
                      onTap: () => startUpdate(context, controller, sleep: sleep),
                    )
                  else if (bundle != null)
                    QuietButton(
                      key: const Key('ota-reinstall-button'),
                      label: 'Reinstall firmware ${bundle.manifest.build}',
                      onTap: () => startUpdate(context, controller, reinstall: true, sleep: sleep),
                    ),
                ]),
              ),
            ],
          );
        },
      );
}

/// The badge's own update picture: a blue bar with a blinking next pixel, green when done, red when it failed.
class UpdateLedSource implements LedFrameSource {
  double fraction = 0;

  /// Null while running.
  bool? succeeded;

  @override
  MeterFrame frameAt(int ms) {
    if (succeeded case final ok?) return MeterFrame(List<int>.filled(ledCount, ok ? 0x007800 : 0x780000));
    const blue = 0x003C78;
    final n = (fraction * ledCount).floor().clamp(0, ledCount);
    return MeterFrame(<int>[
      for (var i = ledCount - 1; i >= 0; i--) i < n || (i == n && ms % 1000 < 500) ? blue : 0,
    ]);
  }
}

/// What the updater's phases mean to people.
String phaseWords(String phase) => switch (phase) {
      'Starting' || 'Preparing the badge' => 'Getting ready',
      'Sending' => 'Sending',
      'Verifying on the badge' => 'Checking',
      'Restarting the badge' => 'Restarting',
      'Confirming the new firmware' => 'Finishing',
      _ => phase,
    };

/// Runs one update with progress and Cancel (V3).
class OtaScreen extends StatefulWidget {
  const OtaScreen({super.key, required this.controller, required this.bundle, this.sleep});

  final BadgeController controller;
  final BundledFirmware bundle;
  final Future<void> Function(Duration)? sleep;

  @override
  State<OtaScreen> createState() => _OtaScreenState();
}

class _OtaScreenState extends State<OtaScreen> {
  late OtaUpdater _updater;
  final UpdateLedSource _leds = UpdateLedSource();
  OtaProgress _progress = const OtaProgress('Starting', 0, 1, 0);
  String? _result;
  bool _failed = false;
  bool _running = true;
  bool _cancelling = false;

  @override
  void initState() {
    super.initState();
    _begin();
  }

  void _begin() {
    _updater = OtaUpdater(
      link: widget.controller.link,
      image: widget.bundle.image,
      manifest: widget.bundle.manifest,
      sleep: widget.sleep,
    );
    _progress = const OtaProgress('Starting', 0, 1, 0);
    _leds
      ..fraction = 0
      ..succeeded = null;
    _result = null;
    _failed = _cancelling = false;
    _running = true;
    _run();
  }

  Future<void> _run() async {
    await null; // runUpdate tells its listeners, which must not happen while this screen is being built
    String result;
    var failed = false;
    try {
      final info = await widget.controller.runUpdate(_updater, (p) {
        if (!mounted) return;
        setState(() => _progress = p);
        _leds.fraction = p.fraction;
      });
      result = 'Your badge now runs firmware ${info.build}.';
    } catch (e) {
      failed = true;
      result = _explain(e);
    }
    if (failed) {
      HapticFeedback.errorNotification();
    } else {
      HapticFeedback.successNotification();
    }
    if (!mounted) return;
    _leds.succeeded = !failed;
    setState(() {
      _result = result;
      _failed = failed;
      _running = false;
    });
  }

  /// The updater's messages are for people, except the platform's own text it appends when the link breaks.
  static String _explain(Object e) {
    if (e is! OtaFailure) return plainError(e);
    if (e.code == otaErrorPlaying) return 'Stop the music on the badge first.';
    return e.message.startsWith('The Bluetooth link failed')
        ? e.message.replaceFirst(RegExp(r' \(.*\)\.$', dotAll: true), '.')
        : e.message;
  }

  String _detail() {
    final p = _progress;
    if (p.phase == 'Trying again') return 'Connecting to your badge again';
    if (p.phase != 'Sending') return _updater.committed ? 'Your badge restarts by itself' : 'One moment';
    final rate = p.rate > 0 ? '${(p.rate / 1024).toStringAsFixed(1)} KB/s' : '';
    final left = p.remaining;
    if (left == null) return rate;
    final time = left.inSeconds >= 90 ? 'about ${(left.inSeconds / 60).round()} min left' : '${left.inSeconds} s left';
    return '$time · $rate';
  }

  @override
  Widget build(BuildContext context) {
    final percent = (_progress.fraction * 100).floor();
    return PopScope(
      canPop: !_running, // the update owns the link until it has finished (SPEC-APP M1)
      child: Scaffold(
        body: SafeArea(
          child: ReadableWidth(
            child: LayoutBuilder(
              builder: (context, box) => SingleChildScrollView(
                child: ConstrainedBox(
                  constraints: BoxConstraints(minHeight: box.maxHeight),
                  child: Padding(
                    padding: const EdgeInsets.fromLTRB(kSide, 40, kSide, 16),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      mainAxisAlignment: MainAxisAlignment.spaceBetween,
                      children: <Widget>[
                        Column(crossAxisAlignment: CrossAxisAlignment.start, spacing: 14, children: <Widget>[
                          Eyebrow('Firmware ${widget.bundle.manifest.build}', color: AppColors.accent, header: false),
                          Semantics(
                            header: true,
                            liveRegion: true,
                            child: Text(
                              _running ? phaseWords(_progress.phase) : (_failed ? 'Update stopped' : 'All done'),
                              key: const Key('ota-phase'),
                              style: AppText.display,
                            ),
                          ),
                          if (_running)
                            Text(
                                '${_progress.attempt > 1 ? 'The connection was interrupted, so the update started over. This is '
                                    'try ${_progress.attempt} of ${OtaUpdater.maxRestarts + 1}. ' : ''}'
                                'Keep your phone next to the badge and leave this app open.',
                                key: const Key('ota-hint'),
                                style: AppText.body.copyWith(color: AppColors.muted)),
                          if (_result != null)
                            Text(_result!,
                                key: const Key('ota-result'), style: AppText.body.copyWith(color: AppColors.muted)),
                        ]),
                        Padding(
                          padding: const EdgeInsets.symmetric(vertical: 32),
                          child: Column(crossAxisAlignment: CrossAxisAlignment.start, spacing: 8, children: <Widget>[
                            BadgeIllustration(leds: _leds, semanticLabel: 'Your badge. Its lights show the progress.'),
                            if (_running) ...<Widget>[
                              const SizedBox(height: 8),
                              FittedBox(
                                fit: BoxFit.scaleDown,
                                child: Text('$percent%', key: const Key('ota-percent'), style: AppText.hero),
                              ),
                              Text(_detail(), key: const Key('ota-detail'), style: AppText.secondary),
                            ],
                          ]),
                        ),
                        if (_running)
                          Visibility(
                            visible: !_updater.committed,
                            maintainSize: true,
                            maintainAnimation: true,
                            maintainState: true,
                            child: QuietButton(
                              key: const Key('ota-cancel-button'),
                              label: _cancelling ? 'Stopping…' : 'Cancel',
                              onTap: _cancelling
                                  ? null
                                  : () {
                                      _updater.cancel();
                                      setState(() => _cancelling = true);
                                    },
                            ),
                          )
                        else
                          Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
                            if (_failed)
                              ListenableBuilder(
                                listenable: widget.controller,
                                builder: (context, _) => PrimaryButton(
                                  key: const Key('ota-retry-button'),
                                  label: widget.controller.connected ? 'Try again' : 'Reconnecting…',
                                  onTap: widget.controller.connected && !widget.controller.updating
                                      ? () => setState(_begin)
                                      : null,
                                ),
                              ),
                            if (_failed)
                              QuietButton(
                                  key: const Key('ota-done-button'),
                                  label: 'Not now',
                                  onTap: () => Navigator.of(context).pop())
                            else
                              PrimaryButton(
                                  key: const Key('ota-done-button'),
                                  label: 'Done',
                                  onTap: () => Navigator.of(context).pop()),
                          ]),
                      ],
                    ),
                  ),
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}
