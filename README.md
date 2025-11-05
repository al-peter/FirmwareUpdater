# FirmwareUpdater (Qt/Windows)

**Purpose:** a Windows desktop utility that:
- downloads **firmware over FTPS** (WinSCP.com, TLS with certificate pinning),
- installs it to **Orange Pi** over **SSH** (Plink + PSCP): backs up `/usr/sbin/wfb_server`
- can send arbitrary files via **MAVLink File Transfer Protocol** (UDP) with auto-target detection from HEARTBEAT.

Built with **Qt (Widgets)**. FTPS credentials are **encrypted with DPAPI** and not stored in plaintext after the first launch. A **temporary FTPS URL override** is supported (you may embed username/password and fingerprint directly in the link).

---

## Features

- **FTPS download** (Explicit FTPS, `ftpes://`) via a WinSCP script  
  - **TLS certificate pinning** (`-certificate="..."`)  
- **SSH deployment**  
  - **SSH host-key pinning** (extracted via `plink -v`, passed as `-hostkey ...`)  
  - If `/usr/sbin/wfb_server` exists → rename to `wfb_server_backup_DDMMYY[_N]`  
  - Recursive upload of `wfb_server`, then `chmod -R a+x`  
  - For IPs matching `*.75` → auto-update `wlan = ...` from `iwconfig` (interfaces like `wlx************`)  
  - Device **reboot** at the end
- **MAVLink FTP** (UDP)  
  - Listens on `14551`, auto-targets by HEARTBEAT (default target port `14550`)  
  - Packet flow: `CreateFile` → `WriteFile` (chunk + offset) → `TerminateSession`  
  - Handles **ACK/NAK**, timeouts, and retries
- **Config security**  
  - On first run, **DPAPI** encrypts `[ftps]` `user/password` into `user_enc/pass_enc` and removes plaintext keys  
  - Encrypted creds are **bound to the Windows user/machine** (cannot be safely moved)

---

## Requirements

- **Windows 10/11**  
- **Qt 5.15+** or **Qt 6.x** (Widgets, Concurrent, Network)  
- Tools under `tools/`:
  - `WinSCP.com`
  - `plink.exe`, `pscp.exe` (PuTTY)
- MAVLink C headers (e.g., vendored `third_party/mavlink` with `c_library_v2`) or system-available `mavlink.h`

---

## Build

- **Qt Creator**: open `FirmwareUpdater.pro` (qmake) or `CMakeLists.txt` (if provided), build for Release/Debug.  
- Make sure Qt modules **Widgets**, **Network**, **Concurrent** are enabled.  
- Add include path for `mavlink.h` (e.g., `third_party/mavlink/c_library_v2`).

---

## FTPS URL Override (optional)

You can temporarily override `[ftps]` settings from the UI (context menu on the URL field).  
Supported forms (the app normalizes/percent-encodes as needed):
- Example: ftps://host:port/remote/path/#fp=AA:BB:...:ZZ

---

## Usage

1. Put `WinSCP.com`, `plink.exe`, `pscp.exe` into `tools/`.  
2. Fill `FirmwareUpdater.ini` (`[ftps]`, `[ssh]`, `[devices]`).  
3. Start the app.  
4. **Download Firmware**: pulls firmware to `data/` via FTPS (shows progress/speed).  
5. **Update \<device\>**: backs up existing `wfb_server`, uploads new one, fixes permissions, updates `wlan` for `*.75`, and reboots.  
6. **Send File (MAVLink FTP)**: waits for HEARTBEAT → select any file → transfer (ACK/NAK with retries).

---

## Prepare the Orange Pi

- if /usr/sbin/wfb_server does not exist
sudo /usr/bin/install -d -m 0777 /usr/sbin/wfb_server
- if /usr/sbin/wfb_server already exists
sudo chmod -R 0777 /usr/sbin/wfb_server



