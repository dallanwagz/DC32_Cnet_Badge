import 'dart:math' as math;

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/player.dart';
import '../protocol.dart';
import '../ui/badge_illustration.dart';
import '../ui/catalog.dart';
import '../ui/components.dart';
import '../ui/icons.dart';
import '../ui/led_preview.dart';
import '../ui/sliders.dart';
import '../ui/tokens.dart';
import 'home_shell.dart';
import 'sound_screen.dart';

/// Home: the badge with its lights, the music mode, brightness and what the badge is doing.
class LiveScreen extends StatefulWidget {
  const LiveScreen({super.key, required this.controller});

  final BadgeController controller;

  @override
  State<LiveScreen> createState() => _LiveScreenState();
}

class _LiveScreenState extends State<LiveScreen> {
  late final PreviewLedSource _preview = PreviewLedSource(settings: widget.controller.settings);

  /// Shows eight unlit pixels: nothing is ever pushed.
  final BadgeFrameSource _dark = BadgeFrameSource();

  // N21, P6: frames only while this screen can be seen
  late final AppLifecycleListener _lifecycle =
      AppLifecycleListener(onHide: () => _watch(false), onShow: () => _watch(true));
  bool _watching = false;

  void _watch(bool on) {
    if (on == _watching) return;
    _watching = on;
    on ? widget.controller.player.watchFrames() : widget.controller.player.unwatchFrames();
  }

  @override
  void initState() {
    super.initState();
    _lifecycle;
    _watch(true);
    _lookForSound();
  }

  /// The prompt for audio has been on this screen (AC3).
  bool _prompted = false;

  void _lookForSound() {
    final status = widget.controller.status;
    if (status == null) return;
    if (!status.a2dpConnected) {
      _prompted = true;
    } else if (_prompted && widget.controller.connected) {
      _prompted = false;
      HapticFeedback.successNotification();
    }
  }

  /// Runs on every change of the controller.
  @override
  void didUpdateWidget(LiveScreen old) {
    super.didUpdateWidget(old);
    _lookForSound();
  }

  @override
  void dispose() {
    _watch(false);
    _lifecycle.dispose();
    super.dispose();
  }

  String _eyebrow(BadgeStatus? s, {required bool idle}) {
    final c = widget.controller;
    if (!c.connected || s == null) return 'Not connected';
    if (c.lightsSwitchedOff) return 'Switched off';
    if (c.lightsResting) return 'Resting';
    if (idle) return 'Live · Idle';
    if (!s.a2dpConnected) return 'No music';
    if (s.muted) return 'Muted';
    return s.playing ? 'Live · Music' : 'Paused';
  }

  String _sound(BadgeStatus? s) {
    if (s == null) return '…';
    final volume = s.muted ? 'Muted' : 'Volume ${volumePercent(s.volume)}';
    return '${s.playing ? 'Playing' : 'Paused'} · $volume';
  }

  static bool _narrow(BuildContext context) => MediaQuery.sizeOf(context).width < 360;

  /// Small enough for all of the prompt to be above the fold, also with large text on small phones (AC1).
  static double _promptWidth(BuildContext context) {
    final largeText = MediaQuery.textScalerOf(context).scale(1) - 1;
    return math.max(120, (_narrow(context) ? 230 : 256) - 330 * math.max(0, largeText));
  }

