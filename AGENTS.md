# AGENTS.md

evedrop is a C11 loopback transcriber for Linux and Windows 11. GPL-3.0.

## Build / test / lint

```sh
./autogen.sh
./configure --enable-pop-os-optimizations   # or bare ./configure
make -j"$(nproc)"
make check
make CFLAGS='-std=c11 -Wall -Wextra -Werror -Wconversion -Wshadow'
```

Headless leaf tests (no Autotools, no GTK):

```sh
sh tests/run-local.sh
```

Windows (MSYS2) or MinGW cross:

```sh
./configure --host=x86_64-w64-mingw32 --with-target-os=windows
```

## Do not

- Switch the build to CMake or Meson.
- Write API keys into the tree, tests, or logs.
- Capture to disk; WAV stays in memory.
- Mix jobs inside one `.c` file or exceed write-legible-c budgets
  (15-line target, 40-line cap, nest depth 2, 4 parameters).

## Intentional decisions

| Looks wrong                         | Why it is this way                                      |
|-------------------------------------|---------------------------------------------------------|
| PipeWire first, Pulse fallback      | Native PW on modern desktops; pipewire-pulse still works |
| WASAPI only on Windows              | Loopback without a virtual cable                        |
| Anthropic uses `/v1/messages`       | No dedicated STT route; multimodal audio block          |
| Extra modules beyond the spec list  | write-legible-c: one job per file                       |
| GTK callbacks return void           | Frozen GObject signatures; deviation comment at site    |

## Pattern (copy this shape)

```c
mod_status_t mod_public(mod_t *ctx, out_t *out, in_t in)
{
    MOD_TRY(mod_validate_args(ctx, out));
    MOD_TRY(mod_leaf(ctx, out, in));
    return MOD_OK;
}
```

`MOD_TRY` only in functions that acquire nothing. Parameter order:
context, outputs, inputs. Prefix every symbol `audio_`, `audio_pw_`,
`audio_pa_`, `audio_wasapi_`, `prov_`, `cfg_`, `wav_`, `rb_`, `b64_`,
`ui_`.
