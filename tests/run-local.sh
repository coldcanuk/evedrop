#!/bin/sh
# Headless leaf tests. No Autotools, GTK, Pulse, PipeWire, or curl required.
set -eu
cd "$(dirname "$0")/.."
CFLAGS="-std=c11 -Wall -Wextra -Werror -Wconversion -Wshadow -I src -I third_party/cJSON"
mkdir -p tests/bin

gcc $CFLAGS -o tests/bin/test_wav tests/test_wav.c src/wav.c
gcc $CFLAGS -o tests/bin/test_ringbuf tests/test_ringbuf.c src/ringbuf.c
gcc $CFLAGS -o tests/bin/test_base64 tests/test_base64.c src/base64.c
gcc $CFLAGS -o tests/bin/test_convert tests/test_convert.c src/audio_convert.c
gcc $CFLAGS -o tests/bin/test_config \
    tests/test_config.c src/config.c src/keychain.c third_party/cJSON/cJSON.c -lm
gcc $CFLAGS -o tests/bin/test_session \
    tests/test_session.c src/session.c src/config.c src/keychain.c \
    third_party/cJSON/cJSON.c -lm
gcc $CFLAGS -o tests/bin/test_queue \
    tests/test_queue.c src/queue.c src/session.c src/config.c src/keychain.c \
    third_party/cJSON/cJSON.c -lm
gcc $CFLAGS -o tests/bin/test_models \
    tests/test_models.c src/models.c third_party/cJSON/cJSON.c -lm

tests/bin/test_wav
tests/bin/test_ringbuf
tests/bin/test_base64
tests/bin/test_convert
tests/bin/test_config
tests/bin/test_session
tests/bin/test_queue
tests/bin/test_models

echo "all local leaf tests passed"
