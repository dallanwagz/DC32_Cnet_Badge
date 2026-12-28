/// The firmware this app build carries (SPEC-OTA V1).
library;

import 'dart:convert';
import 'dart:typed_data';

import 'package:flutter/services.dart' show rootBundle;

import '../protocol.dart';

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
