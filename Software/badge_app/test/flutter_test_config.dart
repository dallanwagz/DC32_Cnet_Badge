import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';

/// Loads the bundled fonts, so that layouts and overflow checks use the app's real text sizes.
Future<void> testExecutable(FutureOr<void> Function() testMain) async {
  TestWidgetsFlutterBinding.ensureInitialized();
  for (final (family, files) in const <(String, List<String>)>[
    ('Archivo', <String>['Archivo-700', 'Archivo-800']),
    ('Inter', <String>['Inter-400', 'Inter-500', 'Inter-600']),
    ('JetBrains Mono', <String>['JetBrainsMono-500']),
  ]) {
    final loader = FontLoader(family);
    for (final f in files) {
      loader.addFont(rootBundle.load('assets/fonts/$f.ttf'));
    }
    await loader.load();
  }
  await testMain();
}
