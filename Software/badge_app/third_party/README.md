# Vendored packages

`reactive_ble_mobile` is version 5.6.0 from pub.dev (BSD licence, see its `LICENSE`), used through `dependency_overrides` in
`../pubspec.yaml`. It is here for one change, in `ConnectTaskController.swift`: a connection to the badge named in
`TransportBridging.peripheral` is made with `CBConnectPeripheralOptionEnableTransportBridgingKey` (SPEC-PAIR K18). The package has no way
to pass connect options. `test/` and the development dependencies were left out; everything else is as published.

To update: copy the new version here, make the same change, and drop this folder once the package can pass the option.
