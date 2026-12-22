import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/phone_access.dart';
import '../protocol.dart';
import '../ui/components.dart';
import '../ui/tokens.dart';
import 'connect_screen.dart' show WaitingCard;

/// How this phone connects to the badge for music, which only its own Bluetooth settings can do (AC4, AC5).
class SoundSteps extends StatelessWidget {
  const SoundSteps({super.key, required this.phone});

  final PhonePort phone;

  @override
  Widget build(BuildContext context) {
    final steps = <String>[
      phone.isAndroid ? 'Open Bluetooth settings on this phone.' : 'On this phone, go to Settings > Bluetooth.',
      'Choose $badgeAdvertisedName.',
      'Play something.',
    ];
    return Column(crossAxisAlignment: CrossAxisAlignment.stretch, spacing: 10, children: <Widget>[
      for (final (i, step) in steps.indexed)
        MergeSemantics(
          child: Row(crossAxisAlignment: CrossAxisAlignment.baseline, textBaseline: TextBaseline.alphabetic, children: [
            Text('${i + 1}', style: AppText.readout.copyWith(color: AppColors.muted)),
            const SizedBox(width: 14),
            Expanded(child: Text(step, style: AppText.body)),
          ]),
        ),
    ]);
  }
}

/// On Live, between the title and the modes. Compact, so that it is never below the fold (AC1).
class SoundPrompt extends StatelessWidget {
  const SoundPrompt({super.key, required this.phone});

  final PhonePort phone;

  @override
  Widget build(BuildContext context) => Container(
        padding: const EdgeInsets.all(14),
        decoration: BoxDecoration(color: AppColors.surface, borderRadius: BorderRadius.circular(20)),
        child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
          Semantics(header: true, child: const Text('Connect for sound', style: AppText.itemTitle)),
          const SizedBox(height: 4),
          Text(
            phone.isAndroid
                ? 'Choose $badgeAdvertisedName in this phone’s Bluetooth settings, then play something.'
                : 'On this phone, go to Settings > Bluetooth, choose $badgeAdvertisedName, then play something.',
            style: AppText.secondary,
          ),
          if (phone.isAndroid) ...<Widget>[
            const SizedBox(height: 10),
            PrimaryButton(
              key: const Key('bluetooth-settings-button'),
              label: 'Open Bluetooth settings',
              onTap: phone.openBluetoothSettings,
              height: 44,
            ),
          ],
        ]),
      );
}

/// First run, step 2 of 2 (AC5..AC7).
class SoundStepScreen extends StatelessWidget {
  const SoundStepScreen({super.key, required this.controller});

  final BadgeController controller;

  @override
  Widget build(BuildContext context) {
    final phone = controller.access.port;
    return Scaffold(
      body: SafeArea(
        child: ReadableWidth(
          child: LayoutBuilder(
            builder: (context, box) => SingleChildScrollView(
              child: ConstrainedBox(
                constraints: BoxConstraints(minHeight: box.maxHeight),
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(kSide, 40, kSide, 8),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    mainAxisAlignment: MainAxisAlignment.spaceBetween,
                    children: <Widget>[
                      Column(crossAxisAlignment: CrossAxisAlignment.start, children: <Widget>[
                        const Eyebrow('Step 2 of 2', color: AppColors.accent, header: false),
                        const SizedBox(height: 14),
                        Semantics(
                          header: true,
                          label: 'Connect for sound.',
                          excludeSemantics: true,
                          child: const Text('Connect\nfor sound.', style: AppText.display),
                        ),
                        const SizedBox(height: 14),
                        ConstrainedBox(
                          constraints: const BoxConstraints(maxWidth: 320),
                          child: Text('The lights are yours now. Music needs its own connection, made in your phone’s settings.',
                              style: AppText.body.copyWith(color: AppColors.muted)),
                        ),
                        const SizedBox(height: 32),
                        SoundSteps(phone: phone),
                      ]),
                      const SizedBox(height: 32),
                      Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
                        ListenableBuilder(
                          listenable: controller,
                          builder: (context, _) => Semantics(
                            liveRegion: true,
                            child: WaitingCard(
                                controller.connected ? 'Waiting for your phone' : 'Reconnecting to your badge…'),
                          ),
                        ),
                        if (phone.isAndroid) ...<Widget>[
                          const SizedBox(height: 14),
                          PrimaryButton(
                            key: const Key('bluetooth-settings-button'),
                            label: 'Open Bluetooth settings',
                            onTap: phone.openBluetoothSettings,
                          ),
                        ],
                        QuietButton(
                            key: const Key('skip-sound-button'), label: 'Skip for now', onTap: controller.skipSoundStep),
                      ]),
                    ],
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
