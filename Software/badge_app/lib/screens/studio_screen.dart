import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../app/palettes.dart';
import '../app/presets.dart';
import '../protocol.dart';
import '../ui/catalog.dart';
import '../ui/components.dart';
import '../ui/icons.dart';
import '../ui/led_preview.dart';
import '../ui/led_views.dart';
import '../ui/sliders.dart';
import '../ui/tokens.dart';
import 'device_screen.dart' show openPage;
import 'home_shell.dart';
import 'palette_screen.dart';

/// Tuning: how the lights react to music, what they do without it, and saved looks.
class StudioScreen extends StatefulWidget {
  const StudioScreen({super.key, required this.controller});

  final BadgeController controller;

  @override
  State<StudioScreen> createState() => _StudioScreenState();
}

class _StudioScreenState extends State<StudioScreen> {
  late bool _idle = PageStorage.maybeOf(context)?.readState(context, identifier: 'studio-idle') as bool? ?? false;
  late final PreviewLedSource _preview = PreviewLedSource(settings: widget.controller.settings);
  late final List<PreviewLedSource> _idlePreviews = <PreviewLedSource>[
    for (var i = 0; i <= idleCycleAll; i++)
      PreviewLedSource(settings: widget.controller.settings, kind: PreviewKind.idle, warmUpMs: 2500),
  ];

  BadgeController get _c => widget.controller;

  void _setIdle(int index) {
    setState(() => _idle = index == 1);
    PageStorage.maybeOf(context)?.writeState(context, _idle, identifier: 'studio-idle');
  }

  Widget _slider(
    String key,
    String label,
    FieldLimits limits,
    int value,
    String Function(int) text,
    void Function(BadgeSettings s, int v) apply, {
    String? description,
    bool divider = true,
  }) =>
      LineSlider(
        key: Key(key),
        label: label,
        description: description,
        value: value,
        limits: limits,
        valueText: text,
        divider: divider,
        onChanged: (v) => _c.edit((s) => apply(s, v), done: false),
        onEnd: (v) => _c.edit((s) => apply(s, v)),
      );

