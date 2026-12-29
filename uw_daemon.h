/* SPDX-License-Identifier: MIT */
/* uw_daemon.h -- uw-patcher's server: the protocol on 127.0.0.1:9440 and its state.
 *
 * Nothing here is the console's: what is comes in through struct uw_backend, so that
 * test-uw-daemon.c runs this same code on a PC. Included by uw-patcher.c.
 *
 * One client at a time, one command per connection. The calls that change the mode run on a
 * worker thread (they block for 4.3 s, and up to 60 s when the console's service hangs);
 * everything else, the backend's memory reads too, runs on the server's own thread and never
 * while the worker is in a call. */
#ifndef UW_DAEMON_H
#define UW_DAEMON_H

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef UW_PORT
#define UW_PORT 9440
#endif
#ifndef UW_CLIENT_MS
#define UW_CLIENT_MS 2000       /* a client's whole command, and our whole reply */
#endif
#ifndef UW_CALL_MS
#define UW_CALL_MS 10000        /* a command's answer: below the client's UW_HDMI_CHANGE_MS */
#endif
#define UW_STACK 0x100000u      /* the probes ran the service's calls on a 1 MB stack */
#define UW_NOT_ASKED 0xffffffffu

/* res/ref/aspect are SceSysAvControl's request codes. All were checked by running its own
 * encoder (0x42ae50) in an emulator: each gives the mode number beside it. */
struct uw_mode { int id, w, h, hz100; uint32_t res, ref, asp; };
static const struct uw_mode uw_modes[] = {
    { 80, 2560, 1080,  5994, 0x10, 0x3, 3 }, { 83, 2560, 1080, 11988, 0x10, 0xd, 3 },
    { 81, 3440, 1440,  5994, 0x11, 0x3, 3 }, { 84, 3440, 1440, 11988, 0x11, 0xd, 3 },
    { 82, 5120, 2160,  5994, 0x12, 0x3, 3 }, { 85, 5120, 2160, 11988, 0x12, 0xd, 3 },
    { 86, 3840, 1080,  5994, 0x13, 0x3, 4 }, { 89, 3840, 1080, 11988, 0x13, 0xd, 4 },
    { 87, 5120, 1440,  5994, 0x14, 0x3, 4 }, { 90, 5120, 1440, 11988, 0x14, 0xd, 4 },
    { 88, 7680, 2160,  5994, 0x15, 0x3, 4 },
    /* 16:9: the first is SET's and the fallback; the others are only restored to. */
    {  8, 1920, 1080,  5994, 0x0b, 0x3, 0xff },
    { 47, 3840, 2160,  5994, 0x0c, 0x3, 0xff }, { 54, 3840, 2160, 11988, 0x0c, 0xd, 0xff },
    { 67, 2560, 1440,  5994, 0x0f, 0x3, 0xff }, { 69, 2560, 1440, 11988, 0x0f, 0xd, 0xff },
    { 46, 1920, 1080, 11988, 0x0b, 0xd, 0xff }, {  2, 1280,  720,  5994, 0x09, 0x3, 0xff },
};
enum { UW_MODE_COUNT = sizeof(uw_modes) / sizeof(uw_modes[0]), UW_ULTRAWIDE_COUNT = 11, UW_MODE_1080P = 8 };

struct uw_backend {
    int (*patch)(void);         /* 1 when the 2 bytes are in place, after putting them there if need be */
    int (*patch_check)(void);   /* the same, only looking */
    int (*init)(void);          /* connects to the service: 0, or its error. On the worker. */
    int (*change)(const struct uw_mode *mode);  /* asks for the mode: 0, or its error. On the worker. */
    int (*active)(void);        /* the mode number the console sends now, -1 when it can't be read */
    void (*log)(const char *line);
    /* Optional, read-only (v3.1): called before and after every SET / SET_MODE, and on STATUS. */
    void (*diag)(const char *when);
    /* Optional (v3.1): appends " key=value" tokens to the STATUS reply. */
    void (*status_extra)(char *out, size_t size);
    /* Optional, read-only (v3.4, v3.6): 1 when PS5 Settings is on 1080i (v_mode=1, labeled
     * 3440x1440 since v3.6) and the menu hook that turns 1080i into 3440x1440@59.94 (mode 81)
     * is in place. Then mode 81 is the mode the console is meant to be in, and SET saves it to
     * restore to. (Before v3.6 the menu hook was on 1440p, v_mode=6.) */
    int (*menu_ultrawide)(void);
    /* Optional: called on the server thread while idle (every tick_ms ms) and after each client.
     * v3.8 uses it to apply mode 81 when Settings is already on 1080i and to install a skipped hook. */
    void (*tick)(void);
    int tick_ms;
};

