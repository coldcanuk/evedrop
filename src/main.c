/* main.c: owns process entry, CLI flags, and UI startup. */

#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

#include <stdio.h>
#include <string.h>

#include "audio_capture.h"
#include "ui.h"

#ifndef PACKAGE_VERSION
#define PACKAGE_VERSION "0.1.0"
#endif

#define EVEDROP_FLAG_HELP    "--help"
#define EVEDROP_FLAG_VERSION "--version"
#define EVEDROP_FLAG_LIST    "--list-devices"
#define EVEDROP_FLAG_H       "-h"
#define EVEDROP_FLAG_V       "-V"

static void evedrop_print_help(void);
static int evedrop_list_devices(void);
static int evedrop_cli(const char *flag);

int main(int argc, char **argv)
{
    if (argc > 1 && argv[1][0] == '-')
        return evedrop_cli(argv[1]);
    return ui_run(argc, argv);
}

static int evedrop_cli(const char *flag)
{
    if (strcmp(flag, EVEDROP_FLAG_HELP) == 0 || strcmp(flag, EVEDROP_FLAG_H) == 0) {
        evedrop_print_help();
        return 0;
    }
    if (strcmp(flag, EVEDROP_FLAG_VERSION) == 0 || strcmp(flag, EVEDROP_FLAG_V) == 0) {
        printf("evedrop %s (%s)\n",
               PACKAGE_VERSION,
               audio_backend_label(audio_preferred_backend()));
        return 0;
    }
    if (strcmp(flag, EVEDROP_FLAG_LIST) == 0)
        return evedrop_list_devices();

    fprintf(stderr, "evedrop: unknown option '%s'\n", flag);
    evedrop_print_help();
    return 1;
}

static void evedrop_print_help(void)
{
    puts("evedrop — system audio transcriber");
    puts("Usage: evedrop [option]");
    puts("  --list-devices   print loopback / monitor sources");
    puts("  --version        print version and audio backend");
    puts("  --help           this message");
    puts("With no options, opens the GTK configuration and live log.");
}

static int evedrop_list_devices(void)
{
    audio_t *ctx = NULL;
    if (audio_create(&ctx) != AUDIO_OK) {
        fprintf(stderr, "evedrop: cannot allocate capture context\n");
        return 1;
    }

    audio_device_t rows[AUDIO_MAX_DEVICES];
    size_t count = 0;
    audio_list_t spec = {.out = rows, .cap = AUDIO_MAX_DEVICES, .out_count = &count};
    audio_status_t st = audio_list_devices(ctx, &spec);
    audio_destroy(ctx);
    if (st != AUDIO_OK) {
        fprintf(stderr, "evedrop: device listing failed (%s)\n",
                audio_backend_label(audio_preferred_backend()));
        return 1;
    }
    if (count == 0) {
        puts("No loopback sources found. Is PipeWire, PulseAudio, or WASAPI available?");
        return 0;
    }

    size_t i;
    for (i = 0; i < count; i++) {
        printf("%s\t%s\t%s\n",
               rows[i].is_monitor ? "monitor" : "source",
               rows[i].name,
               rows[i].description);
    }
    return 0;
}