  @override
  Widget build(BuildContext context) {
    final s = _c.settings;
    _preview
      ..settings = s
      ..kind = _idle ? PreviewKind.idle : PreviewKind.music;
    final live = _idle ? _c.idleShowing : _c.musicShowing;
    return ListView(
      key: const PageStorageKey<String>('studio'),
      padding: const EdgeInsets.only(top: 12, bottom: 24),
      children: <Widget>[
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: kSide),
          child: Row(children: <Widget>[
            Expanded(
              child: FittedBox(
                fit: BoxFit.scaleDown,
                alignment: Alignment.centerLeft,
                child: Semantics(header: true, child: const Text('Studio', style: AppText.display)),
              ),
            ),
            const SizedBox(width: 12),
            Segmented(labels: const <String>['Music', 'Idle'], index: _idle ? 1 : 0, onChanged: _setIdle),
          ]),
        ),
        Padding(
          padding: const EdgeInsets.fromLTRB(kSide, 24, kSide, 0),
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, spacing: 12, children: <Widget>[
            Wrap(alignment: WrapAlignment.spaceBetween, children: <Widget>[
              const Eyebrow('Preview'),
              if (live) const Eyebrow('Live on badge', color: AppColors.accent, header: false),
            ]),
            LedStrip(
              source: _preview,
              semanticLabel: '${_idle ? idleName(s.idleAnim) : modeInfo(s.mode).name} preview',
            ),
          ]),
        ),
        LinkGate(
          controller: _c,
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            if (_c.player.hasPalette) ..._paletteRail(s),
            if (_idle) ..._idleControls(s) else ..._musicControls(s),
            _presets(s),
          ]),
        ),
      ],
    );
  }

  // ---------------------------------------------------------------------------
  // The palette (SPEC-V3 A33): it colors the music modes and the idle animations
  // ---------------------------------------------------------------------------

  List<Widget> _paletteRail(BadgeSettings s) {
    final inUse = presetOf(s.activePalette), own = _c.ownPalette;
    return <Widget>[
      Padding(
        padding: const EdgeInsets.fromLTRB(kSide, 14, 12, 0),
        child: ConstrainedBox(
          constraints: const BoxConstraints(minHeight: 44),
          child: Row(children: <Widget>[
            const Expanded(child: Eyebrow('Palette')),
            if (inUse == null) QuietButton(key: const Key('palette-edit'), label: 'Edit', onTap: _editPalette),
          ]),
        ),
      ),
      SingleChildScrollView(
        key: const Key('palette-rail'),
        scrollDirection: Axis.horizontal,
        padding: const EdgeInsets.symmetric(horizontal: kSide),
        child: Row(crossAxisAlignment: CrossAxisAlignment.start, spacing: 14, children: <Widget>[
          for (final p in palettePresets)
            PaletteSwatch(
              key: Key('palette-${p.name}'),
              name: p.name,
              colors: p.stops.isEmpty ? originalColors : paletteColors(p.stops),
              selected: p == inUse,
              onTap: () => _c.choosePalette(p.stops),
            ),
          if (own.isEmpty)
            AddSwatch(
              key: const Key('palette-own'),
              label: 'Make your own palette',
              name: 'Yours',
              onTap: _editPalette,
            )
          else
            PaletteSwatch(
              key: const Key('palette-own'),
              name: 'Yours',
              colors: paletteColors(own),
              selected: inUse == null,
              onTap: () => _c.choosePalette(own),
            ),
        ]),
      ),
    ];
  }

  void _editPalette() => openPage<void>(
      context, PalettePage(controller: _c, kind: _idle ? PreviewKind.idle : PreviewKind.music));

  List<Widget> _musicControls(BadgeSettings s) => <Widget>[
        Padding(
          padding: const EdgeInsets.fromLTRB(kSide, 26, kSide, 0),
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            const Eyebrow('Feel'),
            const SizedBox(height: 6),
            _slider('fall-speed-slider', 'Fall speed', SettingsLimits.fallPxPerS, s.fallPxPerS, fallWord,
                (s, v) => s.fallPxPerS = v),
            _slider('peak-hold-slider', 'Peak hold', SettingsLimits.peakHold10ms, s.peakHold10ms, holdText,
                (s, v) => s.peakHold10ms = v),
            _slider('comet-speed-slider', 'Comet speed', SettingsLimits.cometPxPerS, s.cometPxPerS, cometWord,
                (s, v) => s.cometPxPerS = v),
            _slider('beat-sensitivity-slider', 'Beat sensitivity', SettingsLimits.beatRatioX10, s.beatRatioX10,
                beatWord, (s, v) => s.beatRatioX10 = v,
                description: _c.player.hasBeatFlash
                    ? 'What counts as a beat for Comets and Beat flash'
                    : 'What counts as a beat for Comets'),
            _slider('classic-period-slider', 'New color every', SettingsLimits.classicColor100ms,
                s.classicColor100ms, (v) => seconds(v / 10), (s, v) => s.classicColor100ms = v,
                description: 'For the Classic mode', divider: _c.player.hasBeatFlash),
            if (_c.player.hasBeatFlash)
              SwitchRow(
                key: const Key('beat-flash-switch'),
                label: 'Beat flash',
                description: 'The top light pops white on the beat. Comets and Bass pulse already show it.',
                on: s.beatFlash,
                onChanged: (on) => _c.edit((s) => s.beatFlash = on),
              ),
          ]),
        ),
      ];

  List<Widget> _idleControls(BadgeSettings s) => <Widget>[
        Padding(
          padding: const EdgeInsets.fromLTRB(kSide, 28, kSide, 0),
          child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
            const Eyebrow('When nothing is playing'),
            const SizedBox(height: 12),
            LedDotsClock(
              child: Column(spacing: 10, children: <Widget>[
                for (var row = 0; row < 3; row++)
                  Row(spacing: 10, children: <Widget>[
                    for (var i = row * 3; i < row * 3 + 3; i++) Expanded(child: _idleCard(s, i)),
                  ]),
              ]),
            ),
            const SizedBox(height: 26),
            const Eyebrow('Feel'),
            const SizedBox(height: 6),
            _slider('idle-speed-slider', 'Speed', SettingsLimits.idleSpeedX10, s.idleSpeedX10, speedText,
                (s, v) => s.idleSpeedX10 = v),
            if (s.idleAnim == idleCycleAll)
              _slider('idle-cycle-min-slider', 'Change every', SettingsLimits.idleCycleMin, s.idleCycleMin,
                  minutesText, (s, v) => s.idleCycleMin = v),
            _slider('idle-brightness-slider', 'Idle brightness', SettingsLimits.idleBrightness, s.idleBrightness,
                percentOf255, (s, v) => s.idleBrightness = v,
                description: 'On top of the main brightness', divider: false),
          ]),
        ),
      ];

  Widget _idleCard(BadgeSettings s, int i) {
    final cycle = i == idleCycleAll;
    final selected = s.idleAnim == i;
    // Full brightness and normal speed, so every card can be told apart whatever the sliders say.
    _idlePreviews[i].settings = BadgeSettings(
        idleAnim: cycle ? (_c.status?.idleAnim ?? 0) : i, paletteStops: s.paletteStops, palette: s.palette);
    return SelectCard(
      key: Key(cycle ? 'idle-mode-card-cycle' : 'idle-mode-card-$i'),
      name: idleName(i),
      selected: selected,
      onTap: () => _c.edit((s) => s.idleAnim = i),
      top: DecoratedBox(
        decoration: BoxDecoration(
            color: selected ? AppColors.ink : null, borderRadius: BorderRadius.circular(6)),
        child: Padding(
          padding: EdgeInsets.all(selected ? 3 : 0),
          child: FittedBox(fit: BoxFit.scaleDown, child: LedDots(source: _idlePreviews[i])),
        ),
      ),
    );
  }

  // ---------------------------------------------------------------------------
  // Presets (S2, M9)
  // ---------------------------------------------------------------------------

  Widget _presets(BadgeSettings s) => Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
        Padding(
          padding: const EdgeInsets.fromLTRB(kSide, 14, 12, 0),
          child: ConstrainedBox(
            constraints: const BoxConstraints(minHeight: 44),
            child: Row(children: <Widget>[
              const Expanded(child: Eyebrow('Your presets')),
              if (_c.presets.isNotEmpty)
                QuietButton(key: const Key('presets-edit'), label: 'Edit', onTap: _editPresets),
            ]),
          ),
        ),
        SingleChildScrollView(
          scrollDirection: Axis.horizontal,
          padding: const EdgeInsets.symmetric(horizontal: kSide),
          child: Row(spacing: 10, children: <Widget>[
            for (final p in _c.presets)
              ModeCard(
                key: Key('preset-${p.name}'),
                name: p.name,
                dots: modeInfo(p.values['mode'] ?? 0).dots,
                selected: _c.presetMatches(p),
                onTap: () => _c.applyPreset(p),
              ),
            Pressable(
              key: const Key('preset-save'),
              label: 'Save these lights as a preset',
              onTap: _savePreset,
              child: Container(
                width: 112,
                height: 92,
                padding: const EdgeInsets.all(14),
                decoration: BoxDecoration(
                    border: Border.all(color: AppColors.line, width: 1.5), borderRadius: BorderRadius.circular(18)),
                child: const Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: <Widget>[
                    AppIconView(AppIcon.plus, size: 20),
                    Flexible(child: FittedBox(fit: BoxFit.scaleDown, child: Text('Save', style: AppText.itemTitle))),
                  ],
                ),
              ),
            ),
          ]),
        ),
      ]);

  Future<void> _savePreset() async {
    final name = await showModalBottomSheet<String>(
      context: context,
      isScrollControlled: true,
      builder: (_) => _PresetNameSheet(taken: <String>{for (final p in _c.presets) p.name}),
    );
    if (name != null) _c.savePreset(name);
  }

  void _editPresets() => showModalBottomSheet<void>(
        context: context,
        isScrollControlled: true,
        builder: (context) => ListenableBuilder(
          listenable: _c,
          builder: (context, _) => SafeArea(
            child: SingleChildScrollView(
              padding: const EdgeInsets.fromLTRB(kSide, 0, kSide, 16),
              child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
                Semantics(header: true, child: const Text('Your presets', style: AppText.cardTitle)),
                const SizedBox(height: 8),
                if (_c.presets.isEmpty)
                  Padding(
                    padding: const EdgeInsets.symmetric(vertical: 18),
                    child: Text('Nothing saved.', style: AppText.body.copyWith(color: AppColors.muted)),
                  ),
                for (final LightingPreset p in _c.presets)
                  AppRow(
                    label: p.name,
                    description: modeInfo(p.values['mode'] ?? 0).name,
                    trailing: QuietButton(
                      key: Key('preset-delete-${p.name}'),
                      label: 'Delete',
                      color: AppColors.danger,
                      onTap: () => _c.deletePreset(p),
                    ),
                  ),
                const SizedBox(height: 16),
                PrimaryButton(label: 'Done', onTap: () => Navigator.of(context).pop()),
              ]),
            ),
          ),
        ),
      );
}

