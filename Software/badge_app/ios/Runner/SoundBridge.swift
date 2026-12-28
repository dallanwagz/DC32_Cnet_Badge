import CoreBluetooth

/// Asks iOS to connect the badge's sound as well (SPEC-PAIR K18). A badge that was paired over Bluetooth LE with an audio
/// key can be bridged to its Classic side, for a connection made with this option. The connection that pairs has it already
/// (TransportBridging); this is the second chance, and "Connect sound" for a badge the library is connected to without it.
/// It is a second connection to the same badge, beside the library's own. Both share one radio link; ending this one leaves
/// the library's alone.
final class SoundBridge: NSObject, CBCentralManagerDelegate {
  private var central: CBCentralManager?
  private var badge: CBPeripheral?
  private var wanted: UUID?
  private var answer: ((Bool) -> Void)?

  /// `done` is called once: true when iOS has the connection. Whether sound follows, only the badge can tell.
  func connect(id: UUID, done: @escaping (Bool) -> Void) {
    end()
    wanted = id
    answer = done
    if let central {
      proceed(central)
    } else {
      // Only made here, when Bluetooth is already allowed: creating one opens the system's question.
      central = CBCentralManager(delegate: self, queue: .main, options: [CBCentralManagerOptionShowPowerAlertKey: false])
    }
  }

  func end() {
    wanted = nil
    if let badge { central?.cancelPeripheralConnection(badge) }
    badge = nil
    finish(false)
  }

  private func finish(_ ok: Bool) {
    let done = answer
    answer = nil
    done?(ok)
  }

  private func proceed(_ central: CBCentralManager) {
    guard let id = wanted, badge == nil else { return }
    switch central.state {
    case .poweredOn:
      guard let found = central.retrievePeripherals(withIdentifiers: [id]).first else { return end() }
      badge = found
      central.connect(found, options: [CBConnectPeripheralOptionEnableTransportBridgingKey: true])
    case .unknown, .resetting:
      break // centralManagerDidUpdateState follows
    default:
      end()
    }
  }

  func centralManagerDidUpdateState(_ central: CBCentralManager) {
    if central.state != .poweredOn { badge = nil } // its connection is gone
    proceed(central)
  }

  func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
    if peripheral.identifier == wanted { finish(true) }
  }

  func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
    if peripheral.identifier == wanted { end() }
  }

  func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
    if peripheral.identifier == wanted { end() }
  }
}
