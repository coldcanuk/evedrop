Name:           evedrop
Version:        0.1.0
Release:        1%{?dist}
Summary:        System audio transcriber with bring-your-own-key STT
License:        GPL-3.0-or-later
URL:            https://github.com/coldcanuk/evedrop
Source0:        %{name}-%{version}.tar.xz

BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  autoconf
BuildRequires:  automake
BuildRequires:  libtool
BuildRequires:  pkgconfig
BuildRequires:  pipewire-devel
BuildRequires:  pulseaudio-libs-devel
BuildRequires:  libcurl-devel
BuildRequires:  cjson-devel
BuildRequires:  gtk4-devel
BuildRequires:  libadwaita-devel
BuildRequires:  libsecret-devel

Requires:       pipewire-libs
Requires:       pulseaudio-libs
Requires:       libcurl
Requires:       gtk4
Requires:       libadwaita
Requires:       ffmpeg
Requires:       libsecret

%description
evedrop captures system loopback audio (PipeWire, with PulseAudio
fallback), chunks speech in memory as WAV, and transcribes it via
OpenAI, xAI, OpenRouter, Anthropic, or a custom OpenAI-compatible
endpoint. API keys stay on the local machine.

This spec builds on Fedora and Red Hat Enterprise Linux.

%prep
%autosetup

%build
if [ ! -f configure ]; then
    mkdir -p build-aux m4
    autoreconf -fi
fi
%configure
%make_build

%install
%make_install

%files
%{_bindir}/evedrop
%{_datadir}/applications/evedrop.desktop
%{_datadir}/doc/%{name}/

%changelog
* Thu Aug 13 2026 Frozen Packet <noreply@users.noreply.github.com> - 0.1.0-1
- Initial RPM package with PipeWire + PulseAudio capture.
