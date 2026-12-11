# SBOM — MR18 DAW 0.8.0 (source inventory)

This is a **source-level SBOM seed**, not a generated SPDX/CycloneDX artifact. Regenerate with `syft`, `osxcollector`, CycloneDX, or CI after a pinned build. Verify versions/hashes against `CMakeLists.txt`, `Source/THIRD-PARTY-NOTICES.txt`, lock files, `FetchContent`, generated app `Contents`, and package `SHA256SUMS`.

## Application

- Product: `MR18 DAW`
- Version: `0.8.0`
- Language: C++17 + Objective-C++ on macOS
- Build: CMake + JUCE

## Bundled / linked components

- **JUCE 7.0.12** — check JUCE licensing for distribution.
- **QR Code generator / `qrcodegen` v1.8.0** — check upstream license; repo notices seed exists.
- **PocketFFT** (`third_party/pocketfft`) — BSD-3-Clause; notice in `Source/THIRD-PARTY-NOTICES.txt`.
- **ONNX Runtime 1.19.2** — MIT; macOS universal2 in current build; Windows/future builds need separate runtime.
- **HT-Demucs 6s ONNX** `htdemucs_6s_fp16weights.onnx` — MIT + original Demucs/Meta + StemSplit; `SHA256=7ce55792e2231c93fbf92de95f5fd5b3a5e6c89f7db690dfd693e8f1dce56869`.
- **Beat This! `beat_this.onnx`** + Beat This C++ — MIT; upstream `final0`; version/hash verify.
- **Beat This! / Beat This C++** — `third_party/beat_this`.
- **CoreMIDI**, CoreAudio, Accelerate, Cocoa, WebKit/WebBrowser, Foundation, objc runtime — macOS system; not bundled.
- **VST3** — plugin hosting; plugins are **not** bundled by app; verify per plugin licenses when distributing.
- **AudioUnit** — macOS; plugins are **not** bundled.
- **WebView2** — Windows future, not bundled in current macOS release.
- **ASIO SDK** — Windows future, not bundled; requires licensing.

## Package outputs

- `SHA256SUMS.txt` / `SHA256SUMS-WINDOWS` checksums for release artifacts.
- DMG + ZIP + checksums current test package.
- Source packages `MR18-DAW-0.8.0-source.zip`, `MR18-DAW-Windows-TestKit.zip`.
- Signed release `scripts/release-macos-notarize.sh`, output checksums.
- Notarization, Developer ID, reputation, plugin scan, etc. are release-environment requirements, not source components.

## Notes

- Keep secrets, certificates, `.pfx`, API keys, tokens, model caches, user projects, audio, build artifacts, `.app`, `.dmg`, `.zip`, `.tmp`, `.autosave`, `.bak*` out of source SBOM submissions.
- User-supplied plugins, external drivers, external instruments, hardware firmware, OS libraries, and content are outside this app SBOM.
