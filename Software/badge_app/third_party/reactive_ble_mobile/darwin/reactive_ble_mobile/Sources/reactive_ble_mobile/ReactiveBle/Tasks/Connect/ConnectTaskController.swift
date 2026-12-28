import CoreBluetooth

/// FONY BITMAN change (third_party/README.md): the one peripheral whose next connections ask iOS to bring up
/// its Classic Bluetooth profiles too. Main thread only, like the central manager's queue.
public enum TransportBridging {
    public static var peripheral: UUID?
}

struct ConnectTaskController: PeripheralTaskController {

    typealias TaskSpec = ConnectTaskSpec

    private let task: SubjectTask

    init(_ task: SubjectTask) {
        self.task = task
    }

    func connect(centralManager: CBCentralManager, peripheral: CBPeripheral) -> SubjectTask {
        guard case .pending = task.state
        else {
            assert(false)
            return task
        }

        var options: [String: Any]?
        #if os(iOS)
        if peripheral.identifier == TransportBridging.peripheral {
            options = [CBConnectPeripheralOptionEnableTransportBridgingKey: true]
        }
        #endif
        centralManager.connect(peripheral, options: options)

        return task.with(state: task.state.processing(.connecting))
    }

    func handleConnectionChange(_ connectionChange: ConnectionChange) -> SubjectTask {
        guard case .processing(since: _, .connecting) = task.state
        else {
            assert(false)
            return task
        }

        return task.with(state: task.state.finished(connectionChange))
    }

    func cancel(centralManager: CBCentralManager, peripheral: CBPeripheral, error: Error?) -> SubjectTask {
        switch task.state {
        case .pending:
            return task.with(state: task.state.finished(.failedToConnect(error)))
        case .processing(since: _, .connecting):
            centralManager.cancelPeripheralConnection(peripheral)
            return task.with(state: task.state.finished(.failedToConnect(error)))
        case .finished:
            assert(false)
            return task
        }
    }
}