enum { UW_JOB_INIT, UW_JOB_CHANGE };
enum { UW_RUNNING, UW_DONE, UW_ABANDONED };

static struct {
    const struct uw_backend *ops;
    int patch, ipmi;            /* as last seen */
    int active;                 /* the same */
    int ultrawide;              /* a SET for one of the 11 went through, and nothing undid it */
    int prev;                   /* the mode before it, -1: none saved */
    int quit;
    struct {
        int kind, state, finished, rc, back_rc;
        const struct uw_mode *mode, *back;
    } job;
} uw = { .active = -1, .prev = -1, .job = { .finished = 1 } };

static int uw_client_command; /* v3.13: set by SET/RESTORE/QUIT from port 9440, cleared by the tick */

static long uw_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void uw_sleep(int ms)
{
    struct timespec time = { ms / 1000, (long)(ms % 1000) * 1000000 };
    nanosleep(&time, NULL);
}

__attribute__((format(printf, 1, 2))) static void uw_log(const char *format, ...)
{
    char line[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    uw.ops->log(line);
}

static const struct uw_mode *uw_mode_by_id(int id)
{
    for (int i = 0; i < UW_MODE_COUNT; i++)
        if (uw_modes[i].id == id) return &uw_modes[i];
    return NULL;
}

static int uw_is_ultrawide(int id) { return id >= 80 && id <= 90; }

enum { UW_MODE_MENU_UW = 81 };   /* 3440x1440@59.94, what Settings 1080i sends with the menu hook */

/* The console is in mode 81 because Settings says 1080i, not because a program asked for it. */
static int uw_menu_ultrawide(void) { return uw.ops->menu_ultrawide && uw.ops->menu_ultrawide() == 1; }

/* ---- the worker ---------------------------------------------------------------- */

static void *uw_worker(void *unused)
{
    int running = UW_RUNNING;
    (void)unused;
    uw.job.rc = uw.job.kind == UW_JOB_INIT ? uw.ops->init() : uw.ops->change(uw.job.mode);
    /* Nobody waited so long: the client was told no, so an ultrawide mode is undone here. */
    if (!__atomic_compare_exchange_n(&uw.job.state, &running, UW_DONE, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) &&
        uw.job.kind == UW_JOB_CHANGE && uw.job.back && uw.job.rc == 0)
        uw.job.back_rc = uw.ops->change(uw.job.back);
    __atomic_store_n(&uw.job.finished, 1, __ATOMIC_RELEASE);
    return NULL;
}

static int uw_busy(void) { return !__atomic_load_n(&uw.job.finished, __ATOMIC_ACQUIRE); }

/* Reads what the console does now. Not while the worker is in a call. */
static void uw_look(void)
{
    if (uw_busy()) return;
    if (uw.job.state == UW_ABANDONED) {
        uw_log("the call given up on has ended: rc=0x%x%s", (unsigned)uw.job.rc,
               uw.job.kind != UW_JOB_CHANGE || !uw.job.back || uw.job.rc ? ""
               : uw.job.back_rc ? ", and undoing it failed" : ", and was undone");
        if (uw.job.kind == UW_JOB_INIT) uw.ipmi = uw.job.rc == 0;
        else if (uw.job.rc == 0 && !(uw.ultrawide = uw.job.back && uw.job.back_rc)) uw.prev = -1;
        uw.job.state = UW_DONE;
    }
    uw.patch = uw.ops->patch_check() == 1;
    uw.active = uw.ops->active();
}

/* Runs a job and waits until deadline. 1: it ended and *rc is its result; 0: it didn't. */
static int uw_run(int kind, const struct uw_mode *mode, const struct uw_mode *back, long deadline, int *rc)
{
    pthread_attr_t attributes;
    pthread_t thread;
    int running = UW_RUNNING, failed;

    while (uw_busy() && uw_now() < deadline) uw_sleep(10);
    if (uw_busy()) return 0;
    uw_look();
    uw.job.kind = kind;
    uw.job.mode = mode;
    uw.job.back = back;
    uw.job.rc = uw.job.back_rc = -1;
    uw.job.state = UW_RUNNING;
    __atomic_store_n(&uw.job.finished, 0, __ATOMIC_RELEASE);
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, UW_STACK);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    failed = pthread_create(&thread, &attributes, uw_worker, NULL);
    pthread_attr_destroy(&attributes);
    if (failed) {
        uw_log("no thread for the call: errno=%d", failed);
        uw.job.state = UW_DONE;
        __atomic_store_n(&uw.job.finished, 1, __ATOMIC_RELEASE);
        *rc = (int)UW_NOT_ASKED;
        return 1;
    }
    while (uw_busy() && uw_now() < deadline) uw_sleep(5);
    if (uw_busy() && __atomic_compare_exchange_n(&uw.job.state, &running, UW_ABANDONED, 0, __ATOMIC_ACQ_REL,
                                                 __ATOMIC_ACQUIRE))
        return 0;
    while (uw_busy()) uw_sleep(1);      /* done in this very moment */
    *rc = uw.job.rc;
    return 1;
}

