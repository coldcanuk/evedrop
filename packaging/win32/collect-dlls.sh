#!/bin/sh
# Copy MinGW runtime DLLs and GTK4 data next to evedrop.exe.
set -eu
exe=${1:?usage: collect-dlls.sh path/to/evedrop.exe [dest-dir]}
dest=${2:-$(dirname "$exe")}
mkdir -p "$dest"

copy_lib() {
  lib=$1
  [ -n "$lib" ] || return 0
  [ -f "$lib" ] || return 0
  case $lib in
    /c/Windows/*|/c/windows/*|*/system32/*|*/SysWOW64/*) return 0 ;;
  esac
  cp -n "$lib" "$dest/" 2>/dev/null || cp "$lib" "$dest/"
}

if command -v ldd >/dev/null 2>&1; then
  ldd "$exe" | awk '/=>/ { print $3 }' | while read -r lib; do
    copy_lib "$lib"
  done
fi

# GTK4 / GLib need loaders and compiled schemas beside the exe.
prefix=${MINGW_PREFIX:-/mingw64}
if [ -d "$prefix/lib/gdk-pixbuf-2.0" ]; then
  mkdir -p "$dest/lib"
  cp -a "$prefix/lib/gdk-pixbuf-2.0" "$dest/lib/"
fi
if [ -d "$prefix/lib/gio/modules" ]; then
  mkdir -p "$dest/lib/gio"
  cp -a "$prefix/lib/gio/modules" "$dest/lib/gio/"
fi
if [ -d "$prefix/share/glib-2.0/schemas" ]; then
  mkdir -p "$dest/share/glib-2.0"
  cp -a "$prefix/share/glib-2.0/schemas" "$dest/share/glib-2.0/"
fi
if [ -d "$prefix/share/icons/hicolor" ]; then
  mkdir -p "$dest/share/icons"
  cp -a "$prefix/share/icons/hicolor" "$dest/share/icons/"
fi

ls -la "$dest"
