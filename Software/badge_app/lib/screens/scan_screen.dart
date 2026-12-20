import 'dart:async';

import 'package:material_ui/material_ui.dart';

import '../badge_link.dart';
import 'badge_screen.dart';

/// Scan screen: lists nearby badges (name and signal strength), connects on
/// tap and opens [BadgeScreen] once STATUS and SETTINGS have been read.
class ScanScreen extends StatefulWidget {
  const ScanScreen({super.key, required this.link});

  final BadgeLink link;

  /// Instructions shown when the badge refuses to pair (A4).
  static const String pairingInstructions =
      'Hold Play for 3 seconds until the lights pulse blue, then tap Retry';

  @override
  State<ScanScreen> createState() => _ScanScreenState();
}

class _ScanScreenState extends State<ScanScreen> {
  StreamSubscription<List<FoundBadge>>? _scanSub;

  List<FoundBadge> _badges = <FoundBadge>[];
  bool _connecting = false;

  /// The badge whose pairing was refused, or null when there is nothing to
  /// retry.
  FoundBadge? _refusedBadge;

  @override
  void initState() {
    super.initState();
    _scanSub = widget.link.scan().listen(
      (badges) {
        if (!mounted) return;
        setState(() => _badges = badges);
      },
      onError: (Object error) {
        if (!mounted) return;
        _showError(error);
      },
    );
  }

  @override
  void dispose() {
    _scanSub?.cancel();
    super.dispose();
  }

  void _showError(Object error) {
    ScaffoldMessenger.of(context)
        .showSnackBar(SnackBar(content: Text('$error')));
  }

  /// Connects to [badge], reads STATUS then SETTINGS and pushes [BadgeScreen].
  Future<void> _connect(FoundBadge badge) async {
    if (_connecting) return;
    setState(() {
      _connecting = true;
      _refusedBadge = null;
    });
    try {
      await widget.link.connect(badge.id);
      await widget.link.readStatus();
      final settings = await widget.link.readSettings();
      if (!mounted) return;
      setState(() => _connecting = false);
      await Navigator.of(context).push(
        MaterialPageRoute<void>(
          builder: (_) => BadgeScreen(link: widget.link, settings: settings),
        ),
      );
    } on PairingRefusedException {
      if (!mounted) return;
      setState(() {
        _connecting = false;
        _refusedBadge = badge;
      });
    } catch (error) {
      if (!mounted) return;
      setState(() => _connecting = false);
      _showError(error);
    }
  }

  Widget _buildPairingRefused() {
    final badge = _refusedBadge;
    if (badge == null) return const SizedBox.shrink();
    final theme = Theme.of(context);
    return Card(
      key: const Key('pairing-refused'),
      margin: const EdgeInsets.all(16),
      child: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: <Widget>[
            Text('Pairing refused', style: theme.textTheme.titleMedium),
            const SizedBox(height: 8),
            const Text(ScanScreen.pairingInstructions),
            const SizedBox(height: 12),
            Align(
              alignment: Alignment.centerRight,
              child: FilledButton(
                onPressed: _connecting ? null : () => _connect(badge),
                child: const Text('Retry'),
              ),
            ),
          ],
        ),
      ),
    );
  }

  Widget _buildBadgeList() {
    if (_badges.isEmpty) {
      return const Center(child: Text('Looking for badges...'));
    }
    return ListView.builder(
      itemCount: _badges.length,
      itemBuilder: (context, index) {
        final badge = _badges[index];
        return ListTile(
          leading: const Icon(Icons.bluetooth),
          title: Text(badge.name),
          subtitle: Text('${badge.rssi} dBm'),
          enabled: !_connecting,
          onTap: () => _connect(badge),
        );
      },
    );
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Fony Bitman')),
      body: Column(
        children: <Widget>[
          if (_connecting) const LinearProgressIndicator(),
          _buildPairingRefused(),
          Expanded(child: _buildBadgeList()),
        ],
      ),
    );
  }
}
