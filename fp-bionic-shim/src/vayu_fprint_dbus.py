#!/usr/bin/env python3
"""Lightweight net.reactivated.Fprint D-Bus bridge over vayu_fpd (no fprintd/systemd)."""
import os
import socket
import threading
import gi
gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib

BUS_NAME = "net.reactivated.Fprint"
MGR_PATH = "/net/reactivated/Fprint/Manager"
DEV_PATH = "/net/reactivated/Fprint/Device/0"
SOCK_PATH = "/opt/android-fp/data/vayu-fp.sock"
TPL_PATH = "/var/lib/tz-qsee-fingerprintd/templates/finger_0_0.so"
TPL_BAK = "/var/lib/tz-qsee-fingerprintd/templates/finger_0_0_bak.so"
FINGER_META = "/var/lib/tz-qsee-fingerprintd/enrolled_finger.txt"

INTROSPECTION_MGR = """
<node>
  <interface name="net.reactivated.Fprint.Manager">
    <method name="GetDevices">
      <arg type="ao" name="devices" direction="out"/>
    </method>
    <method name="GetDefaultDevice">
      <arg type="o" name="device" direction="out"/>
    </method>
  </interface>
</node>
"""

INTROSPECTION_DEV = """
<node>
  <interface name="net.reactivated.Fprint.Device">
    <method name="ListEnrolledFingers">
      <arg type="s" name="username" direction="in"/>
      <arg type="as" name="enrolled_fingers" direction="out"/>
    </method>
    <method name="DeleteEnrolledFingers">
      <arg type="s" name="username" direction="in"/>
    </method>
    <method name="DeleteEnrolledFingers2"/>
    <method name="DeleteEnrolledFinger">
      <arg type="s" name="finger_name" direction="in"/>
    </method>
    <method name="Claim">
      <arg type="s" name="username" direction="in"/>
    </method>
    <method name="Release"/>
    <method name="VerifyStart">
      <arg type="s" name="finger_name" direction="in"/>
    </method>
    <method name="VerifyStop"/>
    <method name="EnrollStart">
      <arg type="s" name="finger_name" direction="in"/>
    </method>
    <method name="EnrollStop"/>
    <signal name="VerifyFingerSelected">
      <arg type="s" name="finger_name"/>
    </signal>
    <signal name="VerifyStatus">
      <arg type="s" name="result"/>
      <arg type="b" name="done"/>
    </signal>
    <signal name="EnrollStatus">
      <arg type="s" name="result"/>
      <arg type="b" name="done"/>
    </signal>
    <property type="s" name="name" access="read"/>
    <property type="i" name="num-enroll-stages" access="read"/>
    <property type="s" name="scan-type" access="read"/>
    <property type="b" name="finger-present" access="read"/>
    <property type="b" name="finger-needed" access="read"/>
  </interface>
</node>
"""

HINT_MAP = {
    1025: "enroll-remove-and-retry",
    1026: "enroll-retry-scan",
    1028: "enroll-retry-scan",
    1029: "enroll-swipe-too-short",
}


