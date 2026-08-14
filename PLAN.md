# PLAN — session store, MP3 extract, queue, obvious UI

Methodology: RDAP. Branch: `gb/session-queue-ui`.
Worktree: `/tmp/evedrop-session`. Never commit to `main`.

## Scope

**Goal.** Live JSONL under `~/.evedrop` (Windows `%USERPROFILE%\.evedrop`),
optional live MP3, extract playing audio via ffmpeg, in-app transcribe
queue, provider cards that clearly expand, window that resizes on X and Y.

**Non-goals.** Cron / Task Scheduler, file-picker import of arbitrary
video, demuxing a player’s source file, cloud sync.

**Done when.**

- Config stays in `~/.config/evedrop` / `%APPDATA%\evedrop`.
- Live lines append JSONL under the data dir.
- Checkbox “Save MP3” (off by default) writes `audio/*.mp3`.
- Queue tab can capture playing audio to MP3 and Run next / Retry.
- Providers: `▸` / `▾` toggle; only active card starts open.
- Window: maximize, minimize, drag width **and** height.
- `make check` and `make distcheck`-relevant tests pass; PR merged.

**Constraints.** C11, write-legible-c (≤40 lines, ≤4 params), Autotools,
no commit on `main`.

## Phase 0 — Isolation

Milestone 0.1 worktree `gb/session-queue-ui` from `origin/main`.

## Phase 1 — Research

Milestone 1.1: COSMIC HFW, ffmpeg argv, path split. This file.
Milestone 1.2: freeze this plan (this commit).

## Phase 2 — Architecture

- `config`: `save_mp3`, `cfg_data_dir`, `cfg_data_subpath`.
- `session`: JSONL append.
- `evedrop_ffmpeg`: encode tap + 30 s decode.
- `queue`: persist jobs.
- `audio_set_tap`.
- UI: Live / Queue / Providers; toggle cards; GdkToplevel min size.

## Phase 3 — Implementation

- M3.1 paths + `save_mp3` + `test_config`
- M3.2 `session` + `test_session`
- M3.3 `queue` + `test_queue`
- M3.4 `evedrop_ffmpeg` + `test_ffmpeg` (skip if no binary)
- M3.5 audio tap
- M3.6 UI + docs + packaging Recommends: ffmpeg

## Phase 4 — Verify

`make check`, README/CHANGELOG, PR, merge, remove worktree.
