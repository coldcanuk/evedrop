#                                               -*- Autoconf -*-
# evedrop — system audio transcriber
AC_PREREQ([2.69])
AC_INIT([evedrop], [0.1.0],
        [https://github.com/coldcanuk/evedrop/issues],
        [evedrop],
        [https://github.com/coldcanuk/evedrop])
AC_CONFIG_SRCDIR([src/main.c])
AC_CONFIG_HEADERS([evedrop-autoconf.h])
AC_CONFIG_AUX_DIR([build-aux])
AC_CONFIG_MACRO_DIR([m4])
AM_INIT_AUTOMAKE([foreign subdir-objects dist-xz no-dist-gzip -Wall])

AC_PROG_CC
AC_PROG_INSTALL
AC_PROG_MKDIR_P
AC_CANONICAL_HOST
AC_C_BIGENDIAN

# C11 is mandatory.
AC_MSG_CHECKING([whether the compiler accepts -std=c11])
saved_cflags=$CFLAGS
CFLAGS="$CFLAGS -std=c11"
AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[]], [[]])],
                  [AC_MSG_RESULT([yes])],
                  [AC_MSG_ERROR([a C11 compiler is required])])
CFLAGS=$saved_cflags
EVEDROP_C11_CFLAGS="-std=c11 -Wall -Wextra -Werror -Wconversion -Wshadow"
AC_SUBST([EVEDROP_C11_CFLAGS])

AC_CHECK_HEADERS([pthread.h unistd.h fcntl.h])
AC_SEARCH_LIBS([pthread_create], [pthread])

# pkg-config is optional at configure time; missing macros degrade to "no".
m4_ifdef([PKG_PROG_PKG_CONFIG], [PKG_PROG_PKG_CONFIG], [
  AC_MSG_WARN([pkg.m4 not found; library probes will be skipped])
])

# ---------------------------------------------------------------------------
# Host OS family. Autoconf reserves --target, so the flag is --with-target-os=
# (the documented spelling of --target-os=). Pair with --host= for MinGW.
# ---------------------------------------------------------------------------
AC_ARG_WITH([target-os],
    [AS_HELP_STRING([--with-target-os=linux|windows],
        [force OS family when cross-compiling (MinGW: --host=x86_64-w64-mingw32)])],
    [evedrop_target_os=$withval],
    [evedrop_target_os=auto])

evedrop_os_family=linux
AS_CASE([$host_os],
        [*mingw*|*cygwin*|*msys*|*windows*|*msvc*],
        [evedrop_os_family=windows])
AS_IF([test "x$evedrop_target_os" = xwindows], [evedrop_os_family=windows])
AS_IF([test "x$evedrop_target_os" = xlinux], [evedrop_os_family=linux])
AC_MSG_NOTICE([OS family: $evedrop_os_family (host_os=$host_os)])

# ---------------------------------------------------------------------------
# Linux distribution detection (Pop!_OS / Ubuntu / Debian / Fedora / RHEL / Arch)
# ---------------------------------------------------------------------------
EVEDROP_OS_ID=unknown
EVEDROP_OS_LIKE=
EVEDROP_OS_NAME=
AS_IF([test "x$evedrop_os_family" = xlinux && test -r /etc/os-release],
      [AS_IF([. /etc/os-release],
             [EVEDROP_OS_ID=${ID:-unknown}
              EVEDROP_OS_LIKE=${ID_LIKE:-}
              EVEDROP_OS_NAME=${NAME:-}])])
AC_MSG_NOTICE([detected distribution: $EVEDROP_OS_ID ($EVEDROP_OS_NAME)])

evedrop_is_pop=no
AS_CASE(["$EVEDROP_OS_ID $EVEDROP_OS_LIKE $EVEDROP_OS_NAME"],
        [*pop*|*Pop*], [evedrop_is_pop=yes])

AC_ARG_ENABLE([pop-os-optimizations],
    [AS_HELP_STRING([--enable-pop-os-optimizations],
        [enable -O3 -march=native, prefer PipeWire, link Libadwaita])],
    [enable_pop_os=$enableval],
    [AS_IF([test "x$evedrop_is_pop" = xyes],
           [enable_pop_os=yes],
           [enable_pop_os=no])])

AC_ARG_WITH([gtk],
    [AS_HELP_STRING([--without-gtk], [build the CLI only])],
    [], [with_gtk=yes])
