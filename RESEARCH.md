# evedrop research synthesis

Date: 2026-08-14
Repo: https://github.com/coldcanuk/evedrop
Style: write-legible-c C11

## Locked product decisions (2026-08-13 / 2026-08-14)

| # | Decision |
|---|----------|
| 1B | Linux config `~/.config/evedrop/`; Linux data `~/.evedrop/`. Windows config `%APPDATA%\evedrop\`; Windows data `%USERPROFILE%\.evedrop\`. |
| 2 | “Extract audio” = capture **whatever is playing** (loopback), encode **MP3 with ffmpeg**. ffmpeg is **required to run**. |
| 3A | In-app **queue**: add / run now / run next / retry. No cron. |
| 4B | Live and batch transcripts are **JSONL**. |
| 5B | Live MP3 is an **optional checkbox, default off**. |
| 6 | User rebuilt `main`; expand/resize still required (▸/▾ + GdkToplevel). |
| New | Multiple custom providers (up to 8). |
| New | **Load models** via `GET {base}/models` after a key is set. |
| New | Keys in OS keychain (libsecret / Windows Credential Manager); never in `config.json`. |

| # | Decision |
|---|----------|
| 1B | Linux config `~/.config/evedrop/`; Linux data `~/.evedrop/`. Windows config `%APPDATA%\evedrop\`; Windows data `%USERPROFILE%\.evedrop\`. |
| 2 | “Extract audio” = capture **whatever is playing** (loopback), encode **MP3 with ffmpeg**. Not demuxing a local video file. |
| 3A | In-app **queue**: add / run now / run next / retry. No cron, no Task Scheduler. |
| 4B | Live (and batch) transcripts are **JSONL** (ts, provider, kind, text). |
| 5B | Live MP3 is an **optional checkbox, default off**. |
| 6 | User rebuilt `main` (`4f05640`) and installed. Expand/resize still required to be obvious and Y-axis must drag. |

## Why height-only-X and “no expanders”

Verified on Pop!_OS / COSMIC + GTK4 / Libadwaita:

1. `AdwApplicationWindow` wraps `AdwBreakpointBin`. That widget publishes a
   **height-for-width** min hint equal to the content’s natural height. The
   compositor then offers only an X-axis grip. Maximize still works because
   it bypasses GTK hints.
2. `gtk_widget_set_size_request` on the **window** writes the same hint.
3. `AdwViewStack` defaults to `vhomogeneous=TRUE`, so the tallest page
   (preferences + five cards) becomes the window minimum.
4. `AdwExpanderRow` in a preferences list looks like a static row on
   COSMIC — no readable disclosure triangle.

Mitigations that survive COSMIC:

- `GtkApplicationWindow` + header as titlebar (no breakpoint bin).
- `gdk_toplevel_set_min_size(toplevel, 480, 240)` on map.
- Never `size_request` the window.
- `adw_view_stack_set_vhomogeneous(FALSE)`.
- Scrolled pages with `propagate-natural-height=FALSE`.
- Provider cards: **explicit `▸` / `▾` toggle button**, not GtkExpander /
  AdwExpanderRow.

## ffmpeg (runtime, not a link library)

Encode tap (PCM16 LE, 16 kHz, mono) from the capture thread:

```
ffmpeg -hide_banner -nostdin -loglevel error \
  -f s16le -ar 16000 -ac 1 -i pipe:0 \
  -codec:a libmp3lame -qscale:a 4 -y OUT.mp3
```

Decode one 30 s slice for Whisper-class 25 MB / 30 s limits
(`WAV_MAX_SAMPLES` is already 30 s at 16 kHz):

```
ffmpeg -hide_banner -loglevel error -ss START -t 30 -i IN.mp3 \
  -f s16le -acodec pcm_s16le -ac 1 -ar 16000 pipe:1
```

`libmp3lame` is in distro ffmpeg builds (Pop!_OS, Ubuntu, Fedora, Arch).
If `ffmpeg` is missing, MP3 / queue decode disable with a status line.
Configure probes `AC_PATH_PROG([FFMPEG],[ffmpeg])` but does not hard-fail.

Windows: same argv, `CreateProcess` + anonymous pipes. ffmpeg.exe on PATH.

## Data layout

```
Linux                          Windows
~/.config/evedrop/config.json  %APPDATA%\evedrop\config.json
~/.evedrop/transcripts/*.jsonl %USERPROFILE%\.evedrop\transcripts\*.jsonl
~/.evedrop/audio/*.mp3         %USERPROFILE%\.evedrop\audio\*.mp3
~/.evedrop/queue.json          %USERPROFILE%\.evedrop\queue.json
```

JSONL line:

```json
{"ts":"2026-08-14T01:22:03Z","provider":"openai","kind":"live","text":"…"}
```

`kind` is `live` or `batch`. One file per session:
`transcripts/YYYYMMDD-HHMMSS.jsonl`.

## Queue

In-process list, persisted as `queue.json`. States: `pending`, `running`,
`done`, `failed`. Worker thread decodes 30 s slices, calls
`prov_transcribe`, appends JSONL. UI: Run next / Retry. No wall clock.

## Capture tap

`audio_set_tap` copies each 20 ms frame to a callback (ffmpeg stdin).
VAD / WAV chunking unchanged. Record-only (Queue “Capture playing audio”)
starts capture but the UI does not submit chunks.

## Risks

| Risk | Mitigation |
|------|------------|
| COSMIC still ignores GTK min-size | GdkToplevel min 240 + no HFW window |
| ffmpeg without lame | surface the stderr; disable encode |
| Long talks blow Whisper limits | 30 s slices |
| Capture thread blocks on a full pipe | 320 B/20 ms; ffmpeg reads faster than realtime |
