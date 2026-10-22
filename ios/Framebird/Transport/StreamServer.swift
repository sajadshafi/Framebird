import Foundation
import Network

protocol StreamServerDelegate: AnyObject {
    func serverDidStart(_ server: StreamServer)
    func server(_ server: StreamServer, didFailWith error: Error)
    func server(_ server: StreamServer, clientDidConnect overUSB: Bool)
    func server(_ server: StreamServer, didReceive message: Message)
    func serverClientDidDisconnect(_ server: StreamServer)
}

/// Listens on the Framebird port, advertises over Bonjour and serves one desktop at a time.
///
/// USB needs no extra code: the desktop reaches this same listener through usbmuxd, which
/// shows up here as a connection from the loopback interface.
final class StreamServer {
    weak var delegate: StreamServerDelegate?

    /// Delegate callbacks and all connection state live on this queue.
    let queue = DispatchQueue(label: "com.birdscode.framebird.server")

    private var listener: NWListener?
    private var client: NWConnection?
    private var framer = PacketFramer()

    /// Bytes handed to the network stack but not yet sent. Used to drop video
    /// instead of queueing it when the link can't keep up.
    private var bytesInFlight = 0
    private let maxBytesInFlight = 1_500_000

    func start(serviceName: String) {
        do {
            let parameters = NWParameters.tcp
            parameters.allowLocalEndpointReuse = true
            if let tcp = parameters.defaultProtocolStack.transportProtocol as? NWProtocolTCP.Options {
                tcp.noDelay = true
            }
            let listener = try NWListener(using: parameters, on: NWEndpoint.Port(rawValue: Wire.port)!)
            listener.service = NWListener.Service(name: serviceName, type: Wire.bonjourType)
            listener.stateUpdateHandler = { [weak self] state in self?.listenerStateChanged(state) }
            listener.newConnectionHandler = { [weak self] connection in self?.accept(connection) }
            listener.start(queue: queue)
            self.listener = listener
        } catch {
            delegate?.server(self, didFailWith: error)
        }
    }

    func stop() {
        queue.async {
            self.client?.cancel()
            self.client = nil
            self.listener?.cancel()
            self.listener = nil
        }
    }

    /// Sends a control message. Always queued, never dropped.
    func send(_ message: Message) {
        queue.async { self.write(message.encoded()) }
    }

    /// Sends a video frame unless the link is backed up. Returns false if it was dropped,
    /// in which case the caller should restart from a keyframe.
    @discardableResult
    func sendVideo(_ message: Message) -> Bool {
        dispatchPrecondition(condition: .onQueue(queue))
        guard client != nil, bytesInFlight < maxBytesInFlight else { return false }
        write(message.encoded())
        return true
    }

    // MARK: - Private

    private func listenerStateChanged(_ state: NWListener.State) {
        switch state {
        case .ready:
            delegate?.serverDidStart(self)
        case let .failed(error):
            delegate?.server(self, didFailWith: error)
        default:
            break
        }
    }

    private func accept(_ connection: NWConnection) {
        guard client == nil else {
            // Busy: tell the second desktop why, then hang up.
            connection.start(queue: queue)
            let busy = Message.error(.busy, "This iPhone is already streaming to another computer.").encoded()
            connection.send(content: busy, completion: .contentProcessed { _ in connection.cancel() })
            return
        }

        client = connection
        framer = PacketFramer()
        bytesInFlight = 0
        connection.stateUpdateHandler = { [weak self, weak connection] state in
            guard let self, let connection else { return }
            switch state {
            case .ready:
                self.delegate?.server(self, clientDidConnect: Self.isLoopback(connection.endpoint))
                self.receive(on: connection)
            case .failed, .cancelled:
                self.disconnect(connection)
            default:
                break
            }
        }
        connection.start(queue: queue)
    }

    private func receive(on connection: NWConnection) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 64 * 1024) { [weak self] data, _, isComplete, error in
            guard let self, connection === self.client else { return }
            if let data, !data.isEmpty {
                self.framer.append(data)
                do {
                    while let packet = try self.framer.nextPacket() {
                        if let message = try Message.decode(type: packet.type, payload: packet.payload) {
                            self.delegate?.server(self, didReceive: message)
                        }
                    }
                } catch {
                    connection.cancel()
                    return
                }
            }
            if isComplete || error != nil {
                connection.cancel()
            } else {
                self.receive(on: connection)
            }
        }
    }

    private func write(_ data: Data) {
        guard let client else { return }
        bytesInFlight += data.count
        client.send(content: data, completion: .contentProcessed { [weak self] _ in
            self?.bytesInFlight -= data.count
        })
    }

    private func disconnect(_ connection: NWConnection) {
        guard connection === client else { return }
        client = nil
        bytesInFlight = 0
        delegate?.serverClientDidDisconnect(self)
    }

    private static func isLoopback(_ endpoint: NWEndpoint) -> Bool {
        guard case let .hostPort(host, _) = endpoint else { return false }
        switch host {
        case let .ipv4(address): return address.isLoopback
        case let .ipv6(address): return address.isLoopback || address == .loopback
        default: return false
        }
    }
}
