ACLOCAL_AMFLAGS = -I m4
SUBDIRS = src tests

dist_doc_DATA = README.md AGENTS.md CLAUDE.md RESEARCH.md CHANGELOG.md LICENSE
desktopdir = $(datadir)/applications
desktop_DATA = data/evedrop.desktop

EXTRA_DIST = \
	autogen.sh \
	data/evedrop.desktop.in \
	third_party/cJSON/cJSON.c \
	third_party/cJSON/cJSON.h \
	third_party/cJSON/README \
	tests/run-local.sh \
	packaging/debian/control \
	packaging/debian/rules \
	packaging/debian/changelog \
	packaging/debian/copyright \
	packaging/debian/source/format \
	packaging/rpm/evedrop.spec \
	packaging/arch/PKGBUILD \
	packaging/win32/evedrop.nsi \
	packaging/win32/collect-dlls.sh
