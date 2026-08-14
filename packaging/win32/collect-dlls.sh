#!/bin/sh
# Copy MinGW runtime DLLs next to evedrop.exe for a portable zip.
set -eu
exe=${1:?usage: collect-dlls.sh path/to/evedrop.exe [dest-dir]}
dest=${2:-$(dirname "$exe")}
mkdir -p "$dest"

if command -v ldd >/dev/null 2>&1; then
  ldd "$exe" | awk '/=>/ { print $3 }' | while read -r lib; do
    [ -n "$lib" ] || continue
    [ -f "$lib" ] || continue
    case $lib in
      /c/Windows/*|/c/windows/*|*/system32/*|*/SysWOW64/*) continue ;;
    esac
    cp -n "$lib" "$dest/" 2>/dev/null || cp "$lib" "$dest/"
  done
fi
ls -la "$dest"
