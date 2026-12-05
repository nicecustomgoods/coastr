# Coastr

Turn a 2D picture into a 3D printable plate for coasters, stamps and patches. Export STL, 3MF or OBJ.

## Build

Needs a Mac with Xcode or the Xcode command line tools (macOS 13 or newer).

    cd Coastr
    ./build_app.sh        # makes Coastr.app here
    open Coastr.app

Or open the folder in Xcode (File > Open, pick the Coastr folder) and press Run.
Run the tests with `swift test`.

First launch of an unsigned app: right-click Coastr.app, choose Open.

## Releasing a new version

1. Bump the version number in `VERSION` (one line, e.g. `1.1.0`).
2. Build, sign, notarize and zip:

       bash release.sh

3. Publish `Coastr.zip` as a GitHub release tagged `v<VERSION>`:

       gh release create v1.1.0 Coastr.zip --title "Coastr 1.1.0" --notes "What changed."

   (Requires the [GitHub CLI](https://cli.github.com). Do not run this until you are ready to publish -- the tag triggers update checks in every running copy of the app.)

The app reads `CFBundleShortVersionString` from its `Info.plist` and compares it against the latest GitHub release tag on launch. Users see a dismissible banner if a newer version is available.

## Signing and notarizing (for sharing with others)

Needs a paid Apple Developer account and a Developer ID Application certificate in your keychain.

One-time setup. Create an app-specific password at account.apple.com (Sign-In and Security, App-Specific Passwords),
then store a notarization login in your keychain:

    xcrun notarytool store-credentials "coastr-notary" --apple-id "YOUR_APPLE_ID_EMAIL" --team-id "8WTPYMZWR9"

Then, each time you want a shareable build:

    bash release.sh

It builds, signs with your Developer ID, submits to Apple, waits, staples the ticket and writes `Coastr.zip`.
The signing name and profile name are at the top of `release.sh`. If Apple rejects the build, the script prints Apple's reasons.
This script has not been run yet. The first run may need small fixes.

## Use

1. Drop a picture on the window (dark artwork on a light background, or a transparent PNG).
2. Pick shape and size. Switch IN / MM at the top right. Defaults: 4 in circle, 0.1 in base, 0.1 in raised.
3. Emboss raises the artwork. Deboss cuts it in.
4. Turn on Mirror image to reverse the artwork left to right, which stamps need so the impression reads correctly.
   If the picture you imported is already reversed, leave it off. Turn on Add handle for a stamp.
5. Use the arrows under Artwork position to nudge the artwork. Center puts it back. A warning appears if you
   push artwork past the edge margin, where it gets cut off.
6. Round over edge softens the outer edge on the artwork side. It never moves the artwork. The radius is capped
   so it stays clear of the artwork and leaves a straight wall, and the app warns when it caps it.
7. Set your nozzle size to get fine-detail warnings. Export in the format your slicer likes.
8. Save... stores the picture and every setting in a .coastr file. Open... brings it back.

Threshold decides which shades count as artwork. Higher keeps only the darkest parts.

## Status of this code

- `Sources/CoastrCore` (C++17 geometry engine) was compiled with g++ and clang++ and tested on Linux.
  STL, OBJ and 3MF output reloaded in an independent mesh library as watertight with matching volumes,
  across shapes, emboss/deboss, handle, mirror, invert and thresholds.
- `Sources/CoastrUI` and `Sources/Coastr` (SwiftUI) were written without a Swift compiler available.
  They have NOT been compiled. If Xcode reports an error, paste it back and it will be fixed.
- SVG import goes through macOS image loading and is untested.
- Round-over, artwork position and clip detection were added later and tested in the C++ engine only
  (watertight in all shapes, with and without handle; material removed by the round-over matched the geometric
  estimate; artwork identical with and without the round-over; offsets landed at the requested position).
- Preview shading (darker cut-in floors, lighter raised tops) and .coastr save and open are unverified Swift.
  Double-clicking a .coastr file in Finder is not set up yet. Use Open... or drag the file onto the window.
- Not yet checked in a slicer. Open an export in your slicer and check the first layers before a long print.

`Branding/` holds the logo and icon (SVG, PNG and the script that draws them). `Resources/Coastr.icns` is the app icon
that `build_app.sh` puts into the app. The `.icns` was written with an image library on Linux and has not been opened on a Mac yet.

Coastr remembers your last plate settings (units, shape, sizes, thickness, margin, handle, round-over, nozzle, emboss and mirror).
It does not remember the threshold, invert or artwork position, because those depend on the picture.

`tools/coastr_cli.cpp` is a command line test harness for the engine.
