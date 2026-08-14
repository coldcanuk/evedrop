# evedrop research synthesis

Date: 2026-08-13
Repo: https://github.com/coldcanuk/evedrop (LICENSE + .gitignore only)
Style: 7etsuo/write-legible-c C11 machine-legibility standard

## Goal

A production C11 Linux app that captures system audio loopback, chunks it
in memory as WAV, and transcribes via BYOK providers, configured from a
native GTK4 / Libadwaita UI.

## Host and libraries

- Target desktop: Pop!_OS / COSMIC (PipeWire + pipewire-pulse).
- PulseAudio `libpulse` + `libpulse-simple` work on PipeWire via
  `pipewire-pulse`. That is the reliable loopback path: record a
  `.monitor` source with `pa_simple_new(..., PA_STREAM_RECORD, name, ...)`.
- Native `libpipewire-0.3` is optional. Configure prefers it when present
  and falls back to Pulse. Device listing uses `pa_context_get_source_info_list`
  so monitors show up even when the capture backend is PipeWire.
- Sample format for Whisper-class models: 16 kHz, mono, PCM16 LE.
- Networking: libcurl mime API (in-memory multipart, no temp files).
- JSON: cJSON (`libcjson`).
- UI: GTK 4 + Libadwaita (`gtk4`, `libadwaita-1`) for COSMIC dark/light sync.

## Provider wire formats (verified 2026-08)

| Provider   | Endpoint                                      | Body                         | Auth                          | Default model            |
|------------|-----------------------------------------------|------------------------------|-------------------------------|--------------------------|
| OpenAI     | `{base}/audio/transcriptions`                 | multipart `file` + `model`   | `Authorization: Bearer`       | `whisper-1`              |
| xAI        | `https://api.x.ai/v1/stt`                     | multipart `file`             | `Authorization: Bearer`       | (server default)         |
| OpenRouter | `https://openrouter.ai/api/v1/audio/transcriptions` | multipart **or** JSON `input_audio` | `Authorization: Bearer` | `openai/whisper-1` |
| Custom     | `{base}/audio/transcriptions`                 | same as OpenAI               | `Authorization: Bearer`       | caller-supplied          |
| Anthropic  | `https://api.anthropic.com/v1/messages`       | JSON messages + audio block  | `x-api-key` + `anthropic-version` | `claude-sonnet-4-5` |

Anthropic still has no dedicated STT route. evedrop sends a Messages
request with a base64 `audio/wav` content block and a "return only the
transcript" instruction. If the chosen model rejects audio, the UI shows
the HTTP error. That is the honest multimodal mapping the spec asked for.

## Audio pipeline

1. Capture thread reads 20 ms frames (320 samples @ 16 kHz).
2. Integer RMS VAD vs a named threshold. Hangover frames absorb gaps.
3. Flush when silence hangover fires **or** `chunk_ms` elapses with speech.
4. `wav_from_pcm16` wraps the PCM in a 44-byte RIFF header in heap memory.
5. Provider worker thread takes the blob; UI never blocks on curl.

## Autotools

`configure.ac` must:

- Detect OS from `/etc/os-release` (`ID`, `ID_LIKE`, `NAME`).
- `PKG_CHECK_MODULES` for pulse, pipewire, libcurl, libcjson, gtk4, libadwaita-1.
- `--enable-pop-os-optimizations` (also auto-on when Pop!_OS is detected):
  `-O3 -march=native`, prefer PipeWire, require Libadwaita.
- Allow `--without-gtk` / `--without-pulse` so `make check` of leaf modules
  works on headless CI.

## write-legible-c constraints that shape the design

- One job per `.c` file, greppable module prefix, 4-space indent, C11.
- Functions: target 15 lines, cap 40, nest depth 2, max 4 parameters.
- Orchestrator / leaf / adapter split. `MODULE_TRY` only on non-acquiring paths.
- No naked literals except 0 and 1. Status enum per module. Asserts on mutators.
- GTK and Pulse callbacks have frozen signatures: deviation comment at site.
- Repo-root `AGENTS.md` under 150 lines (section 17).

## Extra modules (justified)

The spec listed `audio_capture`, `provider_manager`, `ui`, `main`. The
standard forbids mixing jobs, so these extra files exist:

- `wav` — in-memory RIFF encoder
- `ringbuf` — PCM ring for the capture thread
- `base64` — OpenRouter / Anthropic JSON bodies
- `config` — `~/.config/evedrop/config.json` (0600)

## Risks and mitigations

1. **GTK/Pulse not in this sandbox** — unit-test leaf modules; Autotools
   gates UI/audio. CI installs the real deps.
2. **Anthropic audio support varies by model** — surface HTTP errors; do
   not pretend a Whisper clone exists.
3. **Monitor source names differ per card** — enumerate at runtime, prefer
   `.monitor` / `monitor_of_sink`.
4. **API keys on disk** — 0700 config dir, 0600 file, password entries in UI.
5. **UI freeze** — curl only on worker threads; results marshalled with
   `g_idle_add`.

## Updated plan

See PLAN.md. Research gate is closed.
