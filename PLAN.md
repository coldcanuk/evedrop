# evedrop execution plan (post-research)

Frozen after RESEARCH.md. Worktree: `/tmp/gb-native-c-transcriber-wt`
Branch: `gb/native-c-transcriber`

## Scope

- Primary goal: production C11 Autotools app `evedrop` on
  https://github.com/coldcanuk/evedrop
- Non-goals: Windows/macOS, local Whisper, cloud-side key storage, multiuser
- Success: `./autogen.sh && ./configure && make && make check` on Pop!_OS;
  GTK UI lists monitors, captures loopback, transcribes via BYOK; keys in
  `~/.config/evedrop/config.json` mode 0600; C follows write-legible-c
- Constraints: C11, Autotools, GPL-3.0, write-legible-c, Pulse/PipeWire,
  libcurl, cJSON, GTK4/Libadwaita
- Assumption: pipewire-pulse is present on the target desktop
- Environment: this sandbox has gcc/make/git/gh, not GTK/Pulse/autoconf

## Phases

| Phase | Name                         | Status   |
|-------|------------------------------|----------|
| 0     | Environment & worktree       | done     |
| 1     | Research & discovery         | done     |
| 2     | Architecture                 | next     |
| 3     | Leaf modules + tests         | pending  |
| 4     | Audio + providers            | pending  |
| 5     | GTK UI + main + Autotools    | pending  |
| 6     | Verify, push, PR, preview    | pending  |

## Milestone commits

- M2.1 Architecture headers + AGENTS.md
- M3.1 wav / ringbuf / base64 + tests
- M3.2 config + cJSON
- M4.1 audio_capture
- M4.2 provider_manager
- M5.1 ui + main
- M5.2 Autotools + README + CI
- M6.1 Audit, PR, merge
