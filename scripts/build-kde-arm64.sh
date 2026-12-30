#!/usr/bin/env bash
set -euo pipefail

SRC_ROOT="/home/Ximi/kde/src"
EXTRA_SRC="/home/Ximi/vayu-mx-linux/src"
TOOLCHAIN="/home/Ximi/vayu-mx-linux/aarch64-toolchain.cmake"
QT_HOST="/home/Ximi/kde/qt6"
QT_STAGE="/home/Ximi/vayu-mx-linux/opt-kde-arm64/qt6"
USR_STAGE="/home/Ximi/vayu-mx-linux/opt-kde-arm64/usr"
HOST_USR="/home/Ximi/kde/usr"
HOST_TOOLS="/home/Ximi/vayu-mx-linux/host-tools"
BUILD_ROOT="/home/Ximi/vayu-mx-linux/build-arm64/kde"
LOG_ROOT="/home/Ximi/vayu-mx-linux/build-arm64/kde-logs"
ORDER_FILE="/home/Ximi/vayu-mx-linux/plasma684-order.txt"
JOBS=16

export QML_IMPORT_PATH="$USR_STAGE/lib/qml:$QT_STAGE/qml"
export QML2_IMPORT_PATH="$QML_IMPORT_PATH"
export PKG_CONFIG_SYSROOT_DIR="/home/Ximi/vayu-mx-linux/sysroot-arm64"
export PKG_CONFIG_LIBDIR="/home/Ximi/vayu-mx-linux/sysroot-arm64/usr/lib/aarch64-linux-gnu/pkgconfig:/home/Ximi/vayu-mx-linux/sysroot-arm64/usr/share/pkgconfig"

mkdir -p "$USR_STAGE" "$BUILD_ROOT" "$LOG_ROOT"

build_one() {
  local name="$1"
  local src="$2"
  local bld="$BUILD_ROOT/$name"
  local log="$LOG_ROOT/$name"
  local stamp="$BUILD_ROOT/.done-$name"

  if [ -f "$stamp" ]; then
    echo "SKIP (done): $name"
    return 0
  fi
  if [ ! -f "$src/CMakeLists.txt" ]; then
    echo "SKIP (no CMakeLists): $name ($src)"
    return 0
  fi

  echo "=========================================="
  echo "BUILD: $name ($(date +%H:%M:%S))"
  echo "=========================================="
  rm -rf "$bld"
  mkdir -p "$bld"

  local extra_flags=()
  local host_tooling="$HOST_USR/lib/x86_64-linux-gnu/cmake"
  case "$name" in
    polkit-qt-1)
      extra_flags+=("-DQT_MAJOR_VERSION=6")
      ;;
    breeze-icons)
      host_tooling="$HOST_USR/lib/x86_64-linux-gnu/cmake;$HOST_TOOLS"
      extra_flags+=("-DWITH_ICONS_LIBRARY=ON" "-DWITH_ICON_GENERATION=ON")
      ;;
    kholidays)
      extra_flags+=("-DFLEX_INCLUDE_DIR=/usr/include")
      ;;
    ktextwidgets)
      extra_flags+=("-DWITH_TEXT_TO_SPEECH=OFF")
      ;;
    kwin)
      extra_flags+=("-DKWIN_BUILD_TESTING=OFF" "-DKWIN_BUILD_ACTIVITIES=ON" "-DVulkan_INCLUDE_DIR=/home/Ximi/kde/src/Vulkan-Headers/include" "-DCMAKE_CXX_FLAGS=-march=armv8.2-a+crypto -O2 -I/home/Ximi/kde/src/Vulkan-Headers/include")
      ;;
    plasma-workspace)
      extra_flags+=("-DBUILD_TESTING=OFF")
      ;;
    breeze|plasma-integration)
      extra_flags+=("-DBUILD_QT5=OFF")
      ;;
  esac

  cd "$bld"
  cmake -G Ninja "$src" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/opt/kde/usr \
    -DCMAKE_STAGING_PREFIX="$USR_STAGE" \
    -DCMAKE_PREFIX_PATH="$USR_STAGE;$QT_STAGE" \
    -DQT_HOST_PATH="$QT_HOST" \
    -DQT_HOST_PATH_CMAKE_DIR="$QT_HOST/lib/cmake" \
    -DKF6_HOST_TOOLING="$host_tooling" \
    -DBUILD_TESTING=OFF \
    -DBUILD_PYTHON_BINDINGS=OFF \
    -DBUILD_QT5=OFF \
    -DBUILD_WITH_QT6=ON \
    -DBUILD_DOC=OFF \
    -DBUILD_QCH=OFF \
    -DENABLE_BSYMBOLICFUNCTIONS=OFF \
    -DPython3_EXECUTABLE=/usr/bin/python3 \
    -DPython_EXECUTABLE=/usr/bin/python3 \
    "${extra_flags[@]}" \
    > "$log-configure.log" 2>&1 || { echo "CONFIGURE FAILED: $name"; tail -n 25 "$log-configure.log"; exit 1; }
  cmake --build . --parallel "$JOBS" > "$log-build.log" 2>&1 || { echo "BUILD FAILED: $name"; tail -n 30 "$log-build.log"; exit 1; }
  python3 - "$USR_STAGE" << "PY"
from pathlib import Path
import sys
stage = sys.argv[1]
for f in Path(".").rglob("cmake_install.cmake"):
    t = f.read_text()
    if "/opt/kde/usr" in t:
        t = t.replace('DESTINATION "/opt/kde/usr', f'DESTINATION "{stage}')
        f.write_text(t)
PY
  cmake --install . > "$log-install.log" 2>&1 || { echo "INSTALL FAILED: $name"; tail -n 20 "$log-install.log"; exit 1; }
  touch "$stamp"
  echo "DONE: $name ($(date +%H:%M:%S))"
}

build_one "extra-cmake-modules" "$SRC_ROOT/extra-cmake-modules"
build_one "polkit-qt-1" "$EXTRA_SRC/polkit-qt-1"
# Ensure breeze-icons builds before kiconthemes
build_one "breeze-icons" "$SRC_ROOT/breeze-icons"

while IFS= read -r mod; do
  [ -z "$mod" ] && continue
  [ "$mod" = "extra-cmake-modules" ] && continue
  [ "$mod" = "breeze-icons" ] && continue
  build_one "$mod" "$SRC_ROOT/$mod"
done < "$ORDER_FILE"

echo "ALL_PLASMA_684_DONE"
du -sh "$USR_STAGE" "$QT_STAGE"
