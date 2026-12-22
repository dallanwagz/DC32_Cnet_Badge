import 'dart:async';

import 'package:material_ui/material_ui.dart';

import '../badge_link.dart';
import '../protocol.dart';
import 'firmware_section.dart';

/// The LED modes of the badge, in settings order (P4 byte 1).
const List<String> ledModeNames = <String>[
  'Gradient',
  'Classic',
  'Rainbow',
  'Comets',
  'Spectrum',
  'Bass pulse',
  'Mirror',
];

/// Pad names in pad order (P4, P5).
const List<String> padNames = <String>[
  'Play',
  'Rwd',
  'Fwd',
  'VDn',
  'VUp',
  'Mute',
];

/// The badge screen: header from STATUS plus the Lights, Pads and Settings
/// tabs (A4).
class BadgeScreen extends StatefulWidget {
  const BadgeScreen({
    super.key,
    required this.link,
    required this.settings,
    this.firmwareLoader = loadBundledFirmware,
    this.otaSleep,
  });

  final BadgeLink link;

  /// Where the bundled firmware comes from (tests inject one).
  final BundledFirmwareLoader firmwareLoader;

  /// Tests inject a no-wait sleep for the update's pauses.
  final Future<void> Function(Duration)? otaSleep;

  /// SETTINGS value read before this screen was opened.
  final BadgeSettings settings;

  /// Minimum spacing between two SETTINGS writes while a slider is dragged.
  static const Duration writeThrottle = Duration(milliseconds: 300);

  /// SnackBar text shown when the badge refuses pairing during a write.
  static const String pairingRefusedMessage =
      'Pairing refused. Hold Play for 3 seconds and try again.';

  @override
  State<BadgeScreen> createState() => _BadgeScreenState();
}

