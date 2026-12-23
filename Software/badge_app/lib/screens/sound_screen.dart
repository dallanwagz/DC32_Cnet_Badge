import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/phone_access.dart';
import '../app/sound_connect.dart';
import '../protocol.dart';
import '../ui/components.dart';
import '../ui/tokens.dart';
import 'connect_screen.dart' show WaitingCard;

/// How this phone connects to the badge for music, through its own Bluetooth settings (AC4, AC5).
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
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      spacing: 10,
      children: <Widget>[
        for (final (i, step) in steps.indexed)
          MergeSemantics(
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.baseline,
              textBaseline: TextBaseline.alphabetic,
              children: [
                Text('${i + 1}', style: AppText.readout.copyWith(color: AppColors.muted)),
                const SizedBox(width: 14),
                Expanded(child: Text(step, style: AppText.body)),
              ],
            ),
          ),
      ],
    );
  }
}

/// "Try again" and "Let the badge call this phone", where they can do something (SPEC-PAIR K17, K20).
class _MoreWays extends StatelessWidget {
  const _MoreWays({required this.sound});

  final SoundConnect sound;

  @override
  Widget build(BuildContext context) => Wrap(alignment: WrapAlignment.center, children: <Widget>[
        // As wide as their words, so that both fit in one line where they can
        if (sound.canRetry)
          IntrinsicWidth(
              child: QuietButton(key: const Key('sound-retry-button'), label: 'Try again', onTap: sound.tryNow)),
        if (sound.canCall)
          IntrinsicWidth(
              child: QuietButton(
                  key: const Key('sound-call-button'), label: 'Let the badge call this phone', onTap: sound.callPhone)),
      ]);
}

/// A line that fills while the phone has time to connect. Nothing when the phone asks something, or with reduce motion.
class _WaitLine extends StatelessWidget {
  const _WaitLine({required this.sound});

  final SoundConnect sound;

  @override
  Widget build(BuildContext context) {
    final limit = sound.limit;
    if (limit == null || MediaQuery.disableAnimationsOf(context)) return const SizedBox(height: 3);
    return ExcludeSemantics(
      child: ClipRRect(
        borderRadius: BorderRadius.circular(2),
        child: TweenAnimationBuilder<double>(
          key: ValueKey<int>(sound.run),
          tween: Tween<double>(begin: 0, end: 1),
          duration: limit,
          builder: (context, value, _) => LinearProgressIndicator(
            value: value,
            minHeight: 3,
            color: AppColors.accent,
            backgroundColor: AppColors.surface2,
          ),
        ),
      ),
    );
  }
}

/// On Live, between the title and the modes. Compact, so that it is never below the fold (AC1).
class SoundPrompt extends StatelessWidget {
  const SoundPrompt({super.key, required this.phone, required this.sound});

  final PhonePort phone;
  final SoundConnect sound;

  @override
  Widget build(BuildContext context) {
    final phase = sound.phase;
    return Container(
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(color: AppColors.surface, borderRadius: BorderRadius.circular(20)),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Semantics(
            header: true,
            liveRegion: phase == SoundPhase.trying,
            child: Text(
              phase == SoundPhase.trying ? 'Connecting sound…' : 'Connect for sound',
              style: AppText.itemTitle,
            ),
          ),
          const SizedBox(height: 4),
          Text(switch (phase) {
            SoundPhase.trying => 'Your phone is making a second connection, for music.',
            SoundPhase.offer => 'Music needs a second connection to your badge.',
            SoundPhase.instructions when phone.isAndroid =>
              'Choose $badgeAdvertisedName in this phone’s Bluetooth settings, then play something.',
            SoundPhase.instructions =>
              'On this phone, go to Settings > Bluetooth, choose $badgeAdvertisedName, then play something.',
          }, style: AppText.secondary),
          if (phase == SoundPhase.trying) ...<Widget>[const SizedBox(height: 14), _WaitLine(sound: sound)],
          if (phase == SoundPhase.offer) ...<Widget>[
            const SizedBox(height: 10),
            PrimaryButton(
              key: const Key('connect-sound-button'),
              label: 'Connect sound',
              onTap: sound.tryNow,
              height: 44,
            ),
          ],
          if (phase == SoundPhase.instructions && phone.isAndroid) ...<Widget>[
            const SizedBox(height: 10),
            PrimaryButton(
              key: const Key('bluetooth-settings-button'),
              label: 'Open Bluetooth settings',
              onTap: phone.openBluetoothSettings,
              height: 44,
            ),
          ],
          if (sound.canRetry || sound.canCall) _MoreWays(sound: sound),
        ],
      ),
    );
  }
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
        child: ListenableBuilder(
          listenable: controller,
          builder: (context, _) => _body(context, phone, controller.sound),
        ),
      ),
    );
  }

  Widget _body(BuildContext context, PhonePort phone, SoundConnect sound) {
    final instructions = sound.phase == SoundPhase.instructions;
    return ReadableWidth(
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
                  Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: <Widget>[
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
                        child: Text(
                          instructions
                              ? 'The lights are yours now. Music needs its own connection, made in your phone’s settings.'
                              : 'The lights are yours now. Music needs its own connection.',
                          style: AppText.body.copyWith(color: AppColors.muted),
                        ),
                      ),
                      if (instructions) ...<Widget>[const SizedBox(height: 32), SoundSteps(phone: phone)],
                    ],
                  ),
                  const SizedBox(height: 32),
                  Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: <Widget>[
                      if (sound.phase != SoundPhase.offer || !controller.connected)
                        Semantics(
                          liveRegion: true,
                          child: WaitingCard(
                            !controller.connected
                                ? 'Reconnecting to your badge…'
                                : instructions
                                ? 'Waiting for your phone'
                                : 'Connecting sound…',
                          ),
                        ),
                      if (sound.phase == SoundPhase.trying) ...<Widget>[
                        const SizedBox(height: 14),
                        _WaitLine(sound: sound),
                      ],
                      if (sound.phase == SoundPhase.offer && controller.connected)
                        PrimaryButton(
                          key: const Key('connect-sound-button'),
                          label: 'Connect sound',
                          onTap: sound.tryNow,
                        ),
                      if (instructions && phone.isAndroid) ...<Widget>[
                        const SizedBox(height: 14),
                        PrimaryButton(
                          key: const Key('bluetooth-settings-button'),
                          label: 'Open Bluetooth settings',
                          onTap: phone.openBluetoothSettings,
                        ),
                      ],
                      if (sound.canRetry || sound.canCall) _MoreWays(sound: sound),
                      QuietButton(
                        key: const Key('skip-sound-button'),
                        label: 'Skip for now',
                        onTap: controller.skipSoundStep,
                      ),
                    ],
                  ),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }
}
