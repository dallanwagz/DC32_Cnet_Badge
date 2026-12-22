/// "Badge firmware" in the Settings tab, and the update screen (SPEC-OTA V2, V3, G9, G10).
library;

import 'dart:convert';
import 'dart:typed_data';

import 'package:flutter/services.dart' show rootBundle;
import 'package:material_ui/material_ui.dart';

import '../badge_link.dart';
import '../ota_updater.dart';
import '../protocol.dart';

/// The firmware this app build carries (V1).
class BundledFirmware {
  final Uint8List image;
  final FirmwareManifest manifest;

  const BundledFirmware(this.image, this.manifest);
}

typedef BundledFirmwareLoader = Future<BundledFirmware?> Function();

/// Loads assets/firmware/badge.bin and badge.json; null when the app was built without them.
Future<BundledFirmware?> loadBundledFirmware() async {
  try {
    final json = await rootBundle.loadString('assets/firmware/badge.json');
    final data = await rootBundle.load('assets/firmware/badge.bin');
    return BundledFirmware(
      data.buffer.asUint8List(data.offsetInBytes, data.lengthInBytes),
      FirmwareManifest.fromJson(jsonDecode(json) as Map<String, dynamic>),
    );
  } catch (_) {
    return null;
  }
}

class FirmwareSection extends StatefulWidget {
  const FirmwareSection({super.key, required this.link, this.loader = loadBundledFirmware, this.sleep});

  final BadgeLink link;
  final BundledFirmwareLoader loader;

  /// Injected by tests so the update's waits do not take real time.
  final Future<void> Function(Duration)? sleep;

  @override
  State<FirmwareSection> createState() => _FirmwareSectionState();
}

class _FirmwareSectionState extends State<FirmwareSection> {
  BadgeInfo? _info;
  BundledFirmware? _bundle;
  String? _problem;
  bool _loading = true;

  @override
  void initState() {
    super.initState();
    _refresh();
  }

  Future<void> _refresh() async {
    setState(() => _loading = true);
    String? problem;
    BadgeInfo? info;
    try {
      info = await widget.link.readInfo();
    } on OtaUnavailableException {
      problem = OtaUnavailableException.help;
    } catch (e) {
      problem = 'Could not read the badge\'s firmware version: $e';
    }
    final bundle = await widget.loader();
    if (!mounted) return;
    setState(() {
      _info = info;
      _bundle = bundle;
      _problem = problem;
      _loading = false;
    });
  }

  Future<void> _start({required bool reinstall}) async {
    final bundle = _bundle;
    if (bundle == null) return;
    final ok = await showDialog<bool>(
      context: context,
      builder: (context) => AlertDialog(
        title: Text(reinstall ? 'Reinstall firmware?' : 'Update badge firmware?'),
        content: Text('Install ${bundle.manifest.version} on the badge.\n\n'
            'Keep the phone near the powered badge and the app open; stop music. '
            'Updating may take several minutes.'),
        actions: <Widget>[
          TextButton(onPressed: () => Navigator.of(context).pop(false), child: const Text('Cancel')),
          FilledButton(
            key: const Key('ota-confirm-button'),
            onPressed: () => Navigator.of(context).pop(true),
            child: Text(reinstall ? 'Reinstall' : 'Update'),
          ),
        ],
      ),
    );
    if (ok != true || !mounted) return;
    await Navigator.of(context).push(MaterialPageRoute<void>(
      builder: (_) => OtaScreen(link: widget.link, bundle: bundle, sleep: widget.sleep),
    ));
    if (mounted) await _refresh();
  }