static int uw_connect(long deadline)
{
    int rc = -1;
    if (uw.ipmi) return 1;
    if (!uw_run(UW_JOB_INIT, NULL, NULL, deadline, &rc)) {
        uw_log("connecting to the AV service: no answer in time");
        return 0;
    }
    uw.ipmi = rc == 0;
    uw_log("connecting to the AV service: rc=0x%x", (unsigned)rc);
    return uw.ipmi;
}

/* ---- the commands ---------------------------------------------------------------- */

__attribute__((format(printf, 3, 4))) static void uw_reply(char *out, size_t size, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(out, size, format, arguments);
    va_end(arguments);
}

/* Asks for a mode and looks whether the console sends it: 0 with it applied, else the reply is
 * an ERR line. back: what a call that ends too late is undone with, NULL to leave it. */
static int uw_change(const struct uw_mode *mode, const struct uw_mode *back, long deadline, char *out, size_t size)
{
    const long begun = uw_now();
    int rc = -1;

    if (!uw_connect(deadline)) {
        uw_reply(out, size, "ERR rc=0x%x reason=%s", UW_NOT_ASKED, uw_busy() ? "busy" : "ipmi_not_ready");
        return -1;
    }
    uw_log("asking for mode %d (%dx%d@%d.%02d res=0x%x ref=0x%x asp=0x%x)", mode->id, mode->w, mode->h,
           mode->hz100 / 100, mode->hz100 % 100, mode->res, mode->ref, mode->asp);
    if (!uw_run(UW_JOB_CHANGE, mode, back, deadline, &rc)) {
        uw_log("mode %d: no answer after %ld ms", mode->id, uw_now() - begun);
        uw_reply(out, size, "ERR rc=0x%x reason=timeout", UW_NOT_ASKED);
        return -1;
    }
    uw_look();
    uw_log("mode %d: rc=0x%x after %ld ms, active=%d", mode->id, (unsigned)rc, uw_now() - begun, uw.active);
    if (rc) {
        uw_reply(out, size, "ERR rc=0x%x reason=console_refused active=%d", (unsigned)rc, uw.active);
        return -1;
    }
    /* The console also answers 0 and sends another mode, where it holds that the monitor
     * doesn't take this one. */
    if (uw.active >= 0 && uw.active != mode->id) {
        uw_reply(out, size, "ERR rc=0x0 reason=not_applied active=%d", uw.active);
        return 1;
    }
    return 0;
}