  @override
  Widget build(BuildContext context) {
    final c = widget.controller;
    final settings = c.settings;
    final status = c.status;
    final player = c.player;
    _preview.settings = settings;
    final mode = modeInfo(settings.mode);
    // P7: with the badge's own frames the words follow what the lights show
    final idle = player.framesLive && c.idleShowing && status != null;
    final off = c.lightsSwitchedOff;
    final dark = off || c.lightsResting;
    final title = off
        ? 'Lights off'
        : (dark ? 'Lights resting' : (idle ? shownIdleName(status.idleAnim) : mode.name));
    final note = off
        ? 'Use the same pad again to bring them back, or change a setting here.'
        : (dark
            ? 'Touch a pad or play music to wake them.'
            : (idle ? 'Your lights while nothing is playing.' : null));
    final audio = status != null && status.a2dpConnected;
    final prompt = status != null && !audio;
    final narrow = _narrow(context);
    final card = audio && (player.hasTransport || player.hasNowPlaying);
    return ListView(
      key: const PageStorageKey<String>('live'),
      padding: const EdgeInsets.only(bottom: 16),
      children: <Widget>[
        Padding(
          padding: const EdgeInsets.fromLTRB(kSide, 4, kSide, 0),
          child: SizedBox(
            height: 44,
            child: Row(mainAxisAlignment: MainAxisAlignment.spaceBetween, children: <Widget>[
              const Eyebrow('Fony Bitman', header: false),
              LinkChip(
                look: switch (c.linkState) {
                  LinkState.connected => LinkLook.connected,
                  LinkState.reconnecting => LinkLook.reconnecting,
                  LinkState.offline => LinkLook.offline,
                },
                onTap: c.connected ? null : c.lookForBadges,
              ),
            ]),
          ),
        ),
        Padding(
          padding: EdgeInsets.fromLTRB(kSide, prompt ? 8 : 12, kSide, 0),
          child: Align(
            heightFactor: 1,
            // Smaller while the prompt needs the room (AC1)
            child: AnimatedContainer(
              duration: motion(context),
              curve: kEase,
              constraints: BoxConstraints(maxWidth: prompt ? _promptWidth(context) : 520),
              child: BadgeIllustration(
                leds: dark ? _dark : (player.framesLive ? player.frames : _preview),
                playing: c.connected && audio && status.playing,
                compact: prompt,
                semanticLabel: dark
                    ? 'Your badge. The badge lights are off'
                    : 'Your badge. $title on its lights. ${idle ? '' : mode.description}',
              ),
            ),
          ),
        ),
        Padding(
          padding: EdgeInsets.fromLTRB(kSide, prompt ? 12 : 18, kSide, 0),
          child: AnimatedSwitcher(
            duration: motion(context),
            switchInCurve: kEase,
            layoutBuilder: (current, previous) =>
                Stack(alignment: Alignment.topLeft, children: <Widget>[...previous, ?current]),
            child: Column(
              key: ValueKey<String>(title),
              crossAxisAlignment: CrossAxisAlignment.start,
              children: <Widget>[
                Eyebrow(_eyebrow(status, idle: idle), color: AppColors.accent, header: false),
                const SizedBox(height: 6),
                FittedBox(
                  fit: BoxFit.scaleDown,
                  child:
                      Semantics(header: true, child: Text(title,
                          key: const Key('hero-title'), style: prompt && narrow ? AppText.cardTitle : AppText.hero)),
                ),
                if (note != null && !prompt)
                  Padding(padding: const EdgeInsets.only(top: 4), child: Text(note, style: AppText.secondary)),
              ],
            ),
          ),
        ),
        LinkGate(
          controller: c,
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            _Swap(
              child: prompt
                  ? Padding(
                      key: const Key('sound-prompt'),
                      padding: const EdgeInsets.fromLTRB(kSide, 16, kSide, 0),
                      child: SoundPrompt(phone: c.access.port, sound: c.sound),
                    )
                  : const SizedBox.shrink(key: Key('no-prompt')),
            ),
            AnimatedPadding(
              duration: motion(context),
              curve: kEase,
              padding: EdgeInsets.fromLTRB(kSide, prompt ? 20 : 24, kSide, 12),
              child: const Eyebrow('Mode'),
            ),
            SingleChildScrollView(
              key: const PageStorageKey<String>('mode-rail'),
              scrollDirection: Axis.horizontal,
              padding: const EdgeInsets.symmetric(horizontal: kSide),
              child: Row(spacing: 10, children: <Widget>[
                for (var i = 0; i < visibleModeCount(status); i++)
                  ModeCard(
                    key: Key('mode-card-$i'),
                    name: musicModes[i].name,
                    dots: musicModes[i].dots,
                    selected: settings.mode == i,
                    onTap: () => c.edit((s) => s.mode = i),
                  ),
              ]),
            ),
            AnimatedPadding(
              duration: motion(context),
              curve: kEase,
              padding: EdgeInsets.fromLTRB(kSide, prompt ? 16 : 20, kSide, 0),
              child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
                FillSlider(
                  key: const Key('brightness-slider'),
                  label: 'Brightness',
                  value: settings.brightness,
                  limits: SettingsLimits.brightness,
                  valueText: percentOf255,
                  onChanged: (v) => c.edit((s) => s.brightness = v, done: false),
                  onEnd: (v) => c.edit((s) => s.brightness = v),
                ),
                _Swap(
                  child: Column(key: ValueKey<bool>(audio), children: <Widget>[
                    if (audio && player.hasVolume)
                      Padding(
                        padding: const EdgeInsets.only(top: 12),
                        child: VolumeRow(player: player, status: status),
                      ),
                    if (card)
                      Padding(
                        padding: const EdgeInsets.only(top: 12),
                        child: NowPlayingRow(player: player, status: status),
                      ),
                  ]),
                ),
                const SizedBox(height: 6),
                if (!prompt && !(card && player.hasTransport && player.hasVolume)) AppRow(label: 'Sound', value: _sound(status)),
                AppRow(
                  label: 'When idle',
                  // STATUS[9] is the animation showing now, also while cycling (SPEC-IDLE Q2)
                  value: idleName(status?.idleAnim ?? settings.idleAnim),
                  divider: false,
                ),
              ]),
            ),
          ]),
        ),
      ],
    );
  }
}

