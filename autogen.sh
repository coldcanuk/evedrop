#!/bin/sh
# Bootstrap Autotools. Requires autoconf, automake, and pkg-config's pkg.m4.
set -eu
cd "$(dirname "$0")"
mkdir -p build-aux m4
autoreconf -fi
echo "Now run: ./configure && make"
