#!/bin/bash
# Builds Coastr.app next to this script. Needs Xcode or the Xcode command line tools.
set -euo pipefail
cd "$(dirname "$0")"
VERSION=$(cat VERSION)
swift build -c release
BIN="$(swift build -c release --show-bin-path)/Coastr"
APP="Coastr.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/Coastr"
[ -f Resources/Coastr.icns ] && cp Resources/Coastr.icns "$APP/Contents/Resources/Coastr.icns"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>Coastr</string>
<key>CFBundleDisplayName</key><string>Coastr</string>
<key>CFBundleIdentifier</key><string>com.coastr.app</string>
<key>CFBundleExecutable</key><string>Coastr</string>
<key>CFBundleIconFile</key><string>Coastr</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>${VERSION}</string>
<key>CFBundleVersion</key><string>${VERSION}</string>
<key>LSMinimumSystemVersion</key><string>13.0</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
codesign --force --sign - "$APP" >/dev/null 2>&1 || true
echo "Built $APP"