class _BadgeScreenState extends State<BadgeScreen>
    with SingleTickerProviderStateMixin {
  /// Index of the Pads tab in the [TabBar].
  static const int padsTabIndex = 1;

  late TabController _tabController;
  late BadgeSettings _settings;

  BadgeStatus? _status;
  PadReadings? _pads;

  StreamSubscription<BadgeStatus>? _statusSub;
  StreamSubscription<PadReadings>? _padsSub;

  Timer? _throttleTimer;
  DateTime? _lastWrite;

  /// Serialises writes so the badge sees them in order.
  Future<void> _writeQueue = Future<void>.value();

  /// Sequence number of the newest enqueued write.
  int _enqueuedWrites = 0;

  @override
  void initState() {
    super.initState();
    _settings = widget.settings.copy();
    _tabController = TabController(length: 3, vsync: this);
    _tabController.addListener(_onTabChanged);
    _loadStatus();
    _statusSub = widget.link.statusUpdates().listen(
      (status) {
        if (!mounted) return;
        setState(() => _status = status);
      },
      onError: (Object error) {
        if (!mounted) return;
        _showSnack('$error');
      },
    );
    _syncPadsSubscription();
  }

  @override
  void dispose() {
    _throttleTimer?.cancel();
    _tabController.removeListener(_onTabChanged);
    _tabController.dispose();
    _statusSub?.cancel();
    _padsSub?.cancel();
    widget.link.disconnect();
    super.dispose();
  }

  Future<void> _loadStatus() async {
    try {
      final status = await widget.link.readStatus();
      if (!mounted) return;
      setState(() => _status = status);
    } catch (error) {
      if (!mounted) return;
      _showSnack('$error');
    }
  }

  // -------------------------------------------------------------------------
  // Pads subscription: only while the Pads tab is the selected one.
  // -------------------------------------------------------------------------

  void _onTabChanged() {
    if (!mounted) return;
    _syncPadsSubscription();
    setState(() {});
  }

  void _syncPadsSubscription() {
    final onPads = _tabController.index == padsTabIndex;
    if (onPads && _padsSub == null) {
      _padsSub = widget.link.padReadings().listen(
        (pads) {
          if (!mounted) return;
          setState(() => _pads = pads);
        },
        onError: (Object error) {
          if (!mounted) return;
          _showSnack('$error');
        },
      );
    } else if (!onPads && _padsSub != null) {
      _padsSub!.cancel();
      _padsSub = null;
      if (_pads != null) setState(() => _pads = null);
    }
  }

  // -------------------------------------------------------------------------
  // Writing settings
  // -------------------------------------------------------------------------

  /// Schedules a write of the whole SETTINGS value, at most one per
  /// [BadgeScreen.writeThrottle] while a slider is dragged.
  void _scheduleWrite() {
    if (_throttleTimer != null) return;
    final last = _lastWrite;
    final elapsed = last == null
        ? BadgeScreen.writeThrottle
        : DateTime.now().difference(last);
    final remaining = BadgeScreen.writeThrottle - elapsed;
    if (remaining <= Duration.zero) {
      _enqueueWrite();
    } else {
      _throttleTimer = Timer(remaining, () {
        _throttleTimer = null;
        if (!mounted) return;
        _enqueueWrite();
      });
    }
  }

  /// Writes immediately: used on slider release and on card taps.
  void _writeNow() {
    _throttleTimer?.cancel();
    _throttleTimer = null;
    _enqueueWrite();
  }

  void _enqueueWrite() {
    final settings = _settings.copy();
    final sequence = ++_enqueuedWrites;
    _lastWrite = DateTime.now();
    _writeQueue = _writeQueue.then((_) => _doWrite(settings, sequence));
  }

  Future<void> _doWrite(BadgeSettings settings, int sequence) async {
    try {
      final reported = await widget.link.writeSettings(settings);
      if (!mounted || sequence != _enqueuedWrites) return;
      setState(() => _settings = reported);
    } on PairingRefusedException {
      if (!mounted) return;
      _showSnack(BadgeScreen.pairingRefusedMessage);
    } catch (error) {
      if (!mounted) return;
      _showSnack('$error');
    }
  }

  void _updateSettings(void Function(BadgeSettings s) change) {
    setState(() => change(_settings));
  }

  /// Applies a discrete (non-dragged) change and writes it straight away.
  void _applyAndWrite(void Function(BadgeSettings s) change) {
    _updateSettings(change);
    _writeNow();
  }

  Future<void> _sendCommand(int command) async {
    try {
      await widget.link.sendCommand(command);
      return;
    } on PairingRefusedException {
      if (!mounted) return;
      _showSnack(BadgeScreen.pairingRefusedMessage);
    } catch (error) {
      if (!mounted) return;
      _showSnack('$error');
    }
  }

  Future<void> _resetToDefaults() async {
    final confirmed = await _confirm(
      title: 'Reset to defaults',
      message: 'Reset every setting on the badge to its default value?',
      confirmLabel: 'Reset',
    );
    if (confirmed != true || !mounted) return;
    await _sendCommand(commandResetSettings);
    if (!mounted) return;
    try {
      final settings = await widget.link.readSettings();
      if (!mounted) return;
      setState(() => _settings = settings);
    } on PairingRefusedException {
      if (!mounted) return;
      _showSnack(BadgeScreen.pairingRefusedMessage);
    } catch (error) {
      if (!mounted) return;
      _showSnack('$error');
    }
  }

  Future<void> _forgetAllPhones() async {
    final confirmed = await _confirm(
      title: 'Forget all phones',
      message: 'Forget every bonded phone? Every phone must pair again.',
      confirmLabel: 'Forget',
    );
    if (confirmed != true || !mounted) return;
    await _sendCommand(commandForgetAllPhones);
    if (!mounted) return;
    Navigator.of(context).pop();
  }

  Future<bool?> _confirm({
    required String title,
    required String message,
    required String confirmLabel,
  }) {
    return showDialog<bool>(
      context: context,
      builder: (context) => AlertDialog(
        title: Text(title),
        content: Text(message),
        actions: <Widget>[
          TextButton(
            key: const Key('dialog-cancel'),
            onPressed: () => Navigator.of(context).pop(false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            key: const Key('dialog-confirm'),
            onPressed: () => Navigator.of(context).pop(true),
            child: Text(confirmLabel),
          ),
        ],
      ),
    );
  }

  void _showSnack(String message) {
    ScaffoldMessenger.of(context)
        .showSnackBar(SnackBar(content: Text(message)));
  }

  // -------------------------------------------------------------------------
  // Header
  // -------------------------------------------------------------------------

  Widget _buildHeader() {
    final status = _status;
    return Padding(
      key: const Key('badge-header'),
      padding: const EdgeInsets.fromLTRB(16, 12, 16, 4),
      child: Wrap(
        spacing: 12,
        runSpacing: 6,
        children: <Widget>[
          const _HeaderChip(
            icon: Icons.bluetooth_connected,
            label: 'Connected',
          ),
          _HeaderChip(
            icon: Icons.headphones,
            label: status == null
                ? 'Audio: unknown'
                : (status.a2dpConnected
                      ? 'Audio: connected'
                      : 'Audio: waiting'),
          ),
          _HeaderChip(
            icon: Icons.play_arrow,
            label: status == null
                ? 'Playing: unknown'
                : (status.playing ? 'Playing' : 'Not playing'),
          ),
          _HeaderChip(
            icon: Icons.volume_off,
            label: status == null
                ? 'Muted: unknown'
                : (status.muted ? 'Muted' : 'Unmuted'),
          ),
          _HeaderChip(
            icon: Icons.volume_up,
            label: 'Volume ${status?.volume ?? 0}',
          ),
          if (status == null || !status.a2dpConnected || !status.playing)
            _HeaderChip(
              icon: Icons.pause_circle_filled,
              // STATUS[9] is the animation showing now, 0..7, also while cycling (SPEC-IDLE Q2)
              label: status != null && status.idleAnim < idleAnimationNames.length
                  ? 'Idle: ${idleAnimationNames[status.idleAnim]}'
                  : 'Idle',
            ),
        ],
      ),
    );
  }

  // -------------------------------------------------------------------------
  // Lights tab
  // -------------------------------------------------------------------------

  /// A slider bound to a settings field: dragging throttles writes, releasing
  /// writes at once.
  Widget _settingsSlider({
    required String label,
    required int value,
    required FieldLimits limits,
    required String valueText,
    required Key sliderKey,
    required void Function(BadgeSettings s, int v) apply,
    bool enabled = true,
    void Function(int v)? onChangedEnd,
  }) {
    return _LabelledSlider(
      label: label,
      value: value,
      limits: limits,
      valueText: valueText,
      sliderKey: sliderKey,
      onChanged: enabled
          ? (v) {
              _updateSettings((s) => apply(s, v));
              _scheduleWrite();
            }
          : null,
      onEnd: enabled
          ? (v) {
              if (onChangedEnd != null) onChangedEnd(v);
              _writeNow();
            }
          : null,
    );
  }

  Widget _buildLightsTab() {
    final settings = _settings;
    return ListView(
      key: const Key('lights-tab'),
      padding: const EdgeInsets.all(16),
      children: <Widget>[
        Wrap(
          spacing: 12,
          runSpacing: 12,
          children: <Widget>[
            // Only the modes this badge has (SPEC.md Y12); every firmware has the first four
            for (var i = 0; i < ledModeNames.length && i < (_status?.modes ?? 4); i++)
              _ModeCard(
                key: Key('mode-card-$i'),
                name: ledModeNames[i],
                selected: settings.mode == i,
                onTap: () => _applyAndWrite((s) => s.mode = i),
              ),
          ],
        ),
        const SizedBox(height: 16),
        _settingsSlider(
          label: SettingsLimits.brightness.label,
          value: settings.brightness,
          limits: SettingsLimits.brightness,
          valueText: '${settings.brightness}',
          sliderKey: const Key('brightness-slider'),
          apply: (s, v) => s.brightness = v,
        ),
        _settingsSlider(
          label: SettingsLimits.fallPxPerS.label,
          value: settings.fallPxPerS,
          limits: SettingsLimits.fallPxPerS,
          valueText: '${settings.fallPxPerS} px/s',
          sliderKey: const Key('fall-speed-slider'),
          apply: (s, v) => s.fallPxPerS = v,
        ),
        _settingsSlider(
          label: SettingsLimits.peakHold10ms.label,
          value: settings.peakHold10ms,
          limits: SettingsLimits.peakHold10ms,
          valueText: '${settings.peakHold10ms * 10} ms',
          sliderKey: const Key('peak-hold-slider'),
          apply: (s, v) => s.peakHold10ms = v,
        ),
        _settingsSlider(
          label: SettingsLimits.cometPxPerS.label,
          value: settings.cometPxPerS,
          limits: SettingsLimits.cometPxPerS,
          valueText: '${settings.cometPxPerS} px/s',
          sliderKey: const Key('comet-speed-slider'),
          apply: (s, v) => s.cometPxPerS = v,
        ),
        _settingsSlider(
          label: SettingsLimits.beatRatioX10.label,
          value: settings.beatRatioX10,
          limits: SettingsLimits.beatRatioX10,
          valueText: (settings.beatRatioX10 / 10).toStringAsFixed(1),
          sliderKey: const Key('beat-sensitivity-slider'),
          apply: (s, v) => s.beatRatioX10 = v,
        ),
        _settingsSlider(
          label: SettingsLimits.classicColor100ms.label,
          value: settings.classicColor100ms,
          limits: SettingsLimits.classicColor100ms,
          valueText:
              '${(settings.classicColor100ms / 10).toStringAsFixed(1)} s',
          sliderKey: const Key('classic-period-slider'),
          apply: (s, v) => s.classicColor100ms = v,
        ),
        const SizedBox(height: 24),
        const Text(
          'When no music is playing',
          style: TextStyle(fontSize: 18, fontWeight: FontWeight.bold),
        ),
        const SizedBox(height: 16),
        Wrap(
          spacing: 12,
          runSpacing: 12,
          children: <Widget>[
            for (var i = 0; i < idleAnimationNames.length; i++)
              _ModeCard(
                key: Key('idle-mode-card-$i'),
                name: idleAnimationNames[i],
                selected: settings.idleAnim == i,
                onTap: () => _applyAndWrite((s) => s.idleAnim = i),
              ),
            _ModeCard(
              key: const Key('idle-mode-card-cycle'),
              name: 'Cycle all',
              selected: settings.idleAnim == idleCycleAll,
              onTap: () => _applyAndWrite((s) => s.idleAnim = idleCycleAll),
            ),
          ],
        ),
        const SizedBox(height: 16),
        _settingsSlider(
          label: SettingsLimits.idleSpeedX10.label,
          value: settings.idleSpeedX10,
          limits: SettingsLimits.idleSpeedX10,
          valueText: '${(settings.idleSpeedX10 / 10).toStringAsFixed(1)}x',
          sliderKey: const Key('idle-speed-slider'),
          apply: (s, v) => s.idleSpeedX10 = v,
        ),
        _settingsSlider(
          label: SettingsLimits.idleCycleMin.label,
          value: settings.idleCycleMin,
          limits: SettingsLimits.idleCycleMin,
          valueText: '${settings.idleCycleMin} min',
          sliderKey: const Key('idle-cycle-min-slider'),
          apply: (s, v) => s.idleCycleMin = v,
          enabled: settings.idleAnim == idleCycleAll,
        ),
        _settingsSlider(
          label: SettingsLimits.idleBrightness.label,
          value: settings.idleBrightness,
          limits: SettingsLimits.idleBrightness,
          valueText: '${settings.idleBrightness}',
          sliderKey: const Key('idle-brightness-slider'),
          apply: (s, v) => s.idleBrightness = v,
        ),
      ],
    );
  }

  // -------------------------------------------------------------------------
  // Pads tab
  // -------------------------------------------------------------------------

  Widget _buildPadsTab() {
    final pads = _pads;
    final settings = _settings;
    return ListView(
      key: const Key('pads-tab'),
      padding: const EdgeInsets.all(16),
      children: <Widget>[
        for (var i = 0; i < padCount; i++) ...<Widget>[
          _PadRow(
            index: i,
            name: padNames[i],
            raw: pads == null ? 0 : pads.raw[i],
            pressed: pads != null && pads.pressed[i],
            threshold: settings.touchThreshold[i],
          ),
          _settingsSlider(
            label: '${padNames[i]} threshold',
            value: settings.touchThreshold[i],
            limits: SettingsLimits.touchThreshold,
            valueText: '${settings.touchThreshold[i]}',
            sliderKey: Key('pad-threshold-slider-$i'),
            apply: (s, v) => s.touchThreshold[i] = v,
          ),
          const Divider(),
        ],
        _settingsSlider(
          label: SettingsLimits.touchHysteresis.label,
          value: settings.touchHysteresis,
          limits: SettingsLimits.touchHysteresis,
          valueText: '${settings.touchHysteresis}',
          sliderKey: const Key('hysteresis-slider'),
          apply: (s, v) => s.touchHysteresis = v,
        ),
      ],
    );
  }

  // -------------------------------------------------------------------------
  // Settings tab
  // -------------------------------------------------------------------------

  Widget _buildSettingsTab() {
    final settings = _settings;
    return ListView(
      key: const Key('settings-tab'),
      padding: const EdgeInsets.all(16),
      children: <Widget>[
        _settingsSlider(
          label: SettingsLimits.volStep.label,
          value: settings.volStep,
          limits: SettingsLimits.volStep,
          valueText: '${settings.volStep}',
          sliderKey: const Key('volume-step-slider'),
          apply: (s, v) => s.volStep = v,
        ),
        const SizedBox(height: 16),
        OutlinedButton(
          key: const Key('reset-defaults-button'),
          onPressed: _resetToDefaults,
          child: const Text('Reset to defaults'),
        ),
        const SizedBox(height: 8),
        OutlinedButton(
          key: const Key('forget-phones-button'),
          onPressed: _forgetAllPhones,
          child: const Text('Forget all phones'),
        ),
        const SizedBox(height: 24),
        FirmwareSection(link: widget.link, loader: widget.firmwareLoader, sleep: widget.otaSleep),
      ],
    );
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(
        title: const Text('Badge'),
        bottom: TabBar(
          controller: _tabController,
          tabs: const <Widget>[
            Tab(text: 'Lights'),
            Tab(text: 'Pads'),
            Tab(text: 'Settings'),
          ],
        ),
      ),
      body: Column(
        children: <Widget>[
          _buildHeader(),
          Expanded(
            child: TabBarView(
              controller: _tabController,
              children: <Widget>[
                _buildLightsTab(),
                _buildPadsTab(),
                _buildSettingsTab(),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

// ---------------------------------------------------------------------------
// Small widgets
// ---------------------------------------------------------------------------

class _HeaderChip extends StatelessWidget {
  const _HeaderChip({required this.icon, required this.label});

  final IconData icon;
  final String label;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: <Widget>[
        Icon(icon, size: 18, color: theme.colorScheme.primary),
        const SizedBox(width: 4),
        Text(label, style: theme.textTheme.bodyMedium),
      ],
    );
  }
}

class _ModeCard extends StatelessWidget {
  const _ModeCard({
    super.key,
    required this.name,
    required this.selected,
    required this.onTap,
  });

  final String name;
  final bool selected;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    return InkWell(
      onTap: onTap,
      borderRadius: BorderRadius.circular(12),
      child: Container(
        width: 150,
        padding: const EdgeInsets.all(12),
        decoration: BoxDecoration(
          color: selected
              ? scheme.primaryContainer
              : scheme.surfaceContainerHighest,
          borderRadius: BorderRadius.circular(12),
          border: Border.all(
            color: selected ? scheme.primary : scheme.outlineVariant,
            width: selected ? 2 : 1,
          ),
        ),
        child: Row(
          children: <Widget>[
            Icon(
              selected ? Icons.radio_button_checked : Icons.radio_button_off,
              size: 18,
            ),
            const SizedBox(width: 8),
            Flexible(child: Text(name, overflow: TextOverflow.ellipsis)),
          ],
        ),
      ),
    );
  }
}

class _LabelledSlider extends StatelessWidget {
  const _LabelledSlider({
    required this.label,
    required this.value,
    required this.limits,
    required this.valueText,
    required this.sliderKey,
    required this.onChanged,
    required this.onEnd,
  });

  final String label;
  final int value;
  final FieldLimits limits;
  final String valueText;
  final Key sliderKey;
  /// Null disables the slider (for example minutes per animation unless Cycle all is chosen).
  final ValueChanged<int>? onChanged;
  final ValueChanged<int>? onEnd;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: <Widget>[
        Row(
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: <Widget>[Text(label), Text(valueText)],
        ),
        Slider(
          key: sliderKey,
          min: limits.min.toDouble(),
          max: limits.max.toDouble(),
          value: value.toDouble().clamp(
            limits.min.toDouble(),
            limits.max.toDouble(),
          ),
          onChanged: onChanged == null ? null : (v) => onChanged!(v.round()),
          onChangeEnd: onEnd == null ? null : (v) => onEnd!(v.round()),
        ),
      ],
    );
  }
}

class _PadRow extends StatelessWidget {
  const _PadRow({
    required this.index,
    required this.name,
    required this.raw,
    required this.pressed,
    required this.threshold,
  });

  final int index;
  final String name;
  final int raw;
  final bool pressed;
  final int threshold;

  /// Scale of the raw reading bars, in ADC counts.
  static const double rawScale = 120.0;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    final fraction = (raw.clamp(0, rawScale.toInt())) / rawScale;
    final markFraction = (threshold.clamp(0, rawScale.toInt())) / rawScale;
    return Row(
      children: <Widget>[
        SizedBox(width: 44, child: Text(name)),
        Expanded(
          child: SizedBox(
            height: 14,
            child: LayoutBuilder(
              builder: (context, constraints) {
                final width = constraints.maxWidth;
                return Stack(
                  children: <Widget>[
                    Container(
                      decoration: BoxDecoration(
                        color: scheme.surfaceContainerHighest,
                        borderRadius: BorderRadius.circular(4),
                      ),
                    ),
                    Container(
                      width: width * fraction,
                      decoration: BoxDecoration(
                        color: scheme.primary,
                        borderRadius: BorderRadius.circular(4),
                      ),
                    ),
                    Positioned(
                      left: (width * markFraction).clamp(0.0, width - 2),
                      top: 0,
                      bottom: 0,
                      child: Container(
                        key: Key('pad-threshold-mark-$index'),
                        width: 2,
                        color: scheme.tertiary,
                      ),
                    ),
                  ],
                );
              },
            ),
          ),
        ),
        const SizedBox(width: 8),
        SizedBox(
          width: 40,
          child: Text(
            '$raw',
            key: Key('pad-raw-$index'),
            textAlign: TextAlign.right,
          ),
        ),
        const SizedBox(width: 8),
        Container(
          key: Key('pad-pressed-$index'),
          width: 14,
          height: 14,
          decoration: BoxDecoration(
            shape: BoxShape.circle,
            color: pressed ? scheme.error : scheme.surfaceContainerHighest,
          ),
        ),
      ],
    );
  }
}
