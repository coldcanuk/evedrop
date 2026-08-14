# evedrop

A lightweight, multi-provider system audio transcriber for Linux and Windows 11.

evedrop captures what you hear, slices speech into in-memory WAV chunks,
and sends them to the STT provider you already pay for. Keys stay on your
machine.

**Audio backends**

| Platform | Primary | Fallback |
|----------|---------|----------|
| Pop!_OS, Ubuntu, Debian, Fedora, RHEL, Arch | PipeWire (`libpipewire-0.3`) | PulseAudio monitor source |
| Windows 11 | WASAPI loopback (`AUDCLNT_STREAMFLAGS_LOOPBACK`) | — |

No virtual audio cable is required on Windows.

**Bring your own key:** OpenAI, xAI, OpenRouter, a custom OpenAI-compatible
endpoint, or Anthropic (Messages audio block).

## Install from a GitHub Release

Tag a version (`v0.1.0`, `v1.2.3`, …) and the [release workflow](.github/workflows/release.yml)
attaches native packages.

### Debian / Ubuntu / Pop!_OS

```sh
sudo apt install ./evedrop_amd64.deb
```

### Fedora

```sh
sudo dnf install ./evedrop-x86_64.rpm
```

### Red Hat Enterprise Linux

```sh
sudo yum install ./evedrop-x86_64.rpm
# or on newer releases:
sudo dnf install ./evedrop-x86_64.rpm
```

### Arch Linux

From a release asset:

```sh
sudo pacman -U ./evedrop-x86_64.pkg.tar.zst
```

Or build from this tree:

```sh
cd packaging/arch
# place evedrop-<ver>.tar.xz (from `make dist`) next to PKGBUILD
makepkg -si
```

### Windows 11

- **Installer:** run `evedrop-setup.exe` (NSIS). Adds a Start Menu shortcut.
- **Portable:** unzip `evedrop-win64.zip` and run `evedrop.exe`.

Config is stored at `%APPDATA%\evedrop\config.json`.

## Build from source (Linux)

```sh
# Pop!_OS / Ubuntu / Debian
sudo apt install \
    build-essential autoconf automake libtool pkg-config \
    libpulse-dev libpipewire-0.3-dev libcurl4-openssl-dev libcjson-dev \
    libgtk-4-dev libadwaita-1-dev libsecret-1-dev ffmpeg

# Fedora / RHEL
sudo dnf install \
    gcc make autoconf automake libtool pkgconf \
    pipewire-devel pulseaudio-libs-devel libcurl-devel cjson-devel \
    gtk4-devel libadwaita-devel libsecret-devel ffmpeg

# Arch
sudo pacman -S --needed base-devel pipewire libpulse curl cjson gtk4 libadwaita ffmpeg libsecret

git clone https://github.com/coldcanuk/evedrop.git
cd evedrop
./autogen.sh
./configure                 # auto-detects Pop!_OS native flags
make -j"$(nproc)"
sudo make install
evedrop
```

`./configure` reads `/etc/os-release`. On Pop!_OS it turns on
`--enable-pop-os-optimizations` by itself (`-O3 -march=native`, prefer
PipeWire, link Libadwaita for dark/light sync).

### Configure switches

| Flag | Effect |
|------|--------|
| `--without-gtk` | CLI only (`--list-devices`, `--version`) |
| `--without-pipewire` | skip native PipeWire (Pulse only) |
| `--without-pulse` | skip Pulse / pipewire-pulse |
| `--without-adwaita` | GTK4 without Libadwaita |
| `--with-target-os=windows` | force the Windows family (WASAPI); Autoconf form of `--target-os=` |
| `--host=x86_64-w64-mingw32` | MinGW-w64 cross-compile |

Cross-compile for Windows 11 from Linux:

```sh
# Debian/Ubuntu cross toolchain
sudo apt install gcc-mingw-w64-x86-64
./autogen.sh
./configure --host=x86_64-w64-mingw32 --with-target-os=windows --without-gtk
make -j"$(nproc)"
```

