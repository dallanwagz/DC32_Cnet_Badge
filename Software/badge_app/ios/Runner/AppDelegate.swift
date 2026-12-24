import Flutter
import UIKit
import reactive_ble_mobile

@main
@objc class AppDelegate: FlutterAppDelegate, FlutterImplicitEngineDelegate {
  private var backgroundTask = UIBackgroundTaskIdentifier.invalid
  private let soundBridge = SoundBridge()

  override func application(
    _ application: UIApplication,
    didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?
  ) -> Bool {
    // Time to let the badge go before iOS stops the app (SPEC-APP SR12). Dart says when it is done.
    NotificationCenter.default.addObserver(
      self, selector: #selector(beginBackgroundTime), name: UIApplication.didEnterBackgroundNotification, object: nil)
    return super.application(application, didFinishLaunchingWithOptions: launchOptions)
  }

  func didInitializeImplicitFlutterEngine(_ engineBridge: FlutterImplicitEngineBridge) {
    GeneratedPluginRegistrant.register(with: engineBridge.pluginRegistry)
    // The other half is lib/app/phone_access.dart.
    let channel = FlutterMethodChannel(
      name: "fony_bitman/phone", binaryMessenger: engineBridge.applicationRegistrar.messenger())
    channel.setMethodCallHandler { [weak self] call, result in
      switch call.method {
      case "openAppSettings":
        if let url = URL(string: UIApplication.openSettingsURLString) { UIApplication.shared.open(url) }
        result(nil)
      case "connectSound":
        guard let self, let id = (call.arguments as? [String: Any])?["id"] as? String, let uuid = UUID(uuidString: id) else {
          return result(false)
        }
        self.soundBridge.connect(id: uuid) { result($0) }
      case "bridgeSound":
        // For the connections flutter_reactive_ble makes from now on; no id: none of them (SPEC-PAIR K18)
        let id = (call.arguments as? [String: Any])?["id"] as? String
        TransportBridging.peripheral = id.flatMap(UUID.init(uuidString:))
        result(nil)
      case "endSound":
        self?.soundBridge.end()
        result(nil)
      case "backgroundDone":
        self?.endBackgroundTime()
        result(nil)
      default:
        result(FlutterMethodNotImplemented)
      }
    }
  }

  @objc private func beginBackgroundTime() {
    endBackgroundTime()
    backgroundTask = UIApplication.shared.beginBackgroundTask(withName: "Disconnect from the badge") { [weak self] in
      self?.endBackgroundTime()
    }
  }

  private func endBackgroundTime() {
    guard backgroundTask != .invalid else { return }
    UIApplication.shared.endBackgroundTask(backgroundTask)
    backgroundTask = .invalid
  }
}
