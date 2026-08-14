# Changelog

## Unreleased

- PipeWire is the primary Linux capture backend; PulseAudio is the fallback.
- WASAPI shared-mode loopback on Windows 11 (MinGW / `_WIN32`).
- `./configure --with-target-os=linux|windows` and `--host=` cross builds.
- Native packaging: Debian `.deb`, Fedora/RHEL `.rpm`, Arch `PKGBUILD`, NSIS.
- Pulse fallback opens the default sink monitor, not the microphone.
- Window height can be resized; provider cards expand and collapse.
- Provider cards use an explicit ▸/▾ toggle; window min-size is set on map.
- Live transcripts append JSONL under `~/.evedrop` / `%USERPROFILE%\.evedrop`.
- Optional live MP3; Queue tab captures playing audio and runs batch jobs.
- Multiple custom providers; **Load models** after a key is set.
- API keys stored in the OS keychain (libsecret / Windows Credential Manager).
- ffmpeg is required at runtime.

## 0.1.0 — 2026-08-13

- Initial public tree: Autotools build, Pulse loopback capture, VAD
  chunking, in-memory WAV, BYOK providers (OpenAI, xAI, OpenRouter,
  Anthropic, custom), GTK4 / Libadwaita UI, headless leaf tests.
