#!/bin/sh
# Type-checks the app's non-UI half without Xcode (the CoreBluetooth link against a stub), then builds and runs
# the checks of everything that needs no Bluetooth.   sh typecheck.sh
set -e
cd "$(dirname "$0")"
out=${TMPDIR:-/tmp}/obd2logger_check
mkdir -p "$out"
sed -e '/^import CoreBluetooth$/d' -e '/^import CryptoKit$/d' ../OBD2Logger/Link/LoggerLink.swift > "$out/LoggerLink.swift"
app=../OBD2Logger
src="$app/Model/*.swift $app/Link/Sniffer.swift $app/Link/DataLog.swift $app/Car2X/*.swift"
swiftc -typecheck $src CoreBluetoothStub.swift ../OBD2Logger/Link/PhoneUploader.swift "$out/LoggerLink.swift"
echo "LoggerLink type-checks"
swiftc $src main.swift -o "$out/pc_check"
"$out/pc_check"
