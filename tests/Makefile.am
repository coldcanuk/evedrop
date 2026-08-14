AM_CFLAGS = $(EVEDROP_C11_CFLAGS) -I$(top_srcdir)/src -I$(top_builddir)

if !HAVE_SYSTEM_CJSON
AM_CFLAGS += -I$(top_srcdir)/third_party/cJSON
endif

check_PROGRAMS = test_wav test_ringbuf test_base64 test_config test_convert
TESTS = $(check_PROGRAMS)

test_wav_SOURCES = test_wav.c $(top_srcdir)/src/wav.c
test_ringbuf_SOURCES = test_ringbuf.c $(top_srcdir)/src/ringbuf.c
test_base64_SOURCES = test_base64.c $(top_srcdir)/src/base64.c
test_convert_SOURCES = test_convert.c $(top_srcdir)/src/audio_convert.c

test_config_SOURCES = test_config.c $(top_srcdir)/src/config.c
if HAVE_SYSTEM_CJSON
test_config_LDADD = $(CJSON_LIBS)
test_config_CFLAGS = $(AM_CFLAGS) $(CJSON_CFLAGS)
else
test_config_SOURCES += $(top_srcdir)/third_party/cJSON/cJSON.c
endif