/// Fades between children with different keys while the height follows (AC3).
class _Swap extends StatelessWidget {
  const _Swap({required this.child});

  final Widget child;

  @override
  Widget build(BuildContext context) {
    final fade = AnimatedSwitcher(
      duration: motion(context),
      switchInCurve: kEase,
      layoutBuilder: (current, previous) => Stack(alignment: Alignment.topCenter, clipBehavior: Clip.none, children: <Widget>[
        // The one that leaves neither takes touches nor keeps the height.
        for (final p in previous) Positioned(left: 0, right: 0, top: 0, child: IgnorePointer(child: p)),
        ?current,
      ]),
      child: child,
    );
    if (reduceMotion(context)) return fade;
    return AnimatedSize(duration: motion(context), curve: kEase, alignment: Alignment.topCenter, child: fade);
  }
}

/// Volume and mute (P3, P4).
class VolumeRow extends StatelessWidget {
  const VolumeRow({super.key, required this.player, required this.status});

  final PlayerSync player;
  final BadgeStatus status;

  static const FieldLimits _limits = FieldLimits(0, maxVolume, 64, 'Volume');

  @override
  Widget build(BuildContext context) {
    final muted = status.muted;
    return Row(spacing: 12, children: <Widget>[
      Expanded(
        child: FillSlider(
          key: const Key('volume-slider'),
          label: 'Volume',
          value: player.volume(status.volume),
          limits: _limits,
          valueText: volumePercent,
          fill: AppColors.surface2,
          onFill: AppColors.text,
          onChanged: (v) => player.setVolume(v, done: false),
          onEnd: (v) => player.setVolume(v, done: true),
        ),
      ),
      Pressable(
        key: const Key('mute-button'),
        label: muted ? 'Unmute' : 'Mute',
        onTap: player.toggleMute,
        child: Container(
          width: 64,
          height: 64,
          alignment: Alignment.center,
          decoration: BoxDecoration(color: AppColors.surface, borderRadius: BorderRadius.circular(20)),
          child: AppIconView(muted ? AppIcon.muted : AppIcon.volume,
              color: muted ? AppColors.accent : AppColors.text),
        ),
      ),
    ]);
  }
}

/// Title, artist and transport buttons (P5).
class NowPlayingRow extends StatelessWidget {
  const NowPlayingRow({super.key, required this.player, required this.status});

  final PlayerSync player;
  final BadgeStatus status;

  Widget _button(String key, String label, AppIcon icon, VoidCallback onTap) => Pressable(
        key: Key(key),
        label: label,
        onTap: onTap,
        child: SizedBox.square(dimension: 44, child: Center(child: AppIconView(icon, size: 20))),
      );

  @override
  Widget build(BuildContext context) {
    final track = player.track;
    final texts = <String>[
      for (final t in <String>[track.title, track.artist, track.album])
        if (t.isNotEmpty) t,
    ];
    return Container(
      constraints: const BoxConstraints(minHeight: 68),
      padding: const EdgeInsets.fromLTRB(20, 12, 8, 12),
      decoration: BoxDecoration(color: AppColors.surface, borderRadius: BorderRadius.circular(20)),
      child: Row(children: <Widget>[
        Expanded(
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: <Widget>[
            Text(texts.isEmpty ? (status.playing ? 'Playing' : 'Paused') : texts.first,
                key: const Key('track-title'), maxLines: 1, overflow: TextOverflow.ellipsis, style: AppText.itemTitle),
            if (texts.length > 1)
              Text(texts[1], maxLines: 1, overflow: TextOverflow.ellipsis, style: AppText.secondary),
          ]),
        ),
        if (player.hasTransport) ...<Widget>[
          _button('previous-button', 'Previous track', AppIcon.rewind, player.previous),
          _button('play-button', status.playing ? 'Pause' : 'Play', status.playing ? AppIcon.pause : AppIcon.play,
              player.playPause),
          _button('next-button', 'Next track', AppIcon.forward, player.next),
        ],
      ]),
    );
  }
}