class _PresetNameSheet extends StatefulWidget {
  const _PresetNameSheet({required this.taken});

  final Set<String> taken;

  @override
  State<_PresetNameSheet> createState() => _PresetNameSheetState();
}

class _PresetNameSheetState extends State<_PresetNameSheet> {
  final TextEditingController _name = TextEditingController();

  @override
  void dispose() {
    _name.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => SafeArea(
        child: SingleChildScrollView(
          padding: EdgeInsets.fromLTRB(kSide, 0, kSide, 16 + MediaQuery.viewInsetsOf(context).bottom),
          child: ValueListenableBuilder<TextEditingValue>(
            valueListenable: _name,
            builder: (context, value, _) {
              final name = value.text.trim();
              final replaces = widget.taken.contains(name);
              void save() => Navigator.of(context).pop(name);
              return Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
                Semantics(header: true, child: const Text('Save these lights', style: AppText.cardTitle)),
                const SizedBox(height: 8),
                Text('Keeps the mode, the idle animation and how they feel.',
                    style: AppText.body.copyWith(color: AppColors.muted)),
                const SizedBox(height: 20),
                TextField(
                  key: const Key('preset-name'),
                  controller: _name,
                  autofocus: true,
                  maxLength: 20,
                  textCapitalization: TextCapitalization.sentences,
                  textInputAction: TextInputAction.done,
                  onSubmitted: (_) => name.isEmpty ? null : save(),
                  style: AppText.label,
                  decoration: InputDecoration(
                    counterText: '',
                    labelText: 'Name',
                    labelStyle: AppText.label.copyWith(color: AppColors.muted),
                    floatingLabelStyle: AppText.label.copyWith(color: AppColors.muted),
                    filled: true,
                    fillColor: AppColors.surface2,
                    border: OutlineInputBorder(borderRadius: BorderRadius.circular(18), borderSide: BorderSide.none),
                  ),
                ),
                const SizedBox(height: 16),
                PrimaryButton(
                  key: const Key('preset-name-save'),
                  label: replaces ? 'Replace “$name”' : 'Save',
                  onTap: name.isEmpty ? null : save,
                ),
              ]);
            },
          ),
        ),
      );
}
