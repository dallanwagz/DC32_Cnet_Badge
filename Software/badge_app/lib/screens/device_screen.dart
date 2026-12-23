import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/player.dart';
import '../protocol.dart';
import '../ui/catalog.dart';
import '../ui/components.dart';
import '../ui/icons.dart';
import '../ui/sliders.dart';
import '../ui/tokens.dart';
import 'connect_screen.dart' show displayName;
import 'firmware_screens.dart';
import 'home_shell.dart';
import 'pads_screen.dart';

/// Page transitions follow the platform; none with reduce motion (U11).
Future<T?> openPage<T>(BuildContext context, Widget page) => Navigator.of(context).push<T>(
      reduceMotion(context)
          ? PageRouteBuilder<T>(
              pageBuilder: (_, _, _) => page,
              transitionDuration: Duration.zero,
              reverseTransitionDuration: Duration.zero,
            )
          : MaterialPageRoute<T>(builder: (_) => page),
    );

/// The badge itself: firmware, pads, phones, reset, about.
class DeviceScreen extends StatelessWidget {
  const DeviceScreen({super.key, required this.controller, this.otaSleep});

  final BadgeController controller;
  final Future<void> Function(Duration)? otaSleep;

  @override
  Widget build(BuildContext context) {
    final c = controller;
    final info = c.info;
    final bundle = c.bundle;
    final name = displayName(c.badge?.name ?? badgeAdvertisedName);
    return ListView(
      key: const PageStorageKey<String>('device'),
      padding: const EdgeInsets.fromLTRB(kSide, 12, kSide, 24),
      children: <Widget>[
        Semantics(header: true, child: const Text('Device', style: AppText.display)),
        const SizedBox(height: 8),
        Text(info == null ? name : '$name · firmware ${info.build}',
            style: AppText.secondary.copyWith(fontSize: 15, height: 18 / 15)),
        LinkGate(
          controller: c,
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            if (c.updateAvailable)
              Padding(
                padding: const EdgeInsets.only(top: 24),
                child: UpdateCard(
                  title: 'Firmware ${bundle!.manifest.build} is here',
                  body: 'Takes a few minutes. If anything goes wrong, your badge keeps the old version.',
                  onUpdate: () => startUpdate(context, c, sleep: otaSleep),
                ),
              ),
            const SizedBox(height: 14),
            AppRow(
              key: const Key('row-pads'),
              label: 'Touch pads',
              description: c.player.hasPadMap ? 'Choose what they do, and calibrate' : 'Live readings and calibration',
              onTap: () => openPage<void>(context, PadsPage(controller: c)),
            ),
            if (c.player.hasSleepTimer)
              AppRow(
                key: const Key('row-sleep'),
                label: 'Sleep timer',
                description: 'Stops the music and turns the lights off',
                value: _sleepText(c.player),
                onTap: () => _choose(context, _sleepChoice(c.player)),
              ),
            if (c.player.hasIdleDim)
              AppRow(
                key: const Key('row-dim'),
                label: 'Dim lights when idle',
                description: 'After a while without music or touch',
                value: _dimText(c.settings.dimAfterMin),
                onTap: () => _dim(context),
              ),
            AppRow(
              key: const Key('row-volume-step'),
              label: 'Volume pad step',
              description: 'How much one tap changes the volume',
              value: volumeStepText(c.settings.volStep),
              onTap: () => _volumeStep(context),
            ),
            AppRow(
              key: const Key('row-phones'),
              label: 'Paired phones',
              onTap: () => openPage<void>(context, PhonesPage(controller: c)),
            ),
            AppRow(
              key: const Key('row-firmware'),
              label: 'Firmware',
              value: c.updateAvailable ? 'Update ready' : (info != null && bundle != null ? 'Up to date' : null),
              onTap: () => openPage<void>(context, FirmwarePage(controller: c, sleep: otaSleep)),
            ),
          ]),
        ),
        AppRow(
          key: const Key('row-about'),
          label: 'About',
          onTap: () => openPage<void>(context, AboutPage(controller: c)),
        ),
        LinkGate(
          controller: c,
          child: AppRow(
            key: const Key('row-reset'),
            label: 'Reset to factory settings',
            color: AppColors.danger,
            divider: false,
            onTap: () => _reset(context),
          ),
        ),
      ],
    );
  }

  Future<void> _reset(BuildContext context) async {
    final yes = await confirmSheet(
      context,
      title: 'Reset your badge?',
      message: 'Lights, touch pads and the volume step go back to how they left the factory. '
          'Your phones stay paired and your presets stay in this app.',
      confirmLabel: 'Reset',
      danger: true,
    );
    if (yes) await controller.resetSettings();
  }

  void _volumeStep(BuildContext context) => showModalBottomSheet<void>(
        context: context,
        builder: (context) => SafeArea(
          child: Padding(
            padding: const EdgeInsets.fromLTRB(kSide, 0, kSide, 16),
            child: ListenableBuilder(
              listenable: controller,
              builder: (context, _) => Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: <Widget>[
                  Semantics(header: true, child: const Text('Volume pad step', style: AppText.cardTitle)),
                  const SizedBox(height: 8),
                  LinkGate(
                    controller: controller,
                    child: LineSlider(
                      key: const Key('volume-step-slider'),
                      label: 'One tap changes',
                      value: controller.settings.volStep,
                      limits: SettingsLimits.volStep,
                      valueText: volumeStepText,
                      divider: false,
                      onChanged: (v) => controller.edit((s) => s.volStep = v, done: false),
                      onEnd: (v) => controller.edit((s) => s.volStep = v),
                    ),
                  ),
                  const SizedBox(height: 16),
                  PrimaryButton(label: 'Done', onTap: () => Navigator.of(context).pop()),
                ],
              ),
            ),
          ),
        ),
      );

  static String _sleepText(PlayerSync player) => switch (player.sleepState) {
        SleepState.off => 'Off',
        SleepState.running => '${minutesText(player.sleepMinutesLeft)} left',
        SleepState.fading => 'Fading out',
        SleepState.asleep => 'Asleep',
      };

  static String _dimText(int minutes) => minutes == 0 ? 'Never' : 'After ${minutesText(minutes)}';

  void _dim(BuildContext context) => showModalBottomSheet<void>(
        context: context,
        isScrollControlled: true,
        builder: (context) => SafeArea(
          child: SingleChildScrollView(
            padding: const EdgeInsets.fromLTRB(kSide, 0, kSide, 16),
            child: ListenableBuilder(
              listenable: controller,
              builder: (context, _) {
                final s = controller.settings;
                return Column(
                  mainAxisSize: MainAxisSize.min,
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: <Widget>[
                    Semantics(header: true, child: const Text('Dim lights when idle', style: AppText.cardTitle)),
                    const SizedBox(height: 8),
                    Text('Music, a touch or a change in this app brings the lights back.',
                        style: AppText.body.copyWith(color: AppColors.muted)),
                    LinkGate(
                      controller: controller,
                      child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
                        for (final m in const <int>[0, 1, 5, 10, 15, 30, 60])
                          AppRow(
                            key: Key('dim-after-$m'),
                            label: _dimText(m),
                            trailing: m == s.dimAfterMin
                                ? const AppIconView(AppIcon.check, size: 20, color: AppColors.accent)
                                : const SizedBox.square(dimension: 20),
                            onTap: () => controller.edit((s) => s.dimAfterMin = m),
                          ),
                        if (s.dimAfterMin > 0)
                          LineSlider(
                            key: const Key('dim-level-slider'),
                            label: 'Dim to',
                            value: s.dimLevel,
                            limits: SettingsLimits.dimLevel,
                            valueText: dimLevelText,
                            divider: false,
                            onChanged: (v) => controller.edit((s) => s.dimLevel = v, done: false),
                            onEnd: (v) => controller.edit((s) => s.dimLevel = v),
                          ),
                      ]),
                    ),
                    const SizedBox(height: 16),
                    PrimaryButton(key: const Key('dim-done'), label: 'Done', onTap: () => Navigator.of(context).pop()),
                  ],
                );
              },
            ),
          ),
        ),
      );

  static _Choice _sleepChoice(PlayerSync player) {
    const minutes = <int>[0, ...PlayerSync.sleepChoices];
    return (
      label: 'Sleep timer',
      options: <String>[
        player.sleepState == SleepState.asleep ? 'Wake the lights' : 'Off',
        for (final m in PlayerSync.sleepChoices) minutesText(m),
      ],
      selected: player.sleepState == SleepState.off || player.sleepState == SleepState.running
          ? minutes.indexOf(player.sleepMinutesSet)
          : -1,
      onSelect: (i) => player.setSleep(minutes[i]),
    );
  }

  void _choose(BuildContext context, _Choice choice) => showModalBottomSheet<void>(
        context: context,
        isScrollControlled: true,
        builder: (context) => SafeArea(
          child: SingleChildScrollView(
            padding: const EdgeInsets.fromLTRB(kSide, 0, kSide, 16),
            child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
              Semantics(header: true, child: Text(choice.label, style: AppText.cardTitle)),
              for (final (i, option) in choice.options.indexed)
                AppRow(
                  label: option,
                  trailing: i == choice.selected
                      ? const AppIconView(AppIcon.check, size: 20, color: AppColors.accent)
                      : const SizedBox.square(dimension: 20),
                  onTap: () {
                    choice.onSelect(i);
                    Navigator.of(context).pop();
                  },
                ),
            ]),
          ),
        ),
      );
}

