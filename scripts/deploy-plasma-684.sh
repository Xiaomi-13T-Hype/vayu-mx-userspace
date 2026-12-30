#!/usr/bin/env bash
set -euo pipefail

HOST="${1:-root@192.168.70.41}"
TARBALL="/home/Ximi/vayu-mx-linux/plasma-684-arm64.tar.gz"

echo "=== 1. Backup /home/Ximi/.config on vayu ==="
ssh -o ConnectTimeout=5 "$HOST" 'tar -czf /root/ximi-config-backup-$(date +%Y%m%d-%H%M%S).tar.gz -C /home/Ximi .config && ls -lh /root/ximi-config-backup-*.tar.gz | tail -n 1'

echo "=== 2. Upload and extract /opt/kde ==="
scp "$TARBALL" "$HOST:/tmp/plasma-684-arm64.tar.gz"
ssh "$HOST" '
set -e
rm -rf /opt/kde.new
mkdir -p /opt/kde.new
tar -C /opt/kde.new -xzf /tmp/plasma-684-arm64.tar.gz
rm -f /tmp/plasma-684-arm64.tar.gz
rm -rf /opt/kde.old
[ -d /opt/kde ] && mv /opt/kde /opt/kde.old || true
mv /opt/kde.new /opt/kde
rm -rf /opt/kde.old
chown -R root:root /opt/kde
chmod -R a+rX /opt/kde

# Build filtered /usr/share without old Debian Plasma 6.3.6 dirs
rm -rf /opt/kde/share-filtered
mkdir -p /opt/kde/share-filtered
for entry in /usr/share/*; do
    base=$(basename "$entry")
    case "$base" in
        plasma|plasma5support|kwin|krunner|kstyle|kinfocenter|systemsettings|ksysguard)
            continue
            ;;
    esac
    ln -s "$entry" "/opt/kde/share-filtered/$base"
done

# Create wrapper preserving all user configs and NOT touching SDDM keyboard
cat << "WRAP" > /usr/local/bin/startplasma-684-wayland
#!/bin/sh
export PATH="/opt/kde/usr/bin:/opt/kde/qt6/bin:$PATH"
export LD_LIBRARY_PATH="/opt/kde/wayland:/opt/kde/usr/lib:/opt/kde/qt6/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QML2_IMPORT_PATH="/opt/kde/usr/lib/qml:/opt/kde/qt6/qml"
export QML_IMPORT_PATH="$QML2_IMPORT_PATH"
export QT_PLUGIN_PATH="/opt/kde/usr/lib/plugins:/opt/kde/qt6/plugins"
export XDG_DATA_DIRS="/opt/kde/usr/share:/opt/kde/share-filtered"
export XDG_CONFIG_DIRS="/opt/kde/usr/etc/xdg:/etc/xdg"
export KDE_FULL_SESSION=true
export KDE_SESSION_VERSION=6
export XDG_CURRENT_DESKTOP=KDE
export XDG_MENU_PREFIX=plasma-
export XDG_SESSION_TYPE=wayland
export QT_WAYLAND_DISABLE_WINDOWDECORATION=0
if [ -x /usr/bin/dbus-run-session ] && [ -z "$DBUS_SESSION_BUS_ADDRESS" ]; then
    exec /usr/bin/dbus-run-session /opt/kde/usr/bin/startplasma-wayland "$@"
fi
exec /opt/kde/usr/bin/startplasma-wayland "$@"
WRAP
chmod +x /usr/local/bin/startplasma-684-wayland

cat << "DESK" > /usr/share/wayland-sessions/plasma-684-wayland.desktop
[Desktop Entry]
Exec=/usr/local/bin/startplasma-684-wayland
TryExec=/opt/kde/usr/bin/startplasma-wayland
DesktopNames=KDE
Name=Plasma 6.8.4 (Wayland)
Comment=KDE Plasma 6.8.4 built with Qt 6.11.3 (GLES2)
DESK

# Quick ldd sanity check
echo "=== ldd check kwin_wayland ==="
LD_LIBRARY_PATH="/opt/kde/wayland:/opt/kde/usr/lib:/opt/kde/qt6/lib" ldd /opt/kde/usr/bin/kwin_wayland | grep "not found" || echo "ALL_LIBS_FOUND: kwin_wayland"
echo "=== ldd check plasmashell ==="
LD_LIBRARY_PATH="/opt/kde/wayland:/opt/kde/usr/lib:/opt/kde/qt6/lib" ldd /opt/kde/usr/bin/plasmashell | grep "not found" || echo "ALL_LIBS_FOUND: plasmashell"
echo "=== ldd check systemsettings ==="
LD_LIBRARY_PATH="/opt/kde/wayland:/opt/kde/usr/lib:/opt/kde/qt6/lib" ldd /opt/kde/usr/bin/systemsettings | grep "not found" || echo "ALL_LIBS_FOUND: systemsettings"
'
echo "DEPLOY_DONE"
