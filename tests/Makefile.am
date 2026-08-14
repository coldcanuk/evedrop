AM_CFLAGS = $(EVEDROP_C11_CFLAGS) -I$(top_srcdir)/src -I$(top_builddir)

if !HAVE_SYSTEM_CJSON
AM_CFLAGS += -I$(top_srcdir)/third_party/cJSON
endif

check_PROGRAMS = test_wav test_ringbuf test_base64 test_config test_convert \
	test_session test_queue test_ffmpeg test_models
TESTS = $(check_PROGRAMS)

test_wav_SOURCES = test_wav.c $(top_srcdir)/src/wav.c
test_ringbuf_SOURCES = test_ringbuf.c $(top_srcdir)/src/ringbuf.c
test_base64_SOURCES = test_base64.c $(top_srcdir)/src/base64.c
test_convert_SOURCES = test_convert.c $(top_srcdir)/src/audio_convert.c

test_config_SOURCES = test_config.c $(top_srcdir)/src/config.c \
	$(top_srcdir)/src/keychain.c
test_session_SOURCES = test_session.c \
	$(top_srcdir)/src/session.c \
	$(top_srcdir)/src/config.c \
	$(top_srcdir)/src/keychain.c
test_queue_SOURCES = test_queue.c \
	$(top_srcdir)/src/queue.c \
	$(top_srcdir)/src/session.c \
	$(top_srcdir)/src/config.c \
	$(top_srcdir)/src/keychain.c
test_ffmpeg_SOURCES = test_ffmpeg.c \
	$(top_srcdir)/src/evedrop_ffmpeg.c \
	$(top_srcdir)/src/wav.c
test_models_SOURCES = test_models.c $(top_srcdir)/src/models.c

if HAVE_SYSTEM_CJSON
test_config_LDADD = $(CJSON_LIBS)
test_config_CFLAGS = $(AM_CFLAGS) $(CJSON_CFLAGS)
test_session_LDADD = $(CJSON_LIBS)
test_session_CFLAGS = $(AM_CFLAGS) $(CJSON_CFLAGS)
test_queue_LDADD = $(CJSON_LIBS)
test_queue_CFLAGS = $(AM_CFLAGS) $(CJSON_CFLAGS)
test_models_LDADD = $(CJSON_LIBS) $(CURL_LIBS)
test_models_CFLAGS = $(AM_CFLAGS) $(CJSON_CFLAGS) $(CURL_CFLAGS)
else
test_config_SOURCES += $(top_srcdir)/third_party/cJSON/cJSON.c
test_session_SOURCES += $(top_srcdir)/third_party/cJSON/cJSON.c
test_queue_SOURCES += $(top_srcdir)/third_party/cJSON/cJSON.c
test_models_SOURCES += $(top_srcdir)/third_party/cJSON/cJSON.c
test_models_LDADD = $(CURL_LIBS)
test_models_CFLAGS = $(AM_CFLAGS) $(CURL_CFLAGS)
endif
