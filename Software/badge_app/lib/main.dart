import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'app/badge_controller.dart';
import 'app/firmware_bundle.dart';
import 'app/phone_access.dart';
import 'app/screen_awake.dart';
import 'app/store.dart';
import 'badge_link.dart';
import 'screens/connect_screen.dart';
import 'screens/home_shell.dart';
import 'screens/sound_screen.dart';
import 'ui/tokens.dart';

void main() {
  // FlutterReactiveBle talks to the platform as soon as it is created, which
  // needs the binding: without this, main() throws before the first frame and
  // the app stays blank (and never asks for Bluetooth).
  WidgetsFlutterBinding.ensureInitialized();
  LicenseRegistry.addLicense(() async* {
    for (final (font, file) in const <(String, String)>[
      ('Archivo', 'Archivo'), ('Inter', 'Inter'), ('JetBrains Mono', 'JetBrainsMono'),
    ]) {
      yield LicenseEntryWithLineBreaks(
          <String>[font], await rootBundle.loadString('assets/fonts/$file-OFL.txt'));
    }
  });
  runApp(FonyBitmanApp(link: ReactiveBleBadgeLink(), store: PrefsStore()));
}

/// Root of the "Fony Bitman" app. The link and the storage are injected so tests can pass fakes.
class FonyBitmanApp extends StatefulWidget {
  const FonyBitmanApp({
    super.key,
    required this.link,
    required this.store,
    this.firmwareLoader = loadBundledFirmware,
    this.screenAwake = const PhoneScreenAwake(),
    this.phone = const ChannelPhonePort(),
    this.otaSleep,
  });

  final BadgeLink link;
  final KeyValueStore store;
  final BundledFirmwareLoader firmwareLoader;
  final ScreenAwake screenAwake;
  final PhonePort phone;

  /// Tests inject a no-wait sleep for the update's pauses.
  final Future<void> Function(Duration)? otaSleep;

  @override
  State<FonyBitmanApp> createState() => _FonyBitmanAppState();
}

class _FonyBitmanAppState extends State<FonyBitmanApp> with WidgetsBindingObserver {
  late final BadgeController _controller = BadgeController(
    link: widget.link,
    store: widget.store,
    firmwareLoader: widget.firmwareLoader,
    screenAwake: widget.screenAwake,
    phone: widget.phone,
  );
  final GlobalKey<NavigatorState> _navigator = GlobalKey<NavigatorState>();
  final GlobalKey<ScaffoldMessengerState> _messenger = GlobalKey<ScaffoldMessengerState>();
  late final StreamSubscription<String> _messages;
  AppPhase _phase = AppPhase.loading;
  bool _soundStep = false;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _controller.addListener(_onChange);
    _messages = _controller.messages.listen((text) {
      _messenger.currentState
        ?..hideCurrentSnackBar()
        ..showSnackBar(SnackBar(content: Text(text)));
    });
    unawaited(_controller.start());
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    _messages.cancel();
    _controller.dispose();
    super.dispose();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    // `inactive` does not count: the app is still there under a system question or Control Center (SR12).
    if (state == AppLifecycleState.paused) unawaited(_controller.paused());
    if (state == AppLifecycleState.resumed) _controller.resumed();
  }

  void _onChange() {
    if (_controller.phase == _phase && _controller.soundStep == _soundStep) return;
    // Pages opened from Device make no sense once Connect takes over.
    if (_controller.phase == AppPhase.connect) _navigator.currentState?.popUntil((route) => route.isFirst);
    setState(() {
      _phase = _controller.phase;
      _soundStep = _controller.soundStep;
    });
  }

  @override
  Widget build(BuildContext context) => MaterialApp(
        title: 'Fony Bitman',
        debugShowCheckedModeBanner: false,
        navigatorKey: _navigator,
        scaffoldMessengerKey: _messenger,
        themeMode: ThemeMode.dark,
        theme: buildTheme(),
        darkTheme: buildTheme(),
        builder: (context, child) {
          final media = MediaQuery.of(context);
          // iOS reports "Reduce Motion" separately from Android's "Remove animations".
          final still = media.disableAnimations ||
              View.of(context).platformDispatcher.accessibilityFeatures.reduceMotion;
          return MediaQuery(
            data: media.copyWith(
              disableAnimations: still,
              textScaler: media.textScaler.clamp(maxScaleFactor: 1.5),
            ),
            child: AnnotatedRegion<SystemUiOverlayStyle>(value: SystemUiOverlayStyle.light, child: child!),
          );
        },
        home: Builder(
          builder: (context) => AnimatedSwitcher(
            duration: motion(context, 250),
            switchInCurve: kEase,
            child: switch (_phase) {
              AppPhase.loading => const ColoredBox(color: AppColors.bg, child: SizedBox.expand()),
              AppPhase.connect => ConnectScreen(controller: _controller),
              AppPhase.home when _soundStep => SoundStepScreen(controller: _controller),
              AppPhase.home => HomeShell(controller: _controller, otaSleep: widget.otaSleep),
            },
          ),
        ),
      );
}
