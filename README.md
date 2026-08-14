# evedrop

A lightweight, multi-provider system audio transcriber for Linux.

evedrop captures what you hear (PipeWire / PulseAudio loopback), slices
speech into in-memory WAV chunks, and sends them to the STT provider you
already pay for. Keys stay on your machine.

**Bring your own key:** OpenAI, xAI, OpenRouter, a custom OpenAI-compatible
endpoint, or Anthropic (Messages audio block).

## Quick start (Pop!_OS / COSMIC)

```sh
sudo apt install \
    build-essential autoconf automake libtool pkg-config \
    libpulse-dev libpipewire-0.3-dev libcurl4-openssl-dev libcjson-dev \
    libgtk-4-dev libadwaita-1-dev

git clone https://github.com/coldcanuk/evedrop.git
cd evedrop
./autogen.sh
./configure --enable-pop-os-optimizations
make -j"$(nproc)"
sudo make install
evedrop
```

`./configure` detects Pop!_OS from `/etc/os-release` and turns the same
native flags on automatically. `--enable-pop-os-optimizations` forces
them on any distro (`-O3 -march=native`, prefer PipeWire, link Libadwaita
for dark/light sync).

### Other configure switches

| Flag | Effect |
|------|--------|
| `--without-gtk` | CLI only (`--list-devices`, `--version`) |
| `--without-pulse` | skip Pulse / pipewire-pulse |
| `--without-adwaita` | GTK4 without Libadwaita |

## Using it

1. Open the **Providers** tab. Paste an API key, confirm the model and
   base URL, mark that provider **Active**, click **Save keys**.
2. Keys are written to `~/.config/evedrop/config.json` (directory `0700`,
   file `0600`).
3. On **Live**, pick a `[monitor]` device — that is the loopback of what
   the system is playing.
4. **Start**. Speech is chunked (default 3 s, or sooner after silence)
   and the transcript scrolls in.

```sh
evedrop --list-devices
evedrop --version
```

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
src/audio_capture.c      loopback + VAD + in-memory WAV queue
src/provider_manager.c   curl workers + provider dispatch
src/ui.c                 GTK4 / Libadwaita
src/config.c             ~/.config/evedrop/config.json
src/wav.c                PCM16 RIFF encoder
src/ringbuf.c            capture ring
src/base64.c             JSON bodies
```

C is C11 and follows the write-legible-c standard (see `AGENTS.md`).

## Tests

```sh
sh tests/run-local.sh          # no Autotools, GTK, or Pulse required
make check                     # after ./configure && make
```

## License

GPL-3.0-or-later. Vendored cJSON is MIT (see `third_party/cJSON/`).
