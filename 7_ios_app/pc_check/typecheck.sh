#!/bin/sh
# Type-checks the app's non-UI half without Xcode: protocol, catalog and the CoreBluetooth link (against a stub).
# Then builds and runs the protocol checks.   sh typecheck.sh
set -e
cd "$(dirname "$0")"
out=${TMPDIR:-/tmp}/obd2logger_check
mkdir -p "$out"
sed -e '/^import CoreBluetooth$/d' -e '/^import CryptoKit$/d' ../OBD2Logger/Link/LoggerLink.swift > "$out/LoggerLink.swift"
swiftc -typecheck ../OBD2Logger/Model/LoggerProtocol.swift ../OBD2Logger/Model/Signals.swift ../OBD2Logger/Model/ConfigCatalog.swift \
    ../OBD2Logger/Model/SniffDecoder.swift ../OBD2Logger/Link/Sniffer.swift ../OBD2Logger/Link/DataLog.swift ../OBD2Logger/Car2X/*.swift \
    CoreBluetoothStub.swift "$out/LoggerLink.swift"
echo "LoggerLink type-checks"
swiftc ../OBD2Logger/Model/LoggerProtocol.swift ../OBD2Logger/Model/Signals.swift ../OBD2Logger/Model/SniffDecoder.swift ../OBD2Logger/Link/Sniffer.swift ../OBD2Logger/Link/DataLog.swift ../OBD2Logger/Car2X/*.swift main.swift -o "$out/pc_check"
"$out/pc_check"
