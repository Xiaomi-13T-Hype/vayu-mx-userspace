# Main Status

- Device: Xiaomi Poco X3 Pro (`vayu`)
- SoC: Qualcomm Snapdragon 860 (`SM8150-AC` / `msmnile`)
- CPU: Octa-core (1x Kryo 485 Prime + 3x Kryo 485 Gold + 4x Kryo 485 Silver)
- GPU: Qualcomm Adreno 640
- RAM: 6GB / 8GB LPDDR4X
- Storage: 128GB / 256GB UFS 3.1
- Display: 6.67" FHD+ IPS LCD (1080 x 2400), 120Hz (Huaxing / Tianma NT36672C)
- Battery: 5160mAh
- Tested Firmware Base: MIUI `V14.0.3.0.TJUMIXM` (Global)

> [!IMPORTANT]
> This project is in active development. MX Linux (`trixie` `arm64`) with `sysvinit` + `elogind` + KDE Plasma 6.8.4 (Desktop & Plasma Mobile Wayland) boots and is daily-drivable over Wi-Fi/USB. Tested on **MIUI `V14.0.3.0.TJUMIXM` (Global)** firmware (CVD `2.4`), **Huaxing** panel DTB, and **Goodix `GF_CHIP_3626ZS1`** fingerprint sensor. Modem, mobile data (SIM slot 2), Wi-Fi, Bluetooth, GPS/GNSS, SLPI sensors/auto-rotation, audio, torch/LED, fingerprint, suspend, and voice call downlink are working. In-call mic & hardware volume sync were just deployed and await live confirmation; cameras are not brought up yet.

| Feature | Notes | Status |
|---|---|---|
| Linux Boot | Liquorix Kernel `7.1.12-lqx2-sm8150-dirty` (`v31-slpi-clean.img`; `WORKING.img` still `v29`) | ✅ |
| KDE Plasma Desktop | MX Linux (`trixie` `arm64`) + `sysvinit` + `elogind` + Plasma 6.8.4 Wayland (`/opt/kde`) | ✅ |
| Plasma Mobile | `plasma-mobile` 6.8.4 + `plasma-settings` + `vayu-auto-mode` (desktop ↔ mobile) | ✅ |
| Internal Storage | UFS (`userdata` rootfs) | ✅ |
| microSD | Untested | ❌ |
| Display | 1080 × 2400, 120Hz (`Scale=2`, `540×1200` logical) | ✅ |
| Touchscreen | `NVTCapacitiveTouchScreen`, multi-touch | ✅ |
| GPU | Adreno 640 (`msm` / Freedreno) | ✅ |
| Side Buttons | Vol+ / Vol−, Power | ✅ |
| Battery | 5160mAh reporting | ✅ |
| Charging | `bq25970` + `vayu-hypercharge` | ✅ |
| USB | USB Type-C gadget (`ttyACM0` serial console, 115200) | ✅ |
| USB OTG / Display Out | USB 2.0 only (no DisplayPort Alt Mode hardware); external HID tested via `vayu-auto-mode` | ⚠️ |
| Wi-Fi | `ath10k_snoc` (WCN3990, stable via NetworkManager) | ✅ |
| Bluetooth | `wcn399x` (`hci0`, `BlueZ 5.82`) | ✅ |
| Cellular Modem | QMI/QRTR (`modem` remoteproc running, `MegaFon RUS`, LTE/UMTS) | ✅ |
| SIM Detection | Dual Nano-SIM (Slot 2 working via `vayu-sim-init` + QMI DSD `0x004E`; Slot 1 untested) | ⚠️ |
| Cellular Calls | `q6voice` CVD 2.4 (`11C05000`, `q6cvs` + `CVP V3`, ringback & caller audio OK; mic & new hw volume sync pending retest) | ⚠️ |
| Cellular Data | Mobile internet on SIM slot 2 (`dns-priority`) | ✅ |
| SMS | `sm.puri.Chatty` + polkit rules installed, untested | ❌ |
| GPS / GNSS | Working | ✅ |
| Audio | Dual stereo speakers (`TAS2562` `1-004c` + `TAS2564` `1-004d`, `QUAT_MI2S_RX`, PipeWire) | ✅ |
| Microphone | Internal mic (`wcd934x`, `SLIMBUS_0_TX`, `ADC1`/`ADC3`, PipeWire) | ✅ |
| 3.5mm Audio Jack | `wcd934x` MBHC registered, untested with headset | ❌ |
| Vibration Motor | Untested / unconfirmed | ❌ |
| Sensors | SLPI FastRPC (`qcom_scm_assign_mem`), `hexagonrpcd`, `iio-sensor-proxy` (accel, light, prox, mag) | ✅ |
| Auto-Rotation | `ACCEL_MOUNT_MATRIX="-1, 0, 0; 0, -1, 0; 0, 0, 1"`, verified right direction | ✅ |
| Rear Cameras | `imx582`, `ov8856`, `ov02b1b`/`hi259` (not brought up yet) | ❌ |
| Front Camera | `s5k3t2` (not brought up yet) | ❌ |
| Camera Flash | `white:flash` (`vayu-flash`, non-root via udev) | ✅ |
| Notification LED | `white:indicator` | ✅ |
| Video Decode | Untested | ❌ |
| Reboot / Poweroff | Works cleanly | ✅ |
| Suspend | Deep Sleep / Suspend works | ✅ |
| Fingerprint Scanner | Goodix `GF_CHIP_3626ZS1` (`qcom_qseecom_mobile` + `vayu-fprint-dbus` + PAM; `fpc1020` not wired to D-Bus) | ✅ |