Native Windows builds (MSYS2 MINGW64) use the same Autotools path and
link WASAPI (`-lole32 -luuid -lavrt`).

## Using it

1. **ffmpeg is required.** The app will not start without it on PATH.
2. Open **Providers**. Click **▸ / ▾** on a card to expand or collapse
   it. Paste an API key, click **Load models** to pull the provider’s
   current list, pick a model, mark **Active**, **Save keys**.
   Keys go to the OS keychain (Secret Service / Windows Credential
   Manager), not into `config.json`. Use **Add custom provider** for
   extra OpenAI-compatible endpoints (up to 8).
3. On **Live**, pick a `[monitor]` device (what the system is playing).
   Optionally check **Save session MP3**. **Start** transcribes live.
   Lines are appended as JSONL under `~/.evedrop/transcripts/`
   (Windows: `%USERPROFILE%\.evedrop\transcripts\`).
4. On **Queue**, **Capture playing audio** records loopback to an MP3,
   then **Run next** transcribes it in 30 s slices.

```sh
evedrop --list-devices
evedrop --version
```

## Paths

| What | Linux | Windows 11 |
|------|-------|------------|
| Config | `~/.config/evedrop/config.json` | `%APPDATA%\evedrop\config.json` |
| API keys | Secret Service (`libsecret`) | Credential Manager |
| Transcripts (JSONL) | `~/.evedrop/transcripts/` | `%USERPROFILE%\.evedrop\transcripts\` |
| Session MP3s | `~/.evedrop/audio/` | `%USERPROFILE%\.evedrop\audio\` |
| Batch queue | `~/.evedrop/queue.json` | `%USERPROFILE%\.evedrop\queue.json` |

## Defaults

| Provider   | Model                 | Endpoint |
|------------|-----------------------|----------|
| OpenAI     | `whisper-1`           | `https://api.openai.com/v1/audio/transcriptions` |
| xAI        | `grok-stt`            | `https://api.x.ai/v1/stt` |
| OpenRouter | `openai/whisper-1`    | `https://openrouter.ai/api/v1/audio/transcriptions` |
| Anthropic  | `claude-sonnet-4-5`   | `https://api.anthropic.com/v1/messages` |
| Custom     | `whisper-1`           | `{base}/audio/transcriptions` |

Anthropic has no dedicated STT route. evedrop sends a Messages request
with a base64 `audio/wav` block. If the model rejects audio, the HTTP
error is shown in the log.

## Layout

```
src/audio_capture.c      VAD + in-memory WAV queue + backend dispatch
src/audio_pipewire.c     PipeWire loopback (Linux primary)
src/audio_pulse.c        PulseAudio monitor fallback
src/audio_wasapi.c       WASAPI loopback (Windows 11)
src/audio_convert.c      downmix / resample to 16 kHz mono S16
src/provider_manager.c   curl workers + provider dispatch
src/session.c            JSONL transcript writer
src/queue.c              persisted batch job list
src/evedrop_ffmpeg.c     MP3 encode tap + 30 s decode
src/batch.c              queued transcription
src/keychain.c           Secret Service / Credential Manager
src/models.c             GET /models
src/ui.c                 GTK4 / Libadwaita
src/config.c             user config.json (no secrets)
src/wav.c                PCM16 RIFF encoder
src/ringbuf.c            capture ring
src/base64.c             JSON bodies
packaging/debian/        .deb recipe (Ubuntu / Debian / Pop!_OS)
packaging/rpm/           .rpm spec (Fedora / RHEL)
packaging/arch/          PKGBUILD
packaging/win32/         NSIS installer
```

C is C11 and follows the write-legible-c standard (see `AGENTS.md`).

## Tests

```sh
sh tests/run-local.sh          # no Autotools, GTK, or audio server required
make check                     # after ./configure && make
```

## License

GPL-3.0-or-later. Vendored cJSON is MIT (see `third_party/cJSON/`).
