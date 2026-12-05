#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds TerraNova.app (ad-hoc signed), drag-to-Applications .dmg, and native .pkg installer on macOS.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
VERSION="${VERSION:-1.2.0}"
ARCH="$(uname -m)"
DIST_DIR="$REPO_ROOT/native/dist"
APP_DIR="$DIST_DIR/TerraNova.app"
DMG_STAGING="$DIST_DIR/dmg_staging"
ICONSET_DIR="$DIST_DIR/AppIcon.iconset"

mkdir -p "$DIST_DIR"
rm -rf "$APP_DIR" "$DMG_STAGING" "$ICONSET_DIR"

echo "==> Building release binary (macOS $ARCH)..."
cargo build --manifest-path "$REPO_ROOT/native/Cargo.toml" --release

BIN_PATH="$REPO_ROOT/native/target/release/terra-nova"
if [ ! -x "$BIN_PATH" ]; then
    echo "ERROR: Missing compiled binary at $BIN_PATH" >&2
    exit 1
fi

echo "==> Generating Kanagawa AppIcon.icns..."
mkdir -p "$ICONSET_DIR"
python3 - "$ICONSET_DIR" <<'PY'
import math, os, struct, sys, zlib

out_dir = sys.argv[1]

def write_png(path, size):
    raw = bytearray()
    c = size * 0.5
    r_outer = c - max(1.0, size * 0.02)
    border = max(1.5, size * 0.05)
    for y in range(size):
        raw.append(0)
        ny = y / float(size)
        for x in range(size):
            nx = x / float(size)
            dx = (x + 0.5) - c
            dy = (y + 0.5) - c
            dist = math.hypot(dx, dy)
            if dist > r_outer:
                raw.extend((0, 0, 0, 0))
                continue
            if ny < 0.56:
                r = int(128 * (1.0 - nx) + 28 * nx)
                g = int(56 * (1.0 - nx) + 34 * nx)
                b = int(68 * (1.0 - nx) + 84 * nx)
            else:
                wave = 0.56 + 0.05 * math.sin(nx * 8.0)
                if ny < wave + 0.075:
                    r, g, b = 165, 236, 255
                else:
                    r, g, b = 11, 70, 132
            if math.hypot(nx - 0.30, ny - 0.30) < 0.165:
                r, g, b = 255, 194, 42
            if dist > r_outer - border:
                r, g, b = 56, 189, 248
            raw.extend((r, g, b, 255))

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)

for sz, names in [
    (16, ["icon_16x16.png"]),
    (32, ["icon_16x16@2x.png", "icon_32x32.png"]),
    (64, ["icon_32x32@2x.png"]),
    (128, ["icon_128x128.png"]),
    (256, ["icon_128x128@2x.png", "icon_256x256.png"]),
    (512, ["icon_256x256@2x.png", "icon_512x512.png"]),
]:
    first = os.path.join(out_dir, names[0])
    write_png(first, sz)
    for extra in names[1:]:
        with open(first, "rb") as src, open(os.path.join(out_dir, extra), "wb") as dst:
            dst.write(src.read())
PY
iconutil -c icns "$ICONSET_DIR" -o "$DIST_DIR/AppIcon.icns"

echo "==> Assembling TerraNova.app..."
mkdir -p "$APP_DIR/Contents/MacOS" "$APP_DIR/Contents/Resources"
cp "$BIN_PATH" "$APP_DIR/Contents/MacOS/terra-nova"
chmod +x "$APP_DIR/Contents/MacOS/terra-nova"
cp "$DIST_DIR/AppIcon.icns" "$APP_DIR/Contents/Resources/AppIcon.icns"
cp "$REPO_ROOT/LICENSE" "$APP_DIR/Contents/Resources/LICENSE"
cp "$REPO_ROOT/THIRD_PARTY_NOTICES.md" "$APP_DIR/Contents/Resources/THIRD_PARTY_NOTICES.md"

cat > "$APP_DIR/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key>
    <string>TerraNova</string>
    <key>CFBundleDisplayName</key>
    <string>Terra Nova Control Center</string>
    <key>CFBundleIdentifier</key>
    <string>io.terranova.control</string>
    <key>CFBundleVersion</key>
    <string>${VERSION}</string>
    <key>CFBundleShortVersionString</key>
    <string>${VERSION}</string>
    <key>CFBundlePackageType</key>
    <string>APPL</string>
    <key>CFBundleExecutable</key>
    <string>terra-nova</string>
    <key>CFBundleIconFile</key>
    <string>AppIcon</string>
    <key>LSMinimumSystemVersion</key>
    <string>13.0</string>
    <key>NSHighResolutionCapable</key>
    <true/>
    <key>NSAudioCaptureUsageDescription</key>
    <string>Terra Nova captures system audio locally to drive real-time Living Seascape wave ripples and hardware VU meters on your keyboard.</string>
    <key>NSMicrophoneUsageDescription</key>
    <string>Terra Nova can optionally use an audio input device to drive real-time audio-reactive keyboard lighting.</string>
</dict>
</plist>
EOF

echo "==> Ad-hoc code signing TerraNova.app..."
codesign --force --deep --sign - "$APP_DIR"
codesign --verify --deep --strict "$APP_DIR"

echo "==> Creating drag-to-Applications .dmg..."
mkdir -p "$DMG_STAGING"
cp -R "$APP_DIR" "$DMG_STAGING/TerraNova.app"
ln -s /Applications "$DMG_STAGING/Applications"
cp "$REPO_ROOT/LICENSE" "$DMG_STAGING/LICENSE.txt"
cp "$REPO_ROOT/THIRD_PARTY_NOTICES.md" "$DMG_STAGING/THIRD_PARTY_NOTICES.md"

DMG_OUT="$DIST_DIR/TerraNova-v${VERSION}-macos-${ARCH}.dmg"
rm -f "$DMG_OUT"
DMG_OK=0
for attempt in 1 2 3 4 5; do
    if hdiutil create -volname "Terra Nova Control Center" -srcfolder "$DMG_STAGING" -ov -format UDZO "$DMG_OUT"; then
        DMG_OK=1
        break
    fi
    echo "WARNING: hdiutil create failed (attempt ${attempt}/5); retrying in 3s..." >&2
    rm -f "$DMG_OUT"
    sleep 3
done
if [ "$DMG_OK" -ne 1 ]; then
    echo "ERROR: hdiutil create failed after 5 attempts" >&2
    exit 1
fi
hdiutil verify "$DMG_OUT"

echo "==> Creating native macOS .pkg installer..."
COMP_PKG="$DIST_DIR/TerraNova-component.pkg"
PKG_OUT="$DIST_DIR/TerraNova-v${VERSION}-macos-${ARCH}.pkg"
rm -f "$COMP_PKG" "$PKG_OUT"
pkgbuild \
    --component "$APP_DIR" \
    --install-location "/Applications" \
    --identifier "io.terranova.control" \
    --version "$VERSION" \
    "$COMP_PKG"
productbuild \
    --package "$COMP_PKG" \
    "$PKG_OUT"
rm -f "$COMP_PKG" "$DIST_DIR/AppIcon.icns"
rm -rf "$DMG_STAGING" "$ICONSET_DIR"

echo "==> macOS installers built successfully:"
ls -lh "$DMG_OUT" "$PKG_OUT"
shasum -a 256 "$DMG_OUT" "$PKG_OUT"
