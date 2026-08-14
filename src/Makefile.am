bin_PROGRAMS = evedrop

evedrop_SOURCES = \
	main.c \
	ui.c \
	audio_capture.c \
	audio_convert.c \
	audio_pipewire.c \
	audio_pulse.c \
	audio_wasapi.c \
	provider_manager.c \
	config.c \
	keychain.c \
	session.c \
	queue.c \
	evedrop_ffmpeg.c \
	batch.c \
	models.c \
	wav.c \
	ringbuf.c \
	base64.c

evedrop_CFLAGS = \
	$(EVEDROP_C11_CFLAGS) \
	$(EVEDROP_POP_CFLAGS) \
	-I$(top_srcdir)/src \
	-I$(top_builddir) \
	$(PULSE_CFLAGS) \
	$(PIPEWIRE_CFLAGS) \
	$(CURL_CFLAGS) \
	$(CJSON_CFLAGS) \
	$(GTK_CFLAGS) \
	$(ADWAITA_CFLAGS) \
	$(SECRET_CFLAGS)

evedrop_LDADD = \
	$(PULSE_LIBS) \
	$(PIPEWIRE_LIBS) \
	$(CURL_LIBS) \
	$(CJSON_LIBS) \
	$(GTK_LIBS) \
	$(ADWAITA_LIBS) \
	$(SECRET_LIBS) \
	$(EVEDROP_WIN32_LIBS)

if !HAVE_SYSTEM_CJSON
evedrop_SOURCES += $(top_srcdir)/third_party/cJSON/cJSON.c
evedrop_CFLAGS += -I$(top_srcdir)/third_party/cJSON
endif
