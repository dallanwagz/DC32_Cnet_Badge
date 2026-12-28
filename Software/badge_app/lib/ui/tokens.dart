/// Design tokens of Docs/app-design/DESIGN.md: colours, type, spacing, motion.
library;

import 'package:material_ui/material_ui.dart';

abstract final class AppColors {
  static const Color bg = Color(0xFF000000);
  static const Color surface = Color(0xFF161616);
  static const Color surface2 = Color(0xFF242424);
  static const Color line = Color(0xFF2E2E2E);
  static const Color text = Color(0xFFF4F1EA);
  static const Color muted = Color(0xFF9A9A9A);
  static const Color accent = Color(0xFFFF5A1F);
  static const Color ok = Color(0xFF3DDC84);
  static const Color danger = Color(0xFFFF6B6B);

  /// Text on [accent] and on [text] fills.
  static const Color ink = Color(0xFF000000);

  /// The badge's pairing blue, used only for the signal bars on Connect.
  static const Color pairing = Color(0xFF3D7BFF);
}

abstract final class AppText {
  static const TextStyle display = TextStyle(
    fontFamily: 'Archivo', fontSize: 44, height: 1, fontWeight: FontWeight.w800,
    letterSpacing: -0.03 * 44, color: AppColors.text);
  static const TextStyle hero = TextStyle(
    fontFamily: 'Archivo', fontSize: 46, height: 48 / 46, fontWeight: FontWeight.w800,
    letterSpacing: -0.03 * 46, color: AppColors.text);
  static const TextStyle cardTitle = TextStyle(
    fontFamily: 'Archivo', fontSize: 26, height: 28 / 26, fontWeight: FontWeight.w800,
    letterSpacing: -0.02 * 26, color: AppColors.text);
  static const TextStyle itemTitle = TextStyle(
    fontFamily: 'Archivo', fontSize: 17, height: 22 / 17, fontWeight: FontWeight.w700,
    letterSpacing: 0, color: AppColors.text);
  static const TextStyle body = TextStyle(
    fontFamily: 'Inter', fontSize: 16, height: 23 / 16, fontWeight: FontWeight.w400,
    letterSpacing: 0, color: AppColors.text);
  static const TextStyle label = TextStyle(
    fontFamily: 'Inter', fontSize: 16, height: 20 / 16, fontWeight: FontWeight.w500,
    letterSpacing: 0, color: AppColors.text);
  static const TextStyle secondary = TextStyle(
    fontFamily: 'Inter', fontSize: 14, height: 20 / 14, fontWeight: FontWeight.w400,
    letterSpacing: 0, color: AppColors.muted);
  static const TextStyle small = TextStyle(
    fontFamily: 'Inter', fontSize: 13, height: 16 / 13, fontWeight: FontWeight.w500,
    letterSpacing: 0, color: AppColors.text);
  static const TextStyle button = TextStyle(
    fontFamily: 'Inter', fontSize: 17, height: 22 / 17, fontWeight: FontWeight.w600,
    letterSpacing: 0, color: AppColors.ink);
  static const TextStyle eyebrow = TextStyle(
    fontFamily: 'JetBrains Mono', fontSize: 12, height: 16 / 12, fontWeight: FontWeight.w500,
    letterSpacing: 0.16 * 12, color: AppColors.muted);
  static const TextStyle readout = TextStyle(
    fontFamily: 'JetBrains Mono', fontSize: 15, height: 18 / 15, fontWeight: FontWeight.w500,
    letterSpacing: 0, color: AppColors.text);
}

/// Screen side padding.
const double kSide = 24;

/// Selection and screen changes: 150-250 ms, ease-out; none with reduce motion (SPEC-APP U11).
const Curve kEase = Curves.easeOutCubic;

bool reduceMotion(BuildContext context) => MediaQuery.disableAnimationsOf(context);

Duration motion(BuildContext context, [int ms = 200]) =>
    reduceMotion(context) ? Duration.zero : Duration(milliseconds: ms);

ThemeData buildTheme() {
  const scheme = ColorScheme.dark(
    primary: AppColors.accent,
    onPrimary: AppColors.ink,
    secondary: AppColors.text,
    onSecondary: AppColors.ink,
    surface: AppColors.bg,
    onSurface: AppColors.text,
    onSurfaceVariant: AppColors.muted,
    outline: AppColors.line,
    outlineVariant: AppColors.line,
    error: AppColors.danger,
    onError: AppColors.ink,
  );
  return ThemeData(
    colorScheme: scheme,
    brightness: Brightness.dark,
    scaffoldBackgroundColor: AppColors.bg,
    fontFamily: 'Inter',
    splashFactory: NoSplash.splashFactory,
    highlightColor: Colors.transparent,
    textSelectionTheme: const TextSelectionThemeData(
      cursorColor: AppColors.accent, selectionColor: Color(0x55FF5A1F), selectionHandleColor: AppColors.accent),
    snackBarTheme: SnackBarThemeData(
      backgroundColor: AppColors.surface2,
      contentTextStyle: AppText.body.copyWith(fontSize: 15, height: 21 / 15),
      behavior: SnackBarBehavior.floating,
      elevation: 0,
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(18)),
    ),
    bottomSheetTheme: const BottomSheetThemeData(
      backgroundColor: AppColors.surface,
      modalBackgroundColor: AppColors.surface,
      surfaceTintColor: Colors.transparent,
      showDragHandle: true,
      dragHandleColor: AppColors.muted,
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.vertical(top: Radius.circular(28))),
    ),
  );
}