static int uw_restore(long deadline, char *out, size_t size)
{
    const struct uw_mode *mode, *base = uw_mode_by_id(UW_MODE_1080P);
    int result;

    /* A SET given up on undoes itself: wait for that rather than ask beside it. */
    while (uw_busy() && uw_now() < deadline) uw_sleep(10);
    if (uw_busy()) {
        uw_reply(out, size, "ERR rc=0x%x reason=busy", UW_NOT_ASKED);
        return -1;
    }
    uw_look();
    if (!uw.ultrawide && !uw_is_ultrawide(uw.active)) {
        uw_log("restore: the output is not ultrawide (active=%d), nothing asked", uw.active);
        uw_reply(out, size, "OK mode=%d rc=0x0", uw.active);
        return 0;
    }
    mode = uw_mode_by_id(uw.prev);
    if (mode && mode->id == UW_MODE_MENU_UW && uw.prev == UW_MODE_MENU_UW && uw_menu_ultrawide()) {
        /* Saved by SET while Settings 1080i was sending mode 81: go back to it (v3.4). */
    } else if (!mode || uw_is_ultrawide(mode->id)) {
        /* Nothing saved and mode 81 on screen from Settings 1080i: leave it (v3.4). */
        if (uw.prev < 0 && uw.active == UW_MODE_MENU_UW && uw_menu_ultrawide()) {
            uw_log("restore: mode 81 is what Settings 1080i sends, nothing asked");
            uw.ultrawide = 0;
            uw_reply(out, size, "OK mode=%d rc=0x0", uw.active);
            return 0;
        }
        mode = base;
    }
    /* Already there (SET asked for the same mode 81): asking again would only run the mode
     * change once more. Nothing on screen changes either way. */
    if (mode->id == UW_MODE_MENU_UW && uw.active == mode->id) {
        uw_log("restore: mode 81 is already on screen, nothing asked");
        uw.ultrawide = 0;
        uw.prev = -1;
        uw_reply(out, size, "OK mode=%d rc=0x0", uw.active);
        return 0;
    }
    result = uw_change(mode, NULL, deadline, out, size);
    if (result && !uw_busy() && mode != base) {
        uw_log("restore: mode %d didn't come back, trying 1920x1080@59.94", mode->id);
        mode = base;
        result = uw_change(mode, NULL, deadline, out, size);
    }
    /* Any 16:9 mode is what was asked for; so is mode 81 when it is the one saved. */
    if (result == 1 && (!uw_is_ultrawide(uw.active) || (mode->id == UW_MODE_MENU_UW && uw.active == UW_MODE_MENU_UW)))
        result = 0;
    if (result) return -1;
    uw.ultrawide = 0;
    uw.prev = -1;
    uw_reply(out, size, "OK mode=%d rc=0x0", uw.active >= 0 ? uw.active : mode->id);
    return 0;
}

static void uw_diag(const char *when)
{
    if (uw.ops->diag) uw.ops->diag(when);
}

static void uw_set(const struct uw_mode *mode, long deadline, char *out, size_t size)
{
    const struct uw_mode *back;
    int result;

    while (uw_busy() && uw_now() < deadline) uw_sleep(10);
    if (uw_busy()) {
        uw_reply(out, size, "ERR rc=0x%x reason=busy", UW_NOT_ASKED);
        uw_diag("SET refused: busy");
        return;
    }
    uw_look();
    uw_diag("before SET");
    if (!uw_is_ultrawide(mode->id)) {
        if (uw_change(mode, NULL, deadline, out, size)) { uw_diag("after SET"); return; }
        uw.ultrawide = 0;
        uw.prev = -1;
    } else {
        /* Without the patch the console drops every ultrawide mode, and one that is refused
         * could still blank the picture: don't ask. */
        if (!uw.patch && !(uw.patch = uw.ops->patch() == 1)) {
            uw_reply(out, size, "ERR rc=0x%x reason=patch_not_applied", UW_NOT_ASKED);
            uw_diag("after SET");
            return;
        }
        if (uw.prev < 0 && !uw.ultrawide) {
            if (uw_mode_by_id(uw.active) && !uw_is_ultrawide(uw.active))
                uw.prev = uw.active;
            else if (uw.active == UW_MODE_MENU_UW && uw_menu_ultrawide())
                uw.prev = UW_MODE_MENU_UW;  /* Settings 1080i put it there: go back to it */
            else
                uw.prev = UW_MODE_1080P;    /* unknown, or a 21:9 mode nobody's Settings asked for */
            uw_log("saved mode %d to restore (active=%d)", uw.prev, uw.active);
        }
        back = uw_mode_by_id(uw.prev);
        if (!back) back = uw_mode_by_id(UW_MODE_1080P);
        result = uw_change(mode, back, deadline, out, size);
        if (result == 1 && !uw_is_ultrawide(uw.active)) {
            /* The request stays with the service, which could apply it later: replace it. */
            char ignored[128];
            const int shown = uw.active;
            (void)uw_change(back, NULL, deadline, ignored, sizeof(ignored));
            uw.ultrawide = uw_is_ultrawide(uw.active);
            uw_log("mode %d was not applied (the console sent %d): the request is withdrawn", mode->id, shown);
        }
        if (result) {
            if (result == 1 && uw_is_ultrawide(uw.active)) uw.ultrawide = 1;
            if (!uw.ultrawide && !uw_busy()) uw.prev = -1;
            uw_diag("after SET");
            return;
        }
        uw.ultrawide = 1;
    }
    uw_diag("after SET");
    uw_reply(out, size, "OK mode=%d w=%d h=%d hz=%d.%02d rc=0x0 active=%d", mode->id, mode->w, mode->h,
             mode->hz100 / 100, mode->hz100 % 100, uw.active);
}

