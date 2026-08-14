# Changelog

## Unreleased

- PipeWire is the primary Linux capture backend; PulseAudio is the fallback.
- WASAPI shared-mode loopback on Windows 11 (MinGW / `_WIN32`).
- `./configure --with-target-os=linux|windows` and `--host=` cross builds.
- Native packaging: Debian `.deb`, Fedora/RHEL `.rpm`, Arch `PKGBUILD`, NSIS.
- Pulse fallback opens the default sink monitor, not the microphone.
- Window height can be resized; provider cards expand and collapse.
- Fix Y-axis resize: drop AdwApplicationWindow size hints; use GtkExpander cards.

## 0.1.0 — 2026-08-13

- Initial public tree: Autotools build, Pulse loopback capture, VAD
  chunking, in-memory WAV, BYOK providers (OpenAI, xAI, OpenRouter,
  Anthropic, custom), GTK4 / Libadwaita UI, headless leaf tests.