AC_ARG_WITH([pulse],
    [AS_HELP_STRING([--without-pulse], [disable PulseAudio / pipewire-pulse])],
    [], [with_pulse=auto])
AC_ARG_WITH([pipewire],
    [AS_HELP_STRING([--without-pipewire], [do not probe native PipeWire])],
    [], [with_pipewire=auto])
AC_ARG_WITH([adwaita],
    [AS_HELP_STRING([--without-adwaita], [GTK4 without Libadwaita])],
    [], [with_adwaita=auto])
AC_ARG_WITH([wasapi],
    [AS_HELP_STRING([--without-wasapi], [disable WASAPI (Windows only)])],
    [], [with_wasapi=auto])

# Windows: WASAPI + Win32 libs; skip Pulse/PipeWire unless forced on.
have_wasapi=no
EVEDROP_WIN32_LIBS=
AS_IF([test "x$evedrop_os_family" = xwindows],
      [AS_IF([test "x$with_pulse" = xauto], [with_pulse=no])
       AS_IF([test "x$with_pipewire" = xauto], [with_pipewire=no])
       AS_IF([test "x$with_wasapi" != xno],
             [have_wasapi=yes
              AC_DEFINE([HAVE_WASAPI], [1], [Define if WASAPI loopback is used])
              EVEDROP_WIN32_LIBS="-lole32 -luuid"])],
      [AS_IF([test "x$with_pulse" = xauto], [with_pulse=yes])
       AS_IF([test "x$with_pipewire" = xauto], [with_pipewire=yes])])
AC_SUBST([EVEDROP_WIN32_LIBS])

# ---------------------------------------------------------------------------
# Library probes
# ---------------------------------------------------------------------------
m4_define([evedrop_pkg], [m4_ifdef([PKG_CHECK_MODULES], [$1], [$2])])

have_pulse=no
AS_IF([test "x$with_pulse" != xno],
      [evedrop_pkg(
          [PKG_CHECK_MODULES([PULSE], [libpulse libpulse-simple],
                             [have_pulse=yes], [have_pulse=no])],
          [have_pulse=no])])

have_pipewire=no
AS_IF([test "x$with_pipewire" != xno],
      [evedrop_pkg(
          [PKG_CHECK_MODULES([PIPEWIRE], [libpipewire-0.3],
                             [have_pipewire=yes], [have_pipewire=no])],
          [have_pipewire=no])])

have_curl=no
evedrop_pkg(
    [PKG_CHECK_MODULES([CURL], [libcurl], [have_curl=yes], [have_curl=no])],
    [AC_CHECK_LIB([curl], [curl_easy_init], [have_curl=yes])])
AS_IF([test "x$have_curl" != xyes && test "x$evedrop_os_family" = xwindows],
      [AC_CHECK_HEADERS([wininet.h],
                        [AC_DEFINE([HAVE_WININET], [1],
                                   [Define if WinINet is available])])])

have_cjson=no
evedrop_pkg(
    [PKG_CHECK_MODULES([CJSON], [libcjson], [have_cjson=yes], [have_cjson=no])],
    [have_cjson=no])
AC_CHECK_HEADERS([cjson/cJSON.h cJSON.h])

have_gtk=no
AS_IF([test "x$with_gtk" != xno],
      [evedrop_pkg(
          [PKG_CHECK_MODULES([GTK], [gtk4], [have_gtk=yes], [have_gtk=no])],
          [have_gtk=no])])

have_adwaita=no
AS_IF([test "x$with_adwaita" != xno && test "x$have_gtk" = xyes],
      [evedrop_pkg(
          [PKG_CHECK_MODULES([ADWAITA], [libadwaita-1],
                             [have_adwaita=yes], [have_adwaita=no])],
          [have_adwaita=no])])

AS_IF([test "x$enable_pop_os" = xyes],
      [EVEDROP_POP_CFLAGS="-O3 -march=native"
       AC_MSG_NOTICE([Pop!_OS optimizations enabled])])
AC_SUBST([EVEDROP_POP_CFLAGS])

AS_IF([test "x$have_pulse" = xyes],
      [AC_DEFINE([HAVE_PULSE], [1], [Define if PulseAudio is available])])
AS_IF([test "x$have_pipewire" = xyes],
      [AC_DEFINE([HAVE_PIPEWIRE], [1], [Define if PipeWire is available])])