/* "60" or "59.94" as 5994, "120" or "119.88" as 11988, 0 for another. */
static int uw_parse_hz(const char *text)
{
    static const struct { const char *text; int hz100; } known[] = {
        { "59.94", 5994 }, { "60", 5994 }, { "60.0", 5994 }, { "60.00", 5994 },
        { "119.88", 11988 }, { "120", 11988 }, { "120.0", 11988 }, { "120.00", 11988 },
    };
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
        if (!strcmp(text, known[i].text)) return known[i].hz100;
    return 0;
}

/* One command line, without its newline, to one reply line, without its own. */
static void uw_command(const char *line, char *out, size_t size)
{
    char word[4][16] = { { 0 } }, extra[2] = { 0 };
    const long deadline = uw_now() + UW_CALL_MS;
    const int words = sscanf(line, "%15s %15s %15s %15s %1s", word[0], word[1], word[2], word[3], extra);
    const struct uw_mode *mode = NULL, *now;

    for (char *at = word[0]; *at; at++) *at = (char)toupper((unsigned char)*at);
    if (words == 1 && !strcmp(word[0], "PING")) {
        uw_look();
        uw_reply(out, size, "OK PONG proto=1 patch=%d ipmi=%d", uw.patch, uw.ipmi);
    } else if (words == 1 && !strcmp(word[0], "STATUS")) {
        uw_look();
        now = uw_mode_by_id(uw.active);
        uw_reply(out, size, "OK proto=1 patch=%d ipmi=%d mode=%d prev=%d w=%d h=%d hz=%d.%02d", uw.patch, uw.ipmi,
                 uw.active, uw.prev, now ? now->w : 0, now ? now->h : 0, now ? now->hz100 / 100 : 0,
                 now ? now->hz100 % 100 : 0);
        uw_diag("STATUS");
        if (uw.ops->status_extra) {
            const size_t used = strlen(out);
            if (used < size) uw.ops->status_extra(out + used, size - used);
        }
    } else if (words == 1 && !strcmp(word[0], "MODES")) {
        size_t used = (size_t)snprintf(out, size, "OK");
        for (int i = 0; i < UW_ULTRAWIDE_COUNT && used < size; i++)
            used += (size_t)snprintf(out + used, size - used, " %d:%dx%d@%d.%02d", uw_modes[i].id, uw_modes[i].w,
                                     uw_modes[i].h, uw_modes[i].hz100 / 100, uw_modes[i].hz100 % 100);
    } else if ((words == 4 && !strcmp(word[0], "SET")) || (words == 2 && !strcmp(word[0], "SET_MODE"))) {
        /* The 11, and 1920x1080@59.94 right after them. */
        for (int i = 0; i <= UW_ULTRAWIDE_COUNT && !mode; i++) {
            char number[3][16];
            snprintf(number[0], sizeof(number[0]), "%d", uw_modes[i].id);
            snprintf(number[1], sizeof(number[1]), "%d", uw_modes[i].w);
            snprintf(number[2], sizeof(number[2]), "%d", uw_modes[i].h);
            if (words == 2 ? !strcmp(word[1], number[0])
                           : !strcmp(word[1], number[1]) && !strcmp(word[2], number[2]) &&
                                 uw_parse_hz(word[3]) == uw_modes[i].hz100)
                mode = &uw_modes[i];
        }
        if (mode) { uw_client_command = 1; uw_set(mode, deadline, out, size); }
        else uw_reply(out, size, "ERR rc=0x%x reason=unsupported_mode", UW_NOT_ASKED);
    } else if (words == 1 && !strcmp(word[0], "RESTORE")) {
        uw_client_command = 1;
        (void)uw_restore(deadline, out, size);
    } else if (words == 1 && !strcmp(word[0], "QUIT")) {
        char restored[128];
        uw_client_command = 1;
        if (uw_restore(deadline, restored, sizeof(restored)))
            uw_reply(out, size, "OK BYE restore=failed (%s)", restored);
        else
            uw_reply(out, size, "OK BYE");
        uw.quit = 1;
    } else {
        uw_reply(out, size, "ERR rc=0x%x reason=bad_command", UW_NOT_ASKED);
    }
}