class FprintService:
    def __init__(self, conn):
        self.conn = conn
        self.claimed = False
        self.claimed_user = ""
        self.active_sock = None
        self.stop_flag = False
        self.num_stages = 26
        self.finger_present = False
        self.finger_needed = False

        self.mgr_info = Gio.DBusNodeInfo.new_for_xml(INTROSPECTION_MGR)
        self.dev_info = Gio.DBusNodeInfo.new_for_xml(INTROSPECTION_DEV)

        conn.register_object(
            MGR_PATH,
            self.mgr_info.interfaces[0],
            self.on_mgr_call,
            None,
            None,
        )
        conn.register_object(
            DEV_PATH,
            self.dev_info.interfaces[0],
            self.on_dev_call,
            self.on_dev_get_prop,
            None,
        )

    def _enrolled_finger(self):
        if not os.path.exists(TPL_PATH):
            return []
        try:
            with open(FINGER_META, "r", encoding="utf-8") as f:
                name = f.read().strip()
                if name:
                    return [name]
        except OSError:
            pass
        return ["right-index-finger"]

    def _save_finger(self, name):
        try:
            with open(FINGER_META, "w", encoding="utf-8") as f:
                f.write((name or "right-index-finger").strip() + "\n")
        except OSError:
            pass

    def _delete_templates(self):
        for p in (TPL_PATH, TPL_BAK, FINGER_META):
            try:
                os.unlink(p)
            except OSError:
                pass
        try:
            s = socket.socket(socket.AF_UNIX)
            s.settimeout(2.0)
            s.connect(SOCK_PATH)
            s.sendall(b"REMOVE\n")
            s.recv(64)
            s.close()
        except OSError:
            pass

    def _stop_active(self):
        self.stop_flag = True
        self.finger_needed = False
        s = self.active_sock
        self.active_sock = None
        if s is not None:
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                s.close()
            except OSError:
                pass

    def _emit_signal(self, sig, variant):
        GLib.idle_add(
            lambda: (
                self.conn.emit_signal(
                    None, DEV_PATH, "net.reactivated.Fprint.Device", sig, variant
                ),
                False,
            )[1]
        )

    def _emit_props(self, changed):
        v_changed = {k: GLib.Variant("b", v) for k, v in changed.items()}
        body = GLib.Variant("(sa{sv}as)", ("net.reactivated.Fprint.Device", v_changed, []))
        GLib.idle_add(
            lambda: (
                self.conn.emit_signal(
                    None, DEV_PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged", body
                ),
                False,
            )[1]
        )

    def on_mgr_call(self, _conn, _sender, _path, _iface, method, _params, inv):
        if method == "GetDevices":
            inv.return_value(GLib.Variant("(ao)", ([DEV_PATH],)))
        elif method == "GetDefaultDevice":
            inv.return_value(GLib.Variant("(o)", (DEV_PATH,)))
        else:
            inv.return_error_literal(Gio.dbus_error_quark(), Gio.DBusError.UNKNOWN_METHOD, method)

    def on_dev_get_prop(self, _conn, _sender, _path, _iface, prop):
        if prop == "name":
            return GLib.Variant("s", "Goodix GF_CHIP_3626ZS1 (vayu)")
        if prop == "num-enroll-stages":
            return GLib.Variant("i", self.num_stages)
        if prop == "scan-type":
            return GLib.Variant("s", "press")
        if prop == "finger-present":
            return GLib.Variant("b", self.finger_present)
        if prop == "finger-needed":
            return GLib.Variant("b", self.finger_needed)
        return None

    def _run_enroll(self, finger_name):
        self.stop_flag = False
        try:
            s = socket.socket(socket.AF_UNIX)
            s.connect(SOCK_PATH)
            self.active_sock = s
            s.sendall(b"ENROLL 90\n")
            f = s.makefile("r", encoding="utf-8", errors="replace")
            for raw in f:
                if self.stop_flag:
                    break
                line = raw.strip()
                if not line:
                    continue
                if line == "START":
                    self.finger_needed = True
                    self._emit_props({"finger-needed": True})
                elif line.startswith("PROGRESS "):
                    parts = line.split()
                    if len(parts) == 3:
                        rem, total = int(parts[1]), int(parts[2])
                        if total > 0 and total != self.num_stages:
                            self.num_stages = total
                        if rem == 0:
                            self._save_finger(finger_name)
                            self.finger_needed = False
                            self._emit_props({"finger-needed": False})
                            self._emit_signal(
                                "EnrollStatus", GLib.Variant("(sb)", ("enroll-completed", True))
                            )
                        else:
                            self._emit_signal(
                                "EnrollStatus", GLib.Variant("(sb)", ("enroll-stage-passed", False))
                            )
                elif line.startswith("HINT "):
                    try:
                        code = int(line.split()[1])
                        res = HINT_MAP.get(code, "enroll-retry-scan")
                    except Exception:
                        res = "enroll-retry-scan"
                    self._emit_signal("EnrollStatus", GLib.Variant("(sb)", (res, False)))
                elif line == "DONE":
                    self._save_finger(finger_name)
                    self.finger_needed = False
                    self._emit_props({"finger-needed": False})
                    break
                elif line.startswith("ERR"):
                    self.finger_needed = False
                    self._emit_props({"finger-needed": False})
                    self._emit_signal(
                        "EnrollStatus", GLib.Variant("(sb)", ("enroll-failed", True))
                    )
                    break
        except OSError:
            if not self.stop_flag:
                self._emit_signal(
                    "EnrollStatus", GLib.Variant("(sb)", ("enroll-failed", True))
                )
        finally:
            self.finger_needed = False
            self._emit_props({"finger-needed": False})
            self._stop_active()

    def _run_verify(self, finger_name):
        self.stop_flag = False
        self._emit_signal(
            "VerifyFingerSelected", GLib.Variant("(s)", (finger_name or "any",))
        )
        try:
            s = socket.socket(socket.AF_UNIX)
            s.connect(SOCK_PATH)
            self.active_sock = s
            s.sendall(b"AUTH 20\n")
            self.finger_needed = True
            self._emit_props({"finger-needed": True})
            resp = s.recv(64).decode("utf-8", errors="replace").strip()
            self.finger_needed = False
            self._emit_props({"finger-needed": False})
            if not self.stop_flag:
                res = "verify-match" if resp == "OK" else "verify-no-match"
                self._emit_signal("VerifyStatus", GLib.Variant("(sb)", (res, True)))
        except OSError:
            if not self.stop_flag:
                self._emit_signal(
                    "VerifyStatus", GLib.Variant("(sb)", ("verify-no-match", True))
                )
        finally:
            self.finger_needed = False
            self._emit_props({"finger-needed": False})
            self._stop_active()

    def on_dev_call(self, _conn, _sender, _path, _iface, method, params, inv):
        if method == "ListEnrolledFingers":
            inv.return_value(GLib.Variant("(as)", (self._enrolled_finger(),)))
        elif method in ("DeleteEnrolledFingers", "DeleteEnrolledFingers2", "DeleteEnrolledFinger"):
            self._stop_active()
            self._delete_templates()
            inv.return_value(None)
        elif method == "Claim":
            self.claimed = True
            self.claimed_user = params.unpack()[0]
            inv.return_value(None)
        elif method == "Release":
            self._stop_active()
            self.claimed = False
            self.claimed_user = ""
            inv.return_value(None)
        elif method == "EnrollStart":
            finger_name = params.unpack()[0] or "right-index-finger"
            self._stop_active()
            for p in (TPL_PATH, TPL_BAK):
                try:
                    os.unlink(p)
                except OSError:
                    pass
            inv.return_value(None)
            threading.Thread(target=self._run_enroll, args=(finger_name,), daemon=True).start()
        elif method == "EnrollStop":
            self._stop_active()
            inv.return_value(None)
        elif method == "VerifyStart":
            finger_name = params.unpack()[0] or "any"
            self._stop_active()
            inv.return_value(None)
            threading.Thread(target=self._run_verify, args=(finger_name,), daemon=True).start()
        elif method == "VerifyStop":
            self._stop_active()
            inv.return_value(None)
        else:
            inv.return_error_literal(Gio.dbus_error_quark(), Gio.DBusError.UNKNOWN_METHOD, method)


def main():
    loop = GLib.MainLoop()
    holder = {}

    def on_bus_acquired(conn, _name):
        holder["svc"] = FprintService(conn)

    def on_name_lost(_conn, _name):
        loop.quit()

    Gio.bus_own_name(
        Gio.BusType.SYSTEM,
        BUS_NAME,
        Gio.BusNameOwnerFlags.ALLOW_REPLACEMENT | Gio.BusNameOwnerFlags.REPLACE,
        on_bus_acquired,
        None,
        on_name_lost,
    )
    loop.run()


if __name__ == "__main__":
    main()
