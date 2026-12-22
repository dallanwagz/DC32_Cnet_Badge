import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/extras.dart';
import '../protocol.dart';
import '../ui/catalog.dart';
import '../ui/components.dart';
import '../ui/icons.dart';
import '../ui/led_preview.dart';
import '../ui/led_views.dart';
import '../ui/sliders.dart';
import '../ui/tokens.dart';
import 'home_shell.dart';

/// Home: the LED meter, the music mode, brightness and what the badge is doing.
class LiveScreen extends StatefulWidget {
  const LiveScreen({super.key, required this.controller});

  final BadgeController controller;

  @override
  State<LiveScreen> createState() => _LiveScreenState();
}

class _LiveScreenState extends State<LiveScreen> {
  late final PreviewLedSource _preview = PreviewLedSource(settings: widget.controller.settings);

  String _eyebrow(BadgeStatus? s) {
    final c = widget.controller;
    if (!c.connected || s == null) return 'Not connected';
    if (!s.a2dpConnected) return 'No music';
    if (s.muted) return 'Muted';
    return s.playing ? 'Live · Music' : 'Paused';
  }

  String _sound(BadgeStatus? s) {
    if (s == null) return '…';
    if (!s.a2dpConnected) return 'No phone playing';
    final volume = s.muted ? 'Muted' : 'Volume ${volumePercent(s.volume)}';
    return '${s.playing ? 'Playing' : 'Paused'} · $volume';
  }

  @override
  Widget build(BuildContext context) {
    final c = widget.controller;
    final settings = c.settings;
    final status = c.status;
    final extras = c.extras;
    _preview.settings = settings;
    final mode = modeInfo(settings.mode);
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
          padding: const EdgeInsets.fromLTRB(kSide, 20, kSide, 0),
          child: Row(crossAxisAlignment: CrossAxisAlignment.end, children: <Widget>[
            Expanded(
              child: AnimatedSwitcher(
                duration: motion(context),
                switchInCurve: kEase,
                layoutBuilder: (current, previous) =>
                    Stack(alignment: Alignment.bottomLeft, children: <Widget>[...previous, ?current]),
                child: Padding(
                  key: ValueKey<int>(settings.mode),
                  padding: const EdgeInsets.only(right: 16, bottom: 4),
                  child: Column(crossAxisAlignment: CrossAxisAlignment.start, spacing: 10, children: <Widget>[
                    Eyebrow(_eyebrow(status), color: AppColors.accent, header: false),
                    FittedBox(
                      fit: BoxFit.scaleDown,
                      child: Semantics(
                          header: true, child: Text(mode.name, key: const Key('hero-title'), style: AppText.hero)),
                    ),
                    ConstrainedBox(
                      constraints: const BoxConstraints(maxWidth: 190),
                      child: Text(mode.description, style: AppText.secondary),
                    ),
                  ]),
                ),
              ),
            ),
            LedMeter(source: extras.liveFrames ?? _preview, semanticLabel: '${mode.name} on the badge lights'),
          ]),
        ),
        LinkGate(
          controller: c,
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            const Padding(padding: EdgeInsets.fromLTRB(kSide, 30, kSide, 12), child: Eyebrow('Mode')),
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
            Padding(
              padding: const EdgeInsets.fromLTRB(kSide, 28, kSide, 0),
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
                if (extras.volume case final volume? when status != null)
                  Padding(
                    padding: const EdgeInsets.only(top: 12),
                    child: VolumeRow(volume: volume, status: status),
                  ),
                if (extras.transport case final transport?)
                  Padding(padding: const EdgeInsets.only(top: 12), child: NowPlayingRow(transport: transport)),
                const SizedBox(height: 6),
                AppRow(label: 'Sound', value: _sound(status)),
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

/// Volume and mute, only with firmware that lets the app set them (U5).
class VolumeRow extends StatefulWidget {
  const VolumeRow({super.key, required this.volume, required this.status});

  final VolumeControl volume;
  final BadgeStatus status;

  @override
  State<VolumeRow> createState() => _VolumeRowState();
}

class _VolumeRowState extends State<VolumeRow> {
  /// The finger's value; null when the badge's own value is shown.
  int? _dragged;

  static const FieldLimits _limits = FieldLimits(0, 127, 64, 'Volume');

  @override
  void didUpdateWidget(VolumeRow old) {
    super.didUpdateWidget(old);
    if (old.status.volume != widget.status.volume && !_dragging) _dragged = null;
  }

  bool _dragging = false;

  @override
  Widget build(BuildContext context) {
    final muted = widget.status.muted;
    return Row(spacing: 12, children: <Widget>[
      Expanded(
        child: FillSlider(
          key: const Key('volume-slider'),
          label: 'Volume',
          value: _dragged ?? widget.status.volume.clamp(0, 127),
          limits: _limits,
          valueText: volumePercent,
          fill: AppColors.surface2,
          onFill: AppColors.text,
          onChanged: (v) {
            setState(() {
              _dragging = true;
              _dragged = v;
            });
            widget.volume.setVolume(v, done: false);
          },
          onEnd: (v) {
            _dragging = false;
            widget.volume.setVolume(v, done: true);
          },
        ),
      ),
      Pressable(
        key: const Key('mute-button'),
        label: muted ? 'Unmute' : 'Mute',
        onTap: () => widget.volume.setMuted(!muted),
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

/// Title, artist and transport buttons, only with firmware that reports them (U5).
class NowPlayingRow extends StatelessWidget {
  const NowPlayingRow({super.key, required this.transport});

  final Transport transport;

  Widget _button(String label, AppIcon icon, VoidCallback onTap) => Pressable(
        label: label,
        onTap: onTap,
        child: SizedBox.square(dimension: 44, child: Center(child: AppIconView(icon, size: 20))),
      );

  @override
  Widget build(BuildContext context) => Container(
        padding: const EdgeInsets.fromLTRB(20, 12, 8, 12),
        decoration: BoxDecoration(color: AppColors.surface, borderRadius: BorderRadius.circular(20)),
        child: Row(children: <Widget>[
          Expanded(
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: <Widget>[
              Text(transport.title, maxLines: 1, overflow: TextOverflow.ellipsis, style: AppText.itemTitle),
              Text(transport.artist, maxLines: 1, overflow: TextOverflow.ellipsis, style: AppText.secondary),
            ]),
          ),
          _button('Previous track', AppIcon.rewind, transport.previous),
          _button('Play or pause', AppIcon.play, transport.playPause),
          _button('Next track', AppIcon.forward, transport.next),
        ]),
      );
}