  @override
  Widget build(BuildContext context) {
    final info = _info;
    final bundle = _bundle;
    final newer = info != null && bundle != null && bundle.manifest.build > info.build;
    return Card(
      key: const Key('firmware-section'),
      child: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: <Widget>[
            Text('Badge firmware', style: Theme.of(context).textTheme.titleMedium),
            const SizedBox(height: 8),
            if (_loading) const LinearProgressIndicator(),
            if (_problem != null) Text(_problem!, key: const Key('firmware-problem')),
            if (info != null)
              Text('On the badge: ${info.version} (build ${info.build})'
                  '${info.imageState == 1 ? ', waiting for confirmation' : ''}'),
            Text(bundle == null
                ? 'This app build carries no firmware.'
                : 'In this app: ${bundle.manifest.version} (build ${bundle.manifest.build})'),
            const SizedBox(height: 12),
            if (newer)
              FilledButton(
                key: const Key('ota-update-button'),
                onPressed: () => _start(reinstall: false),
                child: const Text('Update badge firmware'),
              )
            else if (info != null && bundle != null)
              ExpansionTile(
                key: const Key('ota-advanced'),
                tilePadding: EdgeInsets.zero,
                title: const Text('Advanced'),
                children: <Widget>[
                  OutlinedButton(
                    key: const Key('ota-reinstall-button'),
                    onPressed: () => _start(reinstall: true),
                    child: const Text('Reinstall firmware'),
                  ),
                ],
              ),
          ],
        ),
      ),
    );
  }
}

/// Runs one update with a progress bar and Cancel (V3).
class OtaScreen extends StatefulWidget {
  const OtaScreen({super.key, required this.link, required this.bundle, this.sleep});

  final BadgeLink link;
  final BundledFirmware bundle;
  final Future<void> Function(Duration)? sleep;

  @override
  State<OtaScreen> createState() => _OtaScreenState();
}

class _OtaScreenState extends State<OtaScreen> {
  late final OtaUpdater _updater;
  OtaProgress _progress = const OtaProgress('Starting', 0, 1, 0);
  String? _result;
  bool _failed = false;
  bool _running = true;

  @override
  void initState() {
    super.initState();
    _updater = OtaUpdater(
      link: widget.link,
      image: widget.bundle.image,
      manifest: widget.bundle.manifest,
      sleep: widget.sleep,
    );
    _run();
  }

  Future<void> _run() async {
    try {
      final info = await _updater.run((p) {
        if (mounted) setState(() => _progress = p);
      });
      if (!mounted) return;
      setState(() {
        _result = 'The badge now runs ${info.version} (build ${info.build}).';
        _running = false;
      });
    } catch (e) {
      if (!mounted) return;
      setState(() {
        _result = e is OtaFailure && e.code == otaErrorPlaying ? 'Stop the music on the badge first.' : '$e';
        _failed = true;
        _running = false;
      });
    }
  }

  String _detail() {
    final p = _progress;
    final pct = (p.fraction * 100).floor();
    final rate = p.rate > 0 ? ', ${(p.rate / 1024).toStringAsFixed(1)} KiB/s' : '';
    final left = p.remaining != null ? ', about ${p.remaining!.inSeconds} s left' : '';
    return '$pct%$rate$left';
  }

  @override
  Widget build(BuildContext context) {
    return PopScope(
      canPop: !_running,
      child: Scaffold(
        appBar: AppBar(title: const Text('Firmware update'), automaticallyImplyLeading: !_running),
        body: Padding(
          padding: const EdgeInsets.all(24),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: <Widget>[
              Text(_running ? _progress.phase : (_failed ? 'Update stopped' : 'Update complete'),
                  key: const Key('ota-phase'), style: Theme.of(context).textTheme.titleLarge),
              const SizedBox(height: 16),
              LinearProgressIndicator(value: _running ? _progress.fraction : 1),
              const SizedBox(height: 8),
              if (_running) Text(_detail(), key: const Key('ota-detail')),
              if (_result != null) Text(_result!, key: const Key('ota-result')),
              const Spacer(),
              if (_running && !_updater.committed)
                OutlinedButton(
                  key: const Key('ota-cancel-button'),
                  onPressed: () => _updater.cancel(),
                  child: const Text('Cancel'),
                ),
              if (!_running)
                FilledButton(
                  key: const Key('ota-done-button'),
                  onPressed: () => Navigator.of(context).pop(),
                  child: const Text('Done'),
                ),
            ],
          ),
        ),
      ),
    );
  }
}
