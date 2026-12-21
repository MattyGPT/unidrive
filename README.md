<div align="center">

<img src="share/unidrive.svg" alt="UniDrive icon" width="76" height="76" />

# UniDrive

**Native Linux 2-way NAS sync desktop app, CLI, TUI, and Omarchy bar widget — powered by Unison + NFSv3.**

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Built with Qt6](https://img.shields.io/badge/Qt6-Quick%20%2B%20C%2B%2B17-41CD52.svg)](CMakeLists.txt)
[![Platforms](https://img.shields.io/badge/Linux-x86__64%20%7C%20aarch64-informational.svg)](#installation)

<br />

<img src="docs/screenshot-activity.png" alt="UniDrive Activity view on Omarchy dark theme" width="900" />

</div>

---

## Why UniDrive?

Synology Drive Client has no native Linux `aarch64` build, and raw cron/Unison scripts leave you blind to what is syncing, what failed, or whether your laptop is even on your home LAN.

**UniDrive** wraps real **Unison** profiles over **NFSv3** in a single, fast C++/Qt6 binary that powers four interfaces from one shared engine:

- **Native Desktop GUI** (`unidrive`) — keyboard-driven Qt Quick app that follows your Omarchy theme (light/dark, accent, Hyprland corner rounding) and display language live.
- **Omarchy Bar Widget** (`plugin/unidrive`) — Synology-Drive-style status icon (`idle`, animated `syncing`, dimmed `offline`/`paused`, urgent `warning`/`error`) and recent activity popover with **zero idle timers or background polling**.
- **Headless CLI** (`unidrive sync`, `status`, `history`, `pause`, `resume`) — structured `--json` output for systemd timers, scripts, and agents.
- **Interactive TUI** (`unidrive tui`) — zero-dependency ANSI terminal dashboard with live file-watched updates and single-key controls.

---

## Screenshots

### Adaptive Light & Dark Themes
UniDrive reads Omarchy's active palette (`colors.toml`), Hyprland corner radius, and language live — no restart required.

<table>
  <tr>
    <td width="50%">
      <img src="docs/screenshot-activity.png" alt="UniDrive dark theme" />
      <p align="center"><sub><b>Activity &amp; Transfer History</b> — Dark Theme (Tokyo Night)</sub></p>
    </td>
    <td width="50%">
      <img src="docs/screenshot-light.png" alt="UniDrive light theme" />
      <p align="center"><sub><b>Activity &amp; Transfer History</b> — Light Theme (Catppuccin Latte)</sub></p>
    </td>
  </tr>
</table>

### Profiles, Central Backups & Settings

<table>
  <tr>
    <td width="33%">
      <img src="docs/screenshot-profiles.png" alt="UniDrive Profiles editor" />
      <p align="center"><sub><b>Profiles</b> — Inspect &amp; edit <code>~/.unison/*.prf</code> with native portal folder picking and NFSv3 safety flags.</sub></p>
    </td>
    <td width="33%">
      <img src="docs/screenshot-backups.png" alt="UniDrive Backups and Issues" />
      <p align="center"><sub><b>Backups &amp; Issues</b> — Browse central <code>~/.unison/backup</code> versions and restore atomically with pre-restore safety copies.</sub></p>
    </td>
    <td width="33%">
      <img src="docs/screenshot-settings.png" alt="UniDrive Settings" />
      <p align="center"><sub><b>Settings</b> — Configure systemd timer intervals, optional local-change watching, NAS guards, and desktop notifications.</sub></p>
    </td>
  </tr>
</table>

---

## Architecture

Every surface talks to the same atomic state store (`~/.local/state/nas-sync/`) so background `systemd` runs, manual CLI commands, the GUI, the TUI, and the Omarchy bar widget always stay in sync with zero polling overhead:

```mermaid
flowchart LR
    Timer["systemd user timer<br/>(nas-sync.timer)"] --> Engine
    CLI["CLI / TUI<br/>unidrive sync | tui"] --> Engine
    GUI["Qt Quick Desktop App<br/>unidrive open"] --> Engine
    Bar["Omarchy Bar Plugin<br/>Quickshell FileView"] -. watches .-> Status

    subgraph Core["Single Binary (~/.local/bin/unidrive)"]
        Engine["SyncRunner<br/>flock + LAN ping + NFSv3 findmnt"] --> Unison["Unison 2.54+<br/>~/.unison/*.prf"]
        Unison --> Parser["Live Stream Parser<br/>[BGN]/[END], %, ETA, errors"]
    end

    Parser -->|atomic QSaveFile| Status["status.json<br/>(live state + recent events)"]
    Parser -->|incremental append| History["history.jsonl<br/>(bounded NDJSON log)"]
    Status -. QFileSystemWatcher .-> GUI
    History -. QFileSystemWatcher .-> GUI
```

> **Note on `inotify` over NFSv3:** Linux `inotify` detects local edits on your workstation, but NFSv3 does not push remote change events from the NAS. UniDrive keeps the periodic `systemd` timer active to catch edits from other devices, with an optional debounced local-folder watcher for faster uploads.

---

## Safety Guarantees

- **Concurrency locking:** Non-blocking `flock` on `${XDG_RUNTIME_DIR:-/tmp}/nas-sync.lock` prevents overlapping timer and manual runs.
- **Silent away-from-LAN behavior:** Verifies NAS reachability (`ping`) and active NFS mount (`findmnt`) before invoking Unison — transitions quietly to `Offline` with exit code `0` when away from home.
- **Synology NFSv3-safe defaults:** Generated and edited profiles preserve `confirmbigdel = true`, `perms = 0`, `dontchmod = true`, `times = true`, `fastcheck = true`, `ignoreinodenumbers = true`, `links = true`, and `backuploc = central`.
- **Atomic writes & safe restores:** Configs, profiles, and `status.json` write atomically via `QSaveFile` (`setDirectWriteFallback(false)`). Restoring a central backup saves a timestamped `.pre-restore.*` copy of any existing file first.
- **Safe plugin execution:** The Omarchy bar plugin sets `textFormat: Text.PlainText` everywhere, sanitizes markup in tooltips, and launches commands via argv arrays with zero shell interpolation.

---

## Installation

### Dependencies (Arch / Omarchy)

```bash
sudo pacman -S --needed base-devel cmake qt6-base qt6-declarative qt6-svg qt6-wayland unison
```

### Build & Install the Desktop App + CLI

```bash
git clone https://github.com/MattyGPT/unidrive.git
cd unidrive
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```

This installs `~/.local/bin/unidrive`, the desktop launcher entry, and the SVG icon so **UniDrive** appears in your application launcher.

### Install the Omarchy Shell Bar Plugin

```bash
mkdir -p ~/.config/omarchy/plugins
cp -r plugin/unidrive ~/.config/omarchy/plugins/unidrive.status
omarchy plugin validate ~/.config/omarchy/plugins/unidrive.status
omarchy bar put unidrive.status --section right
```

### Example `systemd` User Service & Timer

`~/.config/systemd/user/nas-sync.service`:
```ini
[Unit]
Description=2-way Synology NAS sync via UniDrive
After=network-online.target

[Service]
Type=oneshot
ExecStart=%h/.local/bin/unidrive sync all --scheduled
Nice=15
IOSchedulingClass=idle
```

`~/.config/systemd/user/nas-sync.timer`:
```ini
[Unit]
Description=Run UniDrive 2-way NAS sync every 15 minutes on home LAN

[Timer]
OnBootSec=3min
OnUnitActiveSec=15min
Persistent=true
RandomizedDelaySec=30s

[Install]
WantedBy=timers.target
```

Enable it with:
```bash
systemctl --user daemon-reload
systemctl --user enable --now nas-sync.timer
```

---

## CLI & TUI Reference

| Command | Description |
|---------|-------------|
| `unidrive` / `unidrive open` | Launch the native Qt Quick desktop app |
| `unidrive sync [all\|<profile>]` | Run 2-way sync (`--dry-run`, `--scheduled`, `--json`) |
| `unidrive status [--json]` | Show NAS reachability, active progress, and profile status |
| `unidrive history [--json]` | View transfer history (`--limit N`, `--profile P`, `--action A`) |
| `unidrive profiles [--json]` | List configured `~/.unison/*.prf` profiles |
| `unidrive backups [--json]` | List central backups or `--restore <path>` |
| `unidrive pause` / `unidrive resume` | Pause or resume scheduled syncing |
| `unidrive watch` | Watch local profile roots and trigger debounced syncs |
| `unidrive tui` | Launch the interactive terminal dashboard |

---

## Keyboard Shortcuts

| Key | Action |
|-----|--------|
| `1` – `4` | Switch between Activity, Profiles, Backups & Issues, and Settings |
| `S` | Sync all enabled profiles now |
| `D` | Run a dry-run preview (no files modified) |
| `P` | Pause or resume automatic syncing |
| `N` | Create a new sync profile |
| `/` | Focus the transfer history filter |
| `R` | Reload status, history, and backups |
| `?` | Show or hide the shortcuts overlay |
| `Q` | Quit |

---

## Development & Testing

```bash
./bin/build        # Release build into build/
./bin/test -V      # Offscreen Qt Test suite (parser, profiles, backups, live Unison, i18n, QML UI)
```

All 20 test cases run completely offscreen against isolated temporary directories and never touch your real `~/.unison` profiles or NAS mounts.

## License

[MIT](LICENSE) — Copyright (c) 2026 Matt Garland. Starter scaffold files from the Omarchy app templates (MIT, David Heinemeier Hansson).