# Detailed Status

## Display

| Feature | Notes | Status |
|---|---|---|
| Display Output | FHD+ 1080 × 2400 (NT36672C) | ✅ |
| Refresh Rate | 120Hz | ✅ |
| Scaling | `Scale=2` (`540×1200` logical, `Xwayland Scale=2`, `Xft.dpi=192`) | ✅ |
| Touchscreen | `NVTCapacitiveTouchScreen` | ✅ |
| Multi-touch | Multi-touch support | ✅ |
| Auto-Rotation | `iio-sensor-proxy` + `ACCEL_MOUNT_MATRIX` | ✅ |

## GPU

| Feature | Notes | Status |
|---|---|---|
| GPU Detection | Qualcomm Adreno 640 | ✅ |
| GPU Acceleration | Freedreno / Mesa | ✅ |
| Display Acceleration | KDE Plasma 6.8.4 & Plasma Mobile Wayland | ✅ |

## Sensors

| Feature | Notes | Status |
|---|---|---|
| SLPI Remoteproc | Boots cleanly with `qcom_scm_assign_mem(HLOS + SSC_Q6)` | ✅ |
| Accelerometer | `LSM6DSO` via `ssccli` / `iio-sensor-proxy` | ✅ |
| Magnetometer / Compass | Verified via `ssccli` (`233°`) | ✅ |
| Light Sensor | Verified via `ssccli` (`lux`) | ✅ |
| Proximity Sensor | Verified via `ssccli` (`NEAR`/`FAR`) | ✅ |

## Connectivity

| Feature | Notes | Status |
|---|---|---|
| Wi-Fi | `ath10k_snoc` (WCN3990), stable via NetworkManager (`dns-priority 50`) | ✅ |
| Bluetooth | `wcn399x` (`hci0`, `BlueZ 5.82`) | ✅ |
| GPS / GNSS | Working | ✅ |
| Cellular Modem | `modem` remoteproc + QMI/QRTR + ModemManager | ✅ |
| SIM Slot 2 | Active & registered (`MegaFon RUS`, LTE / UMTS CSFB) | ✅ |
| SIM Slot 1 | Untested | ❌ |
| Cellular Data | Working on SIM slot 2 (`dns-priority 200`) | ✅ |
| Cellular Calls | `q6voice` CVD 2.4 (`11C05000`, `q6cvs` + `CVP V3` + `tx_topo=0x10f89` / `rx_topo=0x10f77`); ringback & caller audio verified, mic & TAS2562 hw volume sync pending retest | ⚠️ |
| SMS | Polkit rules configured, untested | ❌ |

