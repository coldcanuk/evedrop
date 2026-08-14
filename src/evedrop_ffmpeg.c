#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#endif

/* evedrop_ffmpeg.c: spawn ffmpeg to encode a PCM tap or decode a slice. */

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) && !defined(__CYGWIN__)
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "evedrop_ffmpeg.h"

enum {
    FF_RATE     = 16000,
    FF_PATH_MAX = 512,
    FF_PCM_MAX  = WAV_MAX_SAMPLES
};

#define FF_TRY(expr)                    \
    do {                                \
        ff_status_t s_ = (expr);        \
        if (s_ != FF_OK)                \
            return s_;                  \
    } while (0)

struct ff_enc {
#if defined(_WIN32) && !defined(__CYGWIN__)
    HANDLE proc;
    HANDLE stdin_wr;
#else
    pid_t pid;
    FILE *in;
#endif
};

static ff_status_t ff_search_path(char *out, size_t cap);
static ff_status_t ff_try_dir(char *out, size_t cap, const char *dir);
static ff_status_t ff_enc_spawn(ff_enc_t *enc, const char *mp3);
static ff_status_t ff_slurp_pcm(wav_blob_t *out, int fd);
static ff_status_t ff_decode_child(const ff_slice_t *spec, int out_fd);

bool ff_available(void)
{
    char bin[FF_PATH_MAX];
    return ff_bin_path(bin, sizeof(bin)) == FF_OK;
}

ff_status_t ff_bin_path(char *out, size_t cap)
{
    if (out == NULL || cap == 0)
        return FF_ERR_ARG;
    return ff_search_path(out, cap);
}

ff_status_t ff_enc_open(ff_enc_t **out, const char *mp3_path)
{
    if (out == NULL || mp3_path == NULL || mp3_path[0] == '\0')
        return FF_ERR_ARG;
    if (!ff_available())
        return FF_ERR_MISS;

    ff_enc_t *enc = calloc(1, sizeof(*enc));
    if (enc == NULL)
        return FF_ERR_ALLOC;
    ff_status_t st = ff_enc_spawn(enc, mp3_path);
    if (st != FF_OK) {
        free(enc);
        return st;
    }
    *out = enc;
    return FF_OK;
}

ff_status_t ff_enc_write(ff_enc_t *enc, const int16_t *pcm, size_t samples)
{
    if (enc == NULL || pcm == NULL)
        return FF_ERR_ARG;
    if (samples == 0)
        return FF_OK;
#if defined(_WIN32) && !defined(__CYGWIN__)
    DWORD n = 0;
    DWORD want = (DWORD)(samples * sizeof(int16_t));
    if (!WriteFile(enc->stdin_wr, pcm, want, &n, NULL) || n != want)
        return FF_ERR_IO;
#else
    if (enc->in == NULL)
        return FF_ERR_IO;
    size_t n = fwrite(pcm, sizeof(int16_t), samples, enc->in);
    if (n != samples)
        return FF_ERR_IO;
#endif
    return FF_OK;
}

ff_status_t ff_enc_close(ff_enc_t *enc)
{
    if (enc == NULL)
        return FF_OK;
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (enc->stdin_wr != NULL)
        CloseHandle(enc->stdin_wr);
    if (enc->proc != NULL) {
        WaitForSingleObject(enc->proc, 15000);
        CloseHandle(enc->proc);
    }
#else
    if (enc->in != NULL)
        fclose(enc->in);
    if (enc->pid > 0) {
        int status = 0;
        (void)waitpid(enc->pid, &status, 0);
    }
#endif
    free(enc);
    return FF_OK;
}

ff_status_t ff_decode_slice(wav_blob_t *out, const ff_slice_t *spec)
{
    if (out == NULL || spec == NULL || spec->path == NULL)
        return FF_ERR_ARG;
    memset(out, 0, sizeof(*out));
    if (!ff_available())
        return FF_ERR_MISS;

#if defined(_WIN32) && !defined(__CYGWIN__)
    return FF_ERR_EXEC;
#else
    int pipefd[2];
    if (pipe(pipefd) != 0)
        return FF_ERR_IO;
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return FF_ERR_EXEC;
    }
    if (pid == 0) {
        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0)
            _exit(127);
        close(pipefd[1]);
        ff_status_t st = ff_decode_child(spec, STDOUT_FILENO);
        _exit(st == FF_OK ? 0 : 127);
    }
    close(pipefd[1]);
    ff_status_t st = ff_slurp_pcm(out, pipefd[0]);
    close(pipefd[0]);
    int status = 0;
    (void)waitpid(pid, &status, 0);
    return st;
#endif
}

