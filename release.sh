#!/bin/bash
# Builds, signs, notarizes and staples Coastr.app, then makes Coastr.zip for sharing.
# One-time setup (see README): store notarization login in your keychain under the profile name below.
#
#   bash release.sh
#
# Override the defaults if needed:
#   IDENTITY="Developer ID Application: Name (TEAMID)" PROFILE="my-profile" bash release.sh
set -euo pipefail
cd "$(dirname "$0")"

IDENTITY="${IDENTITY:-Developer ID Application: Tyler Newberry (8WTPYMZWR9)}"
PROFILE="${PROFILE:-coastr-notary}"
APP="Coastr.app"
SUBMIT_ZIP="Coastr-notarize.zip"
FINAL_ZIP="Coastr.zip"

echo "==> 1/6 Building"
bash build_app.sh

echo "==> 2/6 Signing with Developer ID (hardened runtime, secure timestamp)"
codesign --force --options runtime --timestamp --sign "$IDENTITY" "$APP"
codesign --verify --strict --verbose=2 "$APP"

echo "==> 3/6 Zipping for upload"
rm -f "$SUBMIT_ZIP"
ditto -c -k --keepParent "$APP" "$SUBMIT_ZIP"

echo "==> 4/6 Submitting to Apple and waiting for the result (usually a few minutes)"
OUT="$(xcrun notarytool submit "$SUBMIT_ZIP" --keychain-profile "$PROFILE" --wait 2>&1)" || true
echo "$OUT"
if ! echo "$OUT" | grep -q "status: Accepted"; then
  ID="$(echo "$OUT" | grep -m1 -E '^ *id:' | awk '{print $2}')"
  echo
  echo "Notarization did not report Accepted."
  if [ -n "${ID:-}" ]; then
    echo "Details from Apple:"
    xcrun notarytool log "$ID" --keychain-profile "$PROFILE" || true
  fi
  exit 1
fi

echo "==> 5/6 Stapling the ticket to the app"
xcrun stapler staple "$APP"
xcrun stapler validate "$APP"

echo "==> 6/6 Final check and zip for sharing"
spctl --assess --type execute --verbose=2 "$APP" || true
rm -f "$FINAL_ZIP" "$SUBMIT_ZIP"
ditto -c -k --keepParent "$APP" "$FINAL_ZIP"
echo
echo "Done. Share $FINAL_ZIP (it contains the notarized, stapled $APP)."
