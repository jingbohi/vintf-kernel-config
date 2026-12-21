#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")" && pwd)
NDK=${ANDROID_NDK_HOME:-/home/user/android-ndk-r31-beta1}
TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/linux-arm64/bin"
BUILD="$ROOT/build"
rm -rf "$BUILD"
mkdir -p "$BUILD" "$ROOT/out/zygisk"

COMMON_FLAGS=(-fPIC -O2 -std=c++17 -Wall -Wextra -Wno-unused-parameter)

build_abi() {
  local abi="$1"
  local triple="$2"
  local cxx="$TOOLCHAIN/${triple}33-clang++"
  if [ ! -x "$cxx" ]; then
    echo "clang++ not found: $cxx" >&2
    exit 1
  fi
  echo "Using $cxx"
  (cd "$ROOT/src" && "$cxx" "${COMMON_FLAGS[@]}" -c blobs.S -o "$BUILD/blobs_${abi}.o")
  (cd "$ROOT/src" && "$cxx" "${COMMON_FLAGS[@]}" -c module.cpp -o "$BUILD/module_${abi}.o")
  "$cxx" -shared -Wl,-soname,"${abi}.so" \
    -o "$ROOT/out/zygisk/${abi}.so" \
    "$BUILD/blobs_${abi}.o" "$BUILD/module_${abi}.o" -llog -static-libstdc++
  "$TOOLCHAIN/llvm-strip" --strip-unneeded "$ROOT/out/zygisk/${abi}.so"
  chmod 644 "$ROOT/out/zygisk/${abi}.so"
}

build_abi arm64-v8a aarch64-linux-android
build_abi armeabi-v7a armv7a-linux-androideabi

cp "$ROOT/module.prop" "$ROOT/customize.sh" "$ROOT/out/"
chmod 755 "$ROOT/out/customize.sh"
chmod 644 "$ROOT/out/module.prop"

python3 - "$ROOT/out" <<'PY'
import os, sys, zipfile
out = sys.argv[1]
zip_path = os.path.join(out, 'vintf-kernel-config.zip')
if os.path.exists(zip_path):
    os.remove(zip_path)
with zipfile.ZipFile(zip_path, 'w', compression=zipfile.ZIP_DEFLATED) as zf:
    for root, dirs, files in os.walk(out):
        dirs.sort()
        for name in sorted(files):
            if name == 'vintf-kernel-config.zip':
                continue
            full = os.path.join(root, name)
            rel = os.path.relpath(full, out)
            info = zipfile.ZipInfo(rel)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (os.stat(full).st_mode & 0xFFFF) << 16
            with open(full, 'rb') as f:
                zf.writestr(info, f.read())
PY

echo "Built:"
ls -lh "$ROOT/out/zygisk/"*.so "$ROOT/out/vintf-kernel-config.zip"
