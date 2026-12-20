import 'package:material_ui/material_ui.dart';

import 'badge_link.dart';
import 'screens/scan_screen.dart';

void main() {
  runApp(FonyBitmanApp(link: ReactiveBleBadgeLink()));
}

/// Root widget of the "Fony Bitman" app: Material 3, dark by default, home is
/// [ScanScreen]. The [BadgeLink] is injected so tests can pass a fake.
class FonyBitmanApp extends StatelessWidget {
  const FonyBitmanApp({super.key, required this.link});

  final BadgeLink link;

  @override
  Widget build(BuildContext context) {
    final ColorScheme scheme = ColorScheme.fromSeed(
      seedColor: const Color(0xFF4FC3F7),
      brightness: Brightness.dark,
    );
    return MaterialApp(
      title: 'Fony Bitman',
      themeMode: ThemeMode.dark,
      theme: ThemeData(colorScheme: scheme, brightness: Brightness.dark),
      darkTheme: ThemeData(colorScheme: scheme, brightness: Brightness.dark),
      home: ScanScreen(link: link),
    );
  }
}