AS_IF([test "x$have_curl" = xyes],
      [AC_DEFINE([HAVE_LIBCURL], [1], [Define if libcurl is available])])
AS_IF([test "x$have_gtk" = xyes],
      [AC_DEFINE([HAVE_GTK4], [1], [Define if GTK4 is available])])
AS_IF([test "x$have_adwaita" = xyes],
      [AC_DEFINE([HAVE_LIBADWAITA], [1], [Define if Libadwaita is available])])
AS_IF([test "x$enable_pop_os" = xyes || test "x$have_pipewire" = xyes],
      [AC_DEFINE([EVEDROP_PREFER_PIPEWIRE], [1],
                 [Prefer native PipeWire when both backends exist])])
AS_IF([test "x$evedrop_os_family" = xwindows],
      [AC_DEFINE([EVEDROP_OS_WINDOWS], [1], [Define when targeting Windows])])
AS_IF([test "x$evedrop_os_family" = xlinux],
      [AC_DEFINE([EVEDROP_OS_LINUX], [1], [Define when targeting Linux])])

AM_CONDITIONAL([HAVE_PULSE], [test "x$have_pulse" = xyes])
AM_CONDITIONAL([HAVE_PIPEWIRE], [test "x$have_pipewire" = xyes])
AM_CONDITIONAL([HAVE_LIBCURL], [test "x$have_curl" = xyes])
AM_CONDITIONAL([HAVE_GTK4], [test "x$have_gtk" = xyes])
AM_CONDITIONAL([HAVE_LIBADWAITA], [test "x$have_adwaita" = xyes])
AM_CONDITIONAL([HAVE_SYSTEM_CJSON], [test "x$have_cjson" = xyes])
AM_CONDITIONAL([HAVE_WASAPI], [test "x$have_wasapi" = xyes])
AM_CONDITIONAL([OS_WINDOWS], [test "x$evedrop_os_family" = xwindows])
AM_CONDITIONAL([OS_LINUX], [test "x$evedrop_os_family" = xlinux])
AM_CONDITIONAL([ENABLE_POP_OS], [test "x$enable_pop_os" = xyes])

# ffmpeg is required at runtime (encode/decode). Configure warns if missing.
AC_PATH_PROG([FFMPEG], [ffmpeg], [no])
AS_IF([test "x$FFMPEG" = xno],
      [AC_MSG_WARN([ffmpeg not found; evedrop will refuse to start until it is installed])])

# Linux Secret Service (GNOME Keyring / COSMIC / KWallet bridge)
have_secret=no
AS_IF([test "x$evedrop_os_family" = xlinux],
      [evedrop_pkg(
          [PKG_CHECK_MODULES([SECRET], [libsecret-1], [have_secret=yes], [have_secret=no])],
          [have_secret=no])])
AS_IF([test "x$have_secret" = xyes],
      [AC_DEFINE([HAVE_LIBSECRET], [1], [Define if libsecret is available])])
AM_CONDITIONAL([HAVE_LIBSECRET], [test "x$have_secret" = xyes])
AS_IF([test "x$evedrop_os_family" = xwindows],
      [EVEDROP_WIN32_LIBS="$EVEDROP_WIN32_LIBS -ladvapi32"])

AC_CONFIG_FILES([
    Makefile
    src/Makefile
    tests/Makefile
    data/evedrop.desktop
])
AC_OUTPUT

cat <<EOF

evedrop ${PACKAGE_VERSION}
  host triple       : ${host}
  OS family         : ${evedrop_os_family}
  host OS           : ${EVEDROP_OS_ID} (${EVEDROP_OS_NAME})
  Pop!_OS detected  : ${evedrop_is_pop}
  Pop!_OS opts      : ${enable_pop_os}
  PipeWire          : ${have_pipewire} (primary on Linux)
  PulseAudio        : ${have_pulse} (Linux fallback)
  WASAPI            : ${have_wasapi} (Windows loopback)
  libcurl           : ${have_curl}
  cJSON             : ${have_cjson} (vendored fallback if no)
  GTK4              : ${have_gtk}
  Libadwaita        : ${have_adwaita}
  libsecret         : ${have_secret}
  ffmpeg            : ${FFMPEG}

  ./configure --enable-pop-os-optimizations
  ./configure --without-gtk
  ./configure --host=x86_64-w64-mingw32 --with-target-os=windows

EOF
