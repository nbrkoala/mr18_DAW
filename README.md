# MR18 DAW

A native macOS DAW for recording, editing and mixing with the **Midas MR18** (Behringer X Air) digital mixer over OSC.

The UI is available in **Brazilian Portuguese and English** (Settings → Geral → Idioma).

## Highlights

**Mixer integration (MR18 / X Air)**
- OSC control of the mixer over the network, with automatic discovery and optional auto-connect
- 18 channel strips: gain, +48 V phantom, phase invert, low cut, gate, compressor and 4-band EQ
- Built-in visual mixer ("M AIR Edit" HTML panel), mute groups 1–4 and a USB-loss failsafe (falls back to the physical input)

**Recording and arrangement**
- Multitrack recording per channel, dry recording, MIDI alongside audio in the same pass
- Timeline with clips, fades, regions, markers, tempo map, drag & drop import and non-destructive clip gain/normalization
- Show regions with end actions (stop, loop, next, play-and-stop), pause-after and setlist ordering
- Metronome with custom WAV sound, volume and USB output channel

**MIDI**
- External MIDI routing, MIDI recording, MIDI clock, piano roll, event editor and CC curve editor
- Per-track MIDI send messages with channel masks (`1,3,5` or `1-4`), MIDI Learn, persistence in the project and import/export as `.mr18midi`
- Offline rendering of MIDI instruments (VSTi) to audio

**Plug-ins**
- VST3 and Audio Unit chains, up to 5 plug-ins per channel, with their native editors
- Manual plug-in scan, favourites, chain copy/paste between channels and built-in presets

**Export**
- Mix/master WAV, with or without click; interval, per-region and per-track mixes
- Aligned stem export (whole project or per region), optionally through the track's plug-in chain
- Reaper (`.rpp`) export and Reaper-to-MR18 conversion, Cakewalk export
- TPDF dither on 16-bit renders only

**Analysis and generation**
- Offline stem separation (HT-Demucs 6s, ONNX, local CPU inference)
- Local tempo/beat detection (Beat This! and an envelope + autocorrelation detector)
- Metronome-track generation and rhythm picker

**Project and show**
- `.mr18` project format with metadata, autosave (30 s) plus crash recovery, 20-step undo/redo, recent projects and project backup
- Remote Show mode: control the show from a phone browser (`http://<ip>/show`, QR code included)
- In-app updates from GitHub Releases (Settings → Atualizações)

## Requirements

- macOS 11 or newer (universal: Apple Silicon and Intel)
- The MR18 mixer is optional for editing; a network connection to it is needed for mixer control and USB recording
- Building from source: CMake 3.22+, Xcode command line tools and internet access on the first configure (JUCE 7.0.12 and ONNX Runtime are fetched automatically)

## Build from source

```bash
cmake -S . -B build-universal -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
      -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
      -DMR18_BUILD_TESTS=ON
cmake --build build-universal --config Release
```

Run the tests:

```bash
ctest --test-dir build-universal -C Release
```

Notes:

- The HT-Demucs ONNX model (~136 MB) is downloaded once by CMake on the first configure into `Source/Models/`.
- `Source/Models/beat_this.onnx` (~83 MB) is **not** committed to this repository; copy it into `Source/Models/` before building if you want tempo detection.
- The app is ad-hoc signed (stable designated requirement by bundle ID) so macOS grants microphone access across rebuilds.

## Downloads

Pre-built DMG and ZIP packages are published under [Releases](https://github.com/nbrkoala/mr18_DAW/releases).

Updates are checked from GitHub Releases: `https://github.com/nbrkoala/mr18_DAW/releases/latest/download/update.json`.

### First launch (macOS Gatekeeper)

The app is ad-hoc signed but **not notarized by Apple yet**, so the first launch may show
"MR18 DAW can't be opened because Apple cannot check it for malicious software" (unidentified developer).
This is expected; two ways to allow it:

**Finder:** right-click the app → **Open** → **Open** again (or System Settings → Privacy & Security → **Open Anyway**).

**Terminal** (after copying the app to Applications):

```bash
xattr -cr "/Applications/MR18 DAW.app"
open "/Applications/MR18 DAW.app"
```

The browser marks the downloaded file with a quarantine attribute; removing it is a one-time fix per copy.
Updates installed by the app itself are not affected (the updater clears the attribute).

## Repository layout

| Path | Contents |
|---|---|
| `Source/` | Application code (JUCE, C++17) |
| `tests/` | Unit and regression tests |
| `scripts/` | Packaging, notarization and release scripts |
| `third_party/` | Bundled third-party sources (Beat This!, pocketfft) |

## Issues

Bug reports and feature requests are welcome in the issue tracker. Please include the macOS version, the MR18 DAW version (Settings → Atualizações) and steps to reproduce.

## Third-party

JUCE, ONNX Runtime, HT-Demucs model, Beat This!, pocketfft, QR Code generator. See `Source/THIRD-PARTY-NOTICES.txt` and `SBOM.md` for details and licenses.