/* ---- the server ---------------------------------------------------------------- */

static int uw_wait(int fd, short events, long deadline)
{
    for (;;) {
        struct pollfd item = { .fd = fd, .events = events };
        const long left = deadline - uw_now();
        int got;
        if (left <= 0) return 0;
        got = poll(&item, 1, (int)left);
        if (got > 0) return 1;
        if (got < 0 && errno != EINTR) return 0;
    }
}

static void uw_serve(int fd)
{
    char line[128], out[512];
    size_t length = 0, done = 0;
    long deadline = uw_now() + UW_CLIENT_MS;
    char *end = NULL;
    int quiet;

    (void)fcntl(fd, F_SETFL, O_NONBLOCK);
#ifdef SO_NOSIGPIPE
    { const int on = 1; (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on)); }
#endif
    while (!end && length + 1 < sizeof(line)) {
        ssize_t got;
        if (!uw_wait(fd, POLLIN, deadline)) return;     /* silent, or a drip: not served */
        got = recv(fd, line + length, sizeof(line) - 1 - length, 0);
        if (got < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (got <= 0) return;
        length += (size_t)got;
        line[length] = 0;
        end = strchr(line, '\n');
    }
    if (end) {
        *end = 0;
        for (char *at = line; *at; at++)
            if (!isprint((unsigned char)*at)) *at = ' ';
        uw_command(line, out, sizeof(out) - 1);
    } else {
        snprintf(line, sizeof(line), "(too long)");
        uw_reply(out, sizeof(out) - 1, "ERR rc=0x%x reason=bad_command", UW_NOT_ASKED);
    }
    quiet = !strncasecmp(line, "PING", 4) || !strncasecmp(line, "STATUS", 6);
    if (!quiet || !strncmp(out, "ERR", 3)) uw_log("%s -> %s", line, out);
    length = strlen(out);
    out[length++] = '\n';
    deadline = uw_now() + UW_CLIENT_MS;
    while (done < length) {
        ssize_t sent;
        if (!uw_wait(fd, POLLOUT, deadline)) return;
#ifdef MSG_NOSIGNAL
        sent = send(fd, out + done, length - done, MSG_NOSIGNAL);
#else
        sent = send(fd, out + done, length - done, 0);
#endif
        if (sent < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (sent <= 0) return;
        done += (size_t)sent;
    }
    shutdown(fd, SHUT_WR);
}

static int uw_listen(void)
{
    struct sockaddr_in address;
    const int on = 1, fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(UW_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) || listen(fd, 8)) {
        const int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

/* Serves until QUIT: 0; 3 when the port can't be had at the start. A listener that stops
 * working (rest mode takes the network down) is made again. */
static int uw_server(const struct uw_backend *ops)
{
    int listener;

    uw.ops = ops;
    if ((listener = uw_listen()) < 0) {
        uw_log("can't listen on 127.0.0.1:%d: errno=%d", UW_PORT, errno);
        return 3;
    }
    uw_log("listening on 127.0.0.1:%d", UW_PORT);
    while (!uw.quit) {
        if (ops->tick && ops->tick_ms > 0) {
            struct pollfd pfd = { .fd = listener, .events = POLLIN };
            int pr = poll(&pfd, 1, ops->tick_ms);
            if (pr == 0) { ops->tick(); continue; }
            if (pr < 0) {
                if (errno == EINTR) continue;
                uw_log("poll failed: errno=%d, listening again", errno);
                close(listener);
                while ((listener = uw_listen()) < 0) uw_sleep(1000);
                continue;
            }
            if (!(pfd.revents & POLLIN)) { ops->tick(); continue; }
        }
        const int client = accept(listener, NULL, NULL);
        if (client >= 0) {
            uw_serve(client);
            close(client);
        } else if (errno != EINTR && errno != ECONNABORTED && errno != EAGAIN) {
            uw_log("accept failed: errno=%d, listening again", errno);
            close(listener);
            while ((listener = uw_listen()) < 0) uw_sleep(1000);
        }
        if (ops->tick && ops->tick_ms > 0) ops->tick();
    }
    close(listener);
    return 0;
}

#endif