typedef _Choice = ({String label, List<String> options, int selected, void Function(int) onSelect});

/// Steps of 127, as a share of the full volume.
String volumeStepText(int step) => '${(step * 100 / 127).round()}%';

/// Which phones may control the badge, and forgetting them.
class PhonesPage extends StatelessWidget {
  const PhonesPage({super.key, required this.controller});

  final BadgeController controller;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
        listenable: controller,
        builder: (context, _) => SubPage(
          title: 'Paired\nphones',
          intro: 'Phones you pair with your badge can change its lights and update it. '
              'To add one, hold Play on the badge for three seconds and open this app on that phone.',
          children: <Widget>[
            const SizedBox(height: 14),
            const AppRow(label: 'This phone', value: 'Paired'),
            LinkGate(
              controller: controller,
              child: AppRow(
                key: const Key('forget-phones-button'),
                label: 'Forget all phones',
                description: 'Every phone has to pair again, this one too',
                color: AppColors.danger,
                divider: false,
                onTap: () async {
                  final yes = await confirmSheet(
                    context,
                    title: 'Forget all phones?',
                    message: 'Every phone must pair again, including this one, and music stops. If pairing then fails, also '
                        'forget FONY BITMAN in your phone’s Bluetooth settings.',
                    confirmLabel: 'Forget all phones',
                    danger: true,
                  );
                  if (yes) await controller.forgetPhones();
                },
              ),
            ),
          ],
        ),
      );
}

class AboutPage extends StatelessWidget {
  const AboutPage({super.key, required this.controller});

  final BadgeController controller;

  @override
  Widget build(BuildContext context) => SubPage(
        title: 'About',
        intro: 'Fony Bitman is the DEF CON 32 speaker badge by CompuNet: a Bluetooth speaker with an eight-light '
            'meter and six touch pads.',
        children: <Widget>[
          const SizedBox(height: 14),
          if (controller.info case final info?) AppRow(label: 'Badge firmware', value: info.version),
          if (controller.bundle case final bundle?)
            AppRow(label: 'Firmware in this app', value: bundle.manifest.version),
          AppRow(
            label: 'Licenses',
            divider: false,
            onTap: () => showLicensePage(context: context, applicationName: 'Fony Bitman'),
          ),
        ],
      );
}
