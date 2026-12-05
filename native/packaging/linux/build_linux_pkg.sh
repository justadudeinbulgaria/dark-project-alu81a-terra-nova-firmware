#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds Linux .deb installer (with automatic 99-terra-nova.rules udev postinst) and portable .tar.gz with install.sh.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
VERSION="${VERSION:-1.2.0}"
ARCH="${ARCH:-amd64}"
DIST_DIR="$REPO_ROOT/native/dist"
DEB_ROOT="$DIST_DIR/deb_pkg"
TAR_STAGE="$DIST_DIR/TerraNova-v${VERSION}-linux-x64"

mkdir -p "$DIST_DIR"
rm -rf "$DEB_ROOT" "$TAR_STAGE"

echo "==> Building Linux x64 release binary..."
cargo build --manifest-path "$REPO_ROOT/native/Cargo.toml" --release
BIN_PATH="$REPO_ROOT/native/target/release/terra-nova"

echo "==> Generating 256x256 Kanagawa PNG icon..."
ICON_PNG="$DIST_DIR/terra-nova.png"
python3 - "$ICON_PNG" <<'PY'
import math, struct, sys, zlib
size = 256
raw = bytearray()
c = size * 0.5
r_outer = c - 4.0
for y in range(size):
    raw.append(0)
    ny = y / float(size)
    for x in range(size):
        nx = x / float(size)
        dist = math.hypot((x + 0.5) - c, (y + 0.5) - c)
        if dist > r_outer:
            raw.extend((0, 0, 0, 0))
            continue
        if ny < 0.56:
            r, g, b = int(128 * (1 - nx) + 28 * nx), int(56 * (1 - nx) + 34 * nx), int(68 * (1 - nx) + 84 * nx)
        else:
            wave = 0.56 + 0.05 * math.sin(nx * 8.0)
            r, g, b = (165, 236, 255) if ny < wave + 0.075 else (11, 70, 132)
        if math.hypot(nx - 0.30, ny - 0.30) < 0.165:
            r, g, b = 255, 194, 42
        if dist > r_outer - 12.0:
            r, g, b = 56, 189, 248
        raw.extend((r, g, b, 255))
def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
with open(sys.argv[1], "wb") as f:
    f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))
PY

echo "==> Building Debian/Ubuntu .deb package..."
mkdir -p \
    "$DEB_ROOT/DEBIAN" \
    "$DEB_ROOT/usr/bin" \
    "$DEB_ROOT/usr/share/applications" \
    "$DEB_ROOT/usr/share/icons/hicolor/256x256/apps" \
    "$DEB_ROOT/etc/udev/rules.d" \
    "$DEB_ROOT/usr/share/doc/terra-nova"

install -m 0755 "$BIN_PATH" "$DEB_ROOT/usr/bin/terra-nova"
install -m 0644 "$ICON_PNG" "$DEB_ROOT/usr/share/icons/hicolor/256x256/apps/terra-nova.png"
install -m 0644 "$REPO_ROOT/host/99-terra-nova.rules" "$DEB_ROOT/etc/udev/rules.d/99-terra-nova.rules"
install -m 0644 "$REPO_ROOT/LICENSE" "$DEB_ROOT/usr/share/doc/terra-nova/LICENSE"
install -m 0644 "$REPO_ROOT/THIRD_PARTY_NOTICES.md" "$DEB_ROOT/usr/share/doc/terra-nova/THIRD_PARTY_NOTICES.md"

cat > "$DEB_ROOT/usr/share/applications/terra-nova.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Terra Nova Control Center
Comment=Native configurator, visualizations, game bridges & WB32 DFU flasher for Dark Project ALU81A Terra Nova V1
Exec=/usr/bin/terra-nova
Icon=terra-nova
Terminal=false
Categories=Utility;HardwareSettings;
EOF

cat > "$DEB_ROOT/DEBIAN/control" <<EOF
Package: terra-nova
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Maintainer: Terra Nova Open Source Community <https://github.com/justadudeinbulgaria/dark-project-alu81a-terra-nova-firmware>
Depends: libc6, libgtk-3-0t64 | libgtk-3-0, libudev1, libasound2t64 | libasound2, libxdo3, libayatana-appindicator3-1 | libappindicator3-1
Description: Native Control Center, Standard-Mode Visualizations & WB32 Flasher for Dark Project ALU81A Terra Nova V1
 Ultra-lean native Rust tray daemon with Deep Dormant disconnected standby,
 Living Seascape Custom Theme editor, native audio/volume/CPU visualizations,
 CS2/Dota 2/LoL/G HUB integration, local REST+SSE Control API, and native WB32 DFU flasher.
 Automatically installs udev rules for non-root USB RawHID (0xFF60) and DFU (0xDFA0).
EOF

cat > "$DEB_ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules || true
    udevadm trigger || true
fi
EOF
chmod 0755 "$DEB_ROOT/DEBIAN/postinst"

DEB_OUT="$DIST_DIR/terra-nova_${VERSION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "$DEB_ROOT" "$DEB_OUT"

echo "==> Building portable Linux .tar.gz with install.sh / uninstall.sh..."
mkdir -p "$TAR_STAGE"
cp "$BIN_PATH" "$TAR_STAGE/terra-nova"
cp "$ICON_PNG" "$TAR_STAGE/terra-nova.png"
cp "$DEB_ROOT/usr/share/applications/terra-nova.desktop" "$TAR_STAGE/terra-nova.desktop"
cp "$REPO_ROOT/host/99-terra-nova.rules" "$TAR_STAGE/99-terra-nova.rules"
cp "$REPO_ROOT/LICENSE" "$TAR_STAGE/LICENSE"
cp "$REPO_ROOT/THIRD_PARTY_NOTICES.md" "$TAR_STAGE/THIRD_PARTY_NOTICES.md"

cat > "$TAR_STAGE/install.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
sudo install -m 0755 "$DIR/terra-nova" /usr/local/bin/terra-nova
sudo install -m 0644 "$DIR/terra-nova.png" /usr/share/icons/hicolor/256x256/apps/terra-nova.png
sed 's|/usr/bin/terra-nova|/usr/local/bin/terra-nova|' "$DIR/terra-nova.desktop" | sudo tee /usr/share/applications/terra-nova.desktop >/dev/null
sudo install -m 0644 "$DIR/99-terra-nova.rules" /etc/udev/rules.d/99-terra-nova.rules
sudo udevadm control --reload-rules && sudo udevadm trigger || true
echo "Installed Terra Nova Control Center! Unplug/replug keyboard once for udev permissions, then run 'terra-nova'."
EOF

cat > "$TAR_STAGE/uninstall.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
sudo rm -f /usr/local/bin/terra-nova /usr/share/applications/terra-nova.desktop \
           /usr/share/icons/hicolor/256x256/apps/terra-nova.png /etc/udev/rules.d/99-terra-nova.rules
sudo udevadm control --reload-rules || true
echo "Uninstalled Terra Nova Control Center."
EOF
chmod +x "$TAR_STAGE/install.sh" "$TAR_STAGE/uninstall.sh"

TAR_OUT="$DIST_DIR/TerraNova-v${VERSION}-linux-x64.tar.gz"
tar -czf "$TAR_OUT" -C "$DIST_DIR" "TerraNova-v${VERSION}-linux-x64"
rm -rf "$DEB_ROOT" "$TAR_STAGE" "$ICON_PNG"

dpkg-deb --info "$DEB_OUT" >/dev/null
tar -tzf "$TAR_OUT" >/dev/null
ls -lh "$DEB_OUT" "$TAR_OUT"
sha256sum "$DEB_OUT" "$TAR_OUT"
