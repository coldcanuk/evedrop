# evedrop execution plan (post-research)

Frozen after RESEARCH.md. Follow-up: multi-distro + Windows 11.

## Scope

- Primary goal: production C11 Autotools app `evedrop` on
  https://github.com/coldcanuk/evedrop
- Platforms: Pop!_OS, Ubuntu, Debian, Fedora, RHEL, Arch, Windows 11
- Non-goals: macOS, local Whisper, cloud-side key storage, multiuser
- Success: `./autogen.sh && ./configure && make && make check`;
  GTK UI lists monitors, captures loopback, transcribes via BYOK;
  tag `v*.*.*` publishes `.deb` / `.rpm` / Arch / NSIS assets
- Constraints: C11, Autotools, GPL-3.0, write-legible-c, PipeWire +
  Pulse (Linux), WASAPI (Windows), libcurl, cJSON, GTK4/Libadwaita

## Phases

| Phase | Name                         | Status   |
|-------|------------------------------|----------|
| 0     | Environment & worktree       | done     |
| 1     | Research & discovery         | done     |
| 2     | Architecture                 | done     |
| 3     | Leaf modules + tests         | done     |
| 4     | Audio + providers            | done     |
| 5     | GTK UI + main + Autotools    | done     |
| 6     | Verify, push, PR, preview    | done     |
| 7     | Multi-distro + Windows + CI  | next     |