## USB

| Feature | Notes | Status |
|---|---|---|
| USB Type-C | USB 2.0 only (no DisplayPort Alt Mode) | ✅ |
| USB Charging | `bq25970` + `vayu-hypercharge` | ✅ |
| USB Serial Console | `/dev/ttyACM0` gadget (115200, root autologin) | ✅ |
| USB Host / OTG | External HID detection in `vayu-auto-mode` | ⚠️ |

## Audio

| Feature | Notes | Status |
|---|---|---|
| Bottom / Top Speakers | `TAS2562` (`1-004c`) + `TAS2564` (`1-004d`) via `QUAT_MI2S_RX` | ✅ |
| Internal Microphone | `wcd934x` (`SLIMBUS_0_TX`, `ADC1`/`ADC3`) + PipeWire | ✅ |
| Voice Call Audio (`q6voice`) | CVD 2.4 (`11C05000`), `vayu-voice-audio` keepalive; hw volume sync added (pending retest) | ⚠️ |
| 3.5mm Audio Jack | `wcd934x` MBHC registered, untested | ❌ |

## Storage

| Feature | Notes | Status |
|---|---|---|
| UFS Storage | 128GB / 256GB variants (`userdata` rootfs) | ✅ |
| microSD | Untested | ❌ |

## Power

| Feature | Notes | Status |
|---|---|---|
| Battery Detection | 5160mAh reporting | ✅ |
| Battery Percentage | Battery reporting | ✅ |
| Charging | `bq25970` + `vayu-hypercharge` (`S01vayu-hypercharge`) | ✅ |
| Power / Volume Buttons | Functional | ✅ |
| Deep Sleep / Suspend | Working | ✅ |
| Notification LED | `white:indicator` | ✅ |

## Security / Biometrics

| Feature | Notes | Status |
|---|---|---|
| TrustZone / QSEECom | `qcom_qseecom_mobile` + `tz_listener` (FS/GPFS) | ✅ |
| Fingerprint Sensor | Goodix `GF_CHIP_3626ZS1` (`goodix_vayu` + `vayu_fpd`) | ✅ |
| D-Bus / PAM Integration | `vayu-fprint-dbus` (`net.reactivated.Fprint`), `pam_vayu_fp` | ✅ |

## Cameras

| Feature | Notes | Status |
|---|---|---|
| Main Camera | `imx582` (not brought up) | ❌ |
| Ultrawide Camera | `ov8856` (not brought up) | ❌ |
| Front Camera | `s5k3t2` (not brought up) | ❌ |
| Macro / Depth | `ov02b1b` / `hi259` (not brought up) | ❌ |
| Camera Flash | `white:flash` (`vayu-flash`, non-root via udev) | ✅ |

## Boot Progress

| Milestone | Status |
|---|---|
| Bootloader (`linux-boot-lqx71-v31-slpi-clean.img`) | ✅ |
| Linux Kernel (`7.1.12-lqx2-sm8150-dirty`) | ✅ |
| `sysvinit` + `elogind` | ✅ |
| SSH over Wi-Fi / USB Serial (`ttyACM0`) | ✅ |
| Wayland Display Server | ✅ |
| KDE Plasma 6.8.4 Desktop | ✅ |
| Plasma Mobile 6.8.4 + Auto Mode Switching | ✅ |

---

## Status Legend

- ✅ Working
- ⚠️ Partially working
- ❌ Not working / Not reached / Not confirmed