static ff_status_t ff_search_path(char *out, size_t cap)
{
    const char *path = getenv("PATH");
    if (path == NULL || path[0] == '\0')
        return FF_ERR_MISS;

    char buf[FF_PATH_MAX];
    size_t n = 0;
    const char *p;
    for (p = path; *p != '\0'; p++) {
#if defined(_WIN32) && !defined(__CYGWIN__)
        if (*p == ';') {
#else
        if (*p == ':') {
#endif
            buf[n] = '\0';
            if (n > 0 && ff_try_dir(out, cap, buf) == FF_OK)
                return FF_OK;
            n = 0;
            continue;
        }
        if (n + 1 < sizeof(buf))
            buf[n++] = *p;
    }
    buf[n] = '\0';
    if (n > 0)
        return ff_try_dir(out, cap, buf);
    return FF_ERR_MISS;
}

static ff_status_t ff_try_dir(char *out, size_t cap, const char *dir)
{
#if defined(_WIN32) && !defined(__CYGWIN__)
    int n = snprintf(out, cap, "%s\\ffmpeg.exe", dir);
    if (n < 0 || (size_t)n >= cap)
        return FF_ERR_IO;
    if (GetFileAttributesA(out) == INVALID_FILE_ATTRIBUTES)
        return FF_ERR_MISS;
    return FF_OK;
#else
    int n = snprintf(out, cap, "%s/ffmpeg", dir);
    if (n < 0 || (size_t)n >= cap)
        return FF_ERR_IO;
    if (access(out, X_OK) != 0)
        return FF_ERR_MISS;
    return FF_OK;
#endif
}

#if defined(_WIN32) && !defined(__CYGWIN__)
static ff_status_t ff_enc_spawn(ff_enc_t *enc, const char *mp3)
{
    char bin[FF_PATH_MAX];
    char cmd[1024];
    FF_TRY(ff_bin_path(bin, sizeof(bin)));
    int n = snprintf(cmd, sizeof(cmd),
        "\"%s\" -hide_banner -nostdin -loglevel error "
        "-f s16le -ar 16000 -ac 1 -i pipe:0 "
        "-codec:a libmp3lame -qscale:a 4 -y \"%s\"",
        bin, mp3);
    if (n < 0 || (size_t)n >= sizeof(cmd))
        return FF_ERR_ARG;

    SECURITY_ATTRIBUTES sa = {0};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0))
        return FF_ERR_IO;
    SetHandleInformation(wr, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si = {0};
    PROCESS_INFORMATION pi = {0};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = rd;
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, NULL, &si, &pi)) {
        CloseHandle(rd);
        CloseHandle(wr);
        return FF_ERR_EXEC;
    }
    CloseHandle(rd);
    CloseHandle(pi.hThread);
    enc->proc = pi.hProcess;
    enc->stdin_wr = wr;
    return FF_OK;
}
#else
static ff_status_t ff_enc_spawn(ff_enc_t *enc, const char *mp3)
{
    char bin[FF_PATH_MAX];
    FF_TRY(ff_bin_path(bin, sizeof(bin)));

    int pipefd[2];
    if (pipe(pipefd) != 0)
        return FF_ERR_IO;
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return FF_ERR_EXEC;
    }
    if (pid == 0) {
        close(pipefd[1]);
        if (dup2(pipefd[0], STDIN_FILENO) < 0)
            _exit(127);
        close(pipefd[0]);
        execl(bin, "ffmpeg", "-hide_banner", "-nostdin", "-loglevel", "error",
              "-f", "s16le", "-ar", "16000", "-ac", "1", "-i", "pipe:0",
              "-codec:a", "libmp3lame", "-qscale:a", "4", "-y", mp3,
              (char *)NULL);
        _exit(127);
    }
    close(pipefd[0]);
    enc->pid = pid;
    enc->in = fdopen(pipefd[1], "wb");
    if (enc->in == NULL) {
        close(pipefd[1]);
        return FF_ERR_IO;
    }
    return FF_OK;
}

static ff_status_t ff_decode_child(const ff_slice_t *spec, int out_fd)
{
    (void)out_fd;
    char bin[FF_PATH_MAX];
    char ss[16];
    char dur[16];
    if (ff_bin_path(bin, sizeof(bin)) != FF_OK)
        return FF_ERR_MISS;
    snprintf(ss, sizeof(ss), "%u", spec->start_s);
    snprintf(dur, sizeof(dur), "%u", spec->dur_s == 0 ? 30u : spec->dur_s);
    execl(bin, "ffmpeg", "-hide_banner", "-loglevel", "error",
          "-ss", ss, "-t", dur, "-i", spec->path,
          "-f", "s16le", "-acodec", "pcm_s16le", "-ac", "1", "-ar", "16000",
          "pipe:1", (char *)NULL);
    return FF_ERR_EXEC;
}

static ff_status_t ff_slurp_pcm(wav_blob_t *out, int fd)
{
    size_t cap = (size_t)FF_PCM_MAX;
    int16_t *pcm = calloc(cap, sizeof(int16_t));
    if (pcm == NULL)
        return FF_ERR_ALLOC;

    size_t got = 0;
    while (got < cap) {
        ssize_t n = read(fd, (uint8_t *)pcm + got * sizeof(int16_t),
                         (cap - got) * sizeof(int16_t));
        if (n < 0) {
            free(pcm);
            return FF_ERR_IO;
        }
        if (n == 0)
            break;
        got += (size_t)n / sizeof(int16_t);
    }
    if (got == 0) {
        free(pcm);
        return FF_ERR_IO;
    }
    wav_status_t st = wav_from_pcm16(out, pcm, got, (uint32_t)FF_RATE);
    free(pcm);
    return (st == WAV_OK) ? FF_OK : FF_ERR_ALLOC;
}
#endif
