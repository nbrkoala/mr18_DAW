# MR18 DAW

An all-in-one live stage, rehearsal, and recording control center for **macOS** — built for **Midas MR18**, **Behringer XR18**, and **X18** users.

---

## Why This Project Exists

Before **MR18 DAW**, playing live with a Mac and a Midas M-Air meant juggling multiple apps at the same time:
- One app just to control the mixer;
- A DAW to run the **click track**, play **backing tracks (VS)**, and record rehearsals or live shows;
- Another tool to host **live plugins**;
- And having to stay glued to the laptop between songs.

**MR18 DAW** was created to bring all of that into a single app focused on simplicity, stability, and remote control right from your phone.

---

## Key Features

- **All-in-one control for MR18 / XR18 / X18**
  - Essential mixer control over the network (**OSC `/xremote`, port `10024`**).
  - Multitrack recording and playback over **18×18 USB** audio.
- **Click, Backing Tracks (VS), and Multitrack Recording**
  - Built-in **click** generation, **VS** and cue playback, and simultaneous live recording.
  - **REAPER** project import (`.RPP`).
- **Timed MIDI Automation**
  - Send **MIDI** commands synced to each song to automatically switch presets on multi-effects units/pedalboards and control external gear.
- **Live Plugins**
  - **4 plugin slots** per channel (VST / VST3 / AU) built directly into the **Mixer** tab for real-time processing.
- **Live Latency / IEM mode**
  - Latency chip per path (green ≤ 5 ms, amber 5–10 ms, red > 10 ms — in-ear reference), xrun counter since last play, quick buffer selector (32/64/96/128/256/512), per-plugin latency badges, and real round-trip measurement via loopback (calibration saved per device).
  - See **[docs/latencia-ao-vivo.md](docs/latencia-ao-vivo.md)** (in Portuguese) for the full guide, tolerance tables, and pre-show checklist.
- **Show Mode + Remote Control (`/show`)**
  - Control the show directly from a phone or tablet browser (no extra app needed).
  - Pick songs, hit **play/stop**, keep an eye on the **next song**, show timer, and adjust **Click, Cue, and VS** without staying next to the Mac.
  - Responsive interface tailored for desktop, tablet, and mobile screens.

---

## Screenshots

### Recording Tab
![Recording Tab](docs/screenshots/gravacao.png)

### Mixer Tab
![Mixer Tab](docs/screenshots/mixer.png)

### Remote Control (`/show`) — Desktop & Mobile
| Desktop (`/show` with setlist) | Mobile (`/show` responsive view) |
| :---: | :---: |
| ![Remote control on desktop](docs/screenshots/show-desktop.png) | ![Remote control on mobile](docs/screenshots/show-mobile.png) |

---

## Installation & First Launch (macOS)

1. Download the latest release from the **[Releases](../../releases)** tab.
2. Move **`MR18 DAW.app`** into your **Applications** folder (`/Applications`).
3. **First launch (not yet notarized by Apple):**
   - If macOS shows an *"unidentified developer"* warning, go to **System Settings → Privacy & Security → Security** and click **Open Anyway**.
   - Alternatively, remove the quarantine attribute via **Terminal**:
     ```bash
     xattr -cr "/Applications/MR18 DAW.app"
     ```

---

## Requirements

- **OS:** macOS (universal build `arm64` / `x86_64`)
- **Compatible hardware:** Midas MR18, Behringer XR18, or Behringer X18
- **Network:** Mac, mixer, and phone/tablet (for `/show` remote control) on the same local network

---

## Project Status

Actively developed and used in real rehearsals and live shows.  
Suggestions, bug reports, and contributions are welcome via **[Issues](../../issues)**.
