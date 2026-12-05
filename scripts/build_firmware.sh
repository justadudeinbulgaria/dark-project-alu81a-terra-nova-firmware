#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Reproducible build, test, safety audit, and prebuilt artifact packager for
# Dark Project ALU81A Terra Nova (V1, ANSI 81-key, Westberry Tech WB32FQ95).
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VIAL_QMK_DIR="${VIAL_QMK_DIR:-$REPO_ROOT/vial-qmk}"
VIAL_QMK_COMMIT="dd43959ae5c08d8a28d38a1acf7b04e86b14a344"

if [ -d "$REPO_ROOT/.toolchain/bin" ]; then
    export PATH="$REPO_ROOT/.toolchain/bin:$PATH"
fi
if [ -d "$REPO_ROOT/.venv/bin" ]; then
    export PATH="$REPO_ROOT/.venv/bin:$PATH"
    PYTHON="$REPO_ROOT/.venv/bin/python"
else
    PYTHON="$(command -v python3)"
fi

if [ ! -d "$VIAL_QMK_DIR/.git" ]; then
    echo "==> Cloning vial-kb/vial-qmk at $VIAL_QMK_COMMIT ..."
    git clone https://github.com/vial-kb/vial-qmk.git "$VIAL_QMK_DIR"
    git -C "$VIAL_QMK_DIR" checkout "$VIAL_QMK_COMMIT"
    git -C "$VIAL_QMK_DIR" submodule update --init --recursive
fi

mkdir -p "$VIAL_QMK_DIR/keyboards/darkproject" "$VIAL_QMK_DIR/keyboards/westberry"
ln -sfn "$REPO_ROOT/firmware/darkproject/terra_nova" "$VIAL_QMK_DIR/keyboards/darkproject/terra_nova"
ln -sfn "$REPO_ROOT/firmware/westberry/wireless" "$VIAL_QMK_DIR/keyboards/westberry/wireless"

echo "==> Compiling darkproject/terra_nova:vial ..."
make -C "$VIAL_QMK_DIR" darkproject/terra_nova:vial SKIP_GIT=yes -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"

echo "==> Running C host unit tests ..."
cc -std=c11 -Wall -Wextra -Werror -I"$REPO_ROOT/firmware/darkproject/terra_nova/keymaps/vial" \
    "$REPO_ROOT/tests/test_bloom_filter.c" -o /tmp/tn_test_bloom && /tmp/tn_test_bloom
cc -std=c11 -Wall -Wextra -Werror -I"$REPO_ROOT/firmware/darkproject/terra_nova/keymaps/vial" \
    "$REPO_ROOT/tests/test_socd.c" "$REPO_ROOT/firmware/darkproject/terra_nova/keymaps/vial/socd.c" -o /tmp/tn_test_socd && /tmp/tn_test_socd
cc -std=c11 -Wall -Wextra -Werror -I"$REPO_ROOT/firmware/darkproject/terra_nova/keymaps/vial" \
    "$REPO_ROOT/tests/test_movement_trainer.c" "$REPO_ROOT/firmware/darkproject/terra_nova/keymaps/vial/movement_trainer.c" -o /tmp/tn_test_mt && /tmp/tn_test_mt
cc -std=c11 -Wall -Wextra -Werror -I"$REPO_ROOT/firmware/darkproject/terra_nova/keymaps/vial" \
    "$REPO_ROOT/tests/test_debounce.c" -o /tmp/tn_test_deb && /tmp/tn_test_deb
cc -std=c11 -Wall -Wextra -Werror -I"$REPO_ROOT/firmware/westberry/wireless" \
    "$REPO_ROOT/tests/test_wls_nkro_opt.c" -o /tmp/tn_test_wls && /tmp/tn_test_wls

echo "==> Running Python unit tests ..."
"$PYTHON" -m pytest -q "$REPO_ROOT/tools/test_safety_audit.py" "$REPO_ROOT/tests/test_rawhid_protocol.py" "$REPO_ROOT/tests/test_gui_flasher.py"

echo "==> Running static anti-brick safety audit ..."
"$PYTHON" "$REPO_ROOT/tools/safety_audit.py" \
    --hardware-map "$REPO_ROOT/docs/hardware_map.md" \
    --bin "$VIAL_QMK_DIR/darkproject_terra_nova_vial.bin" \
    --src-dir "$REPO_ROOT/firmware/darkproject/terra_nova" \
    --eeprom-backing 0
"$PYTHON" "$REPO_ROOT/tools/safety_audit.py" \
    --hardware-map "$REPO_ROOT/docs/hardware_map.md" \
    --bin "$VIAL_QMK_DIR/darkproject_terra_nova_vial.bin" \
    --src-dir "$REPO_ROOT/firmware/westberry/wireless" \
    --eeprom-backing 0

echo "==> Packaging prebuilt/ & docs/firmware/ artifacts & SHA256SUMS.txt ..."
mkdir -p "$REPO_ROOT/prebuilt" "$REPO_ROOT/docs/firmware"
cp "$VIAL_QMK_DIR/darkproject_terra_nova_vial.bin" "$REPO_ROOT/prebuilt/darkproject_terra_nova_vial.bin"
cp "$VIAL_QMK_DIR/.build/darkproject_terra_nova_vial.hex" "$REPO_ROOT/prebuilt/darkproject_terra_nova_vial.hex"
(
    cd "$REPO_ROOT/prebuilt"
    shasum -a 256 darkproject_terra_nova_vial.bin darkproject_terra_nova_vial.hex > SHA256SUMS.txt
)
cp "$REPO_ROOT/prebuilt/darkproject_terra_nova_vial.bin" "$REPO_ROOT/docs/firmware/darkproject_terra_nova_vial.bin"
cp "$REPO_ROOT/prebuilt/SHA256SUMS.txt" "$REPO_ROOT/docs/firmware/SHA256SUMS.txt"
cat "$REPO_ROOT/prebuilt/SHA256SUMS.txt"
echo "==> Build & verification COMPLETE!"
