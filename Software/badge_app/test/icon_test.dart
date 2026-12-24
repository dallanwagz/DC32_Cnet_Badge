// The app icon files that tool/make_icons.py writes (SPEC-APP SR2).
import 'dart:convert';
import 'dart:io';
import 'dart:math' as math;
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';

/// Width, height and color type (2 = RGB without alpha) from the PNG header.
(int, int, int) _png(String path) {
  final bytes = File(path).readAsBytesSync();
  final header = ByteData.sublistView(bytes, 0, 33);
  expect(ascii.decode(bytes.sublist(1, 4)), 'PNG', reason: path);
  return (header.getUint32(16), header.getUint32(20), header.getUint8(25));
}

void main() {
  test('iOS: every size in the catalog, without an alpha channel', () {
    const dir = 'ios/Runner/Assets.xcassets/AppIcon.appiconset';
    final images = (jsonDecode(File('$dir/Contents.json').readAsStringSync()) as Map<String, dynamic>)['images'] as List;
    expect(images, isNotEmpty);
    for (final image in images.cast<Map<String, dynamic>>()) {
      final points = double.parse((image['size'] as String).split('x').first);
      final side = (points * int.parse((image['scale'] as String)[0])).round();
      expect(_png('$dir/${image['filename']}'), (side, side, 2), reason: image['filename'] as String);
    }
  });

  test('Android 7: square icons in every density', () {
    const sizes = <String, int>{'mdpi': 48, 'hdpi': 72, 'xhdpi': 96, 'xxhdpi': 144, 'xxxhdpi': 192};
    sizes.forEach((density, side) =>
        expect(_png('android/app/src/main/res/mipmap-$density/ic_launcher.png'), (side, side, 2), reason: density));
  });

  for (final layer in const <String>['foreground', 'monochrome']) {
    test('Android adaptive icon: the $layer stays inside the 66 dp safe circle', () {
      final xml = File('android/app/src/main/res/drawable/ic_launcher_$layer.xml').readAsStringSync();
      final paths = RegExp('pathData="([^"]*)"').allMatches(xml).map((m) => m[1]!).toList();
      expect(paths, isNotEmpty);
      if (layer == 'monochrome') {
        expect(paths, hasLength(1));
        expect(RegExp('fillColor="([^"]*)"').allMatches(xml).map((m) => m[1]), <String>['#FFFFFF']);
      }
      var far = 0.0;
      for (final path in paths) {
        // Every command ends with an absolute x,y.
        for (final m in RegExp(r'(-?[\d.]+),(-?[\d.]+)(?=[MLAZ])').allMatches(path)) {
          far = math.max(far, math.sqrt(math.pow(double.parse(m[1]!) - 54, 2) + math.pow(double.parse(m[2]!) - 54, 2)));
        }
      }
      expect(far, inInclusiveRange(30, 33));
    });
  }
}
