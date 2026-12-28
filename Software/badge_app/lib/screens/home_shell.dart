import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../app/badge_controller.dart';
import '../ui/components.dart';
import '../ui/tokens.dart';
import 'device_screen.dart';
import 'live_screen.dart';
import 'studio_screen.dart';

/// Live, Studio and Device with the tab bar.
class HomeShell extends StatefulWidget {
  const HomeShell({super.key, required this.controller, this.otaSleep});

  final BadgeController controller;
  final Future<void> Function(Duration)? otaSleep;

  @override
  State<HomeShell> createState() => _HomeShellState();
}

class _HomeShellState extends State<HomeShell> {
  int _tab = 0;
  final PageStorageBucket _bucket = PageStorageBucket();

  void _open(int tab) {
    if (tab == _tab) return;
    HapticFeedback.selectionClick();
    widget.controller.refresh(); // M7
    setState(() => _tab = tab);
  }

  @override
  Widget build(BuildContext context) => Scaffold(
        bottomNavigationBar: AppTabBar(index: _tab, onChanged: _open),
        body: PageStorage(
          bucket: _bucket,
          child: SafeArea(
            bottom: false,
            child: ReadableWidth(
              child: AnimatedSwitcher(
                duration: motion(context),
                switchInCurve: kEase,
                child: KeyedSubtree(
                  key: ValueKey<int>(_tab),
                  child: ListenableBuilder(
                    listenable: widget.controller,
                    builder: (context, _) => switch (_tab) {
                      0 => LiveScreen(controller: widget.controller),
                      1 => StudioScreen(controller: widget.controller),
                      _ => DeviceScreen(controller: widget.controller, otaSleep: widget.otaSleep),
                    },
                  ),
                ),
              ),
            ),
          ),
        ),
      );
}

/// Dims [child] and ignores touches while the badge cannot be reached (N2). [IgnorePointer] blocks the actions of
/// screen readers too; the label tells them why (U12).
class LinkGate extends StatelessWidget {
  const LinkGate({super.key, required this.controller, required this.child});

  final BadgeController controller;
  final Widget child;

  @override
  Widget build(BuildContext context) => Semantics(
        container: !controller.connected,
        explicitChildNodes: !controller.connected,
        label: controller.connected ? null : 'Unavailable until your badge is connected',
        child: IgnorePointer(
          ignoring: !controller.connected,
          child: AnimatedOpacity(
            opacity: controller.connected ? 1 : 0.4,
            duration: motion(context),
            child: child,
          ),
        ),
      );
}
