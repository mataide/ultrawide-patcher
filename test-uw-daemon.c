/* SPDX-License-Identifier: MIT */
/* test-uw-daemon.c -- uw_daemon.h against uw_hdmi_client.h on a PC, with a pretend console.
 * Built and run by build-uw-patcher.sh. */
#define UW_PORT 19440
#define UW_HDMI_PORT 19440
#define UW_CALL_MS 600
#define UW_CLIENT_MS 300
#include "uw_daemon.h"
#include "uw_hdmi_client.h"

static int checks, failed;
#define CHECK(what) do { checks++; if (!(what)) { failed++; \
    printf("line %d: %s   [%s]\n", __LINE__, #what, uw_hdmi_last()->line); } } while (0)

/* The console: what it sends, what it takes, how long it needs. */
static _Atomic int sends = 47, patched, patchable = 1, init_rc, slow_ms, drops = -1, refuses = -1, changes, last_asked, overlap, inside;
static int fake_check(void) { if (inside) overlap = 1; return patched; }
static int fake_patch(void) { if (patchable) patched = 1; return patched; }
static int fake_init(void) { return init_rc; }
static int fake_active(void) { if (inside) overlap = 1; return sends; }
static int fake_change(const struct uw_mode *mode)
{
    if (inside) overlap = 1;
    inside = 1;
    changes++;
    last_asked = mode->id;
    if (slow_ms) uw_sleep(slow_ms);
    inside = 0;
    if (mode->id == refuses) return (int)0x802a000b;
    if (mode->id != drops) sends = mode->id;
    else sends = 8;
    return 0;
}
/* v3.4: Settings on 1440p with the menu hook in place. */
static _Atomic int menu_uw;
static int fake_menu_ultrawide(void) { return menu_uw; }
static char logged[65536];
static void fake_log(const char *line) { strncat(logged, line, sizeof(logged) - strlen(logged) - 2); strcat(logged, "\n"); }
static const struct uw_backend fake = { fake_patch, fake_check, fake_init, fake_change, fake_active, fake_log, NULL, NULL,
                                        fake_menu_ultrawide, NULL, 0 };
static _Atomic int server_result = -1;
static void *serve(void *unused) { (void)unused; server_result = uw_server(&fake); return NULL; }

static int raw_connect(void)
{
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(UW_PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    return connect(fd, (struct sockaddr *)&to, sizeof(to)) ? -1 : fd;
}

int main(void)
{
    pthread_t thread;
    const uw_hdmi_reply *last = uw_hdmi_last();
    long begun;
    int fd;

    begun = uw_now();
    CHECK(uw_hdmi_ping() == UW_HDMI_E_UNREACHABLE && last->error == ECONNREFUSED);
    CHECK(uw_now() - begun < 100);

    pthread_create(&thread, NULL, serve, NULL);
    for (int i = 0; i < 100 && uw_hdmi_ping(); i++) uw_sleep(10);
    CHECK(!strcmp(last->line, "OK PONG proto=1 patch=0 ipmi=0") && last->proto == 1);
    CHECK(!uw_hdmi_status() && !strcmp(last->line, "OK proto=1 patch=0 ipmi=0 mode=47 prev=-1 w=3840 h=2160 hz=59.94"));
    CHECK(!uw_hdmi_request("modes\r\n", 1000) &&
          !strcmp(last->line, "OK 80:2560x1080@59.94 83:2560x1080@119.88 81:3440x1440@59.94 84:3440x1440@119.88 "
                              "82:5120x2160@59.94 85:5120x2160@119.88 86:3840x1080@59.94 89:3840x1080@119.88 "
                              "87:5120x1440@59.94 90:5120x1440@119.88 88:7680x2160@59.94"));

    /* Without the patch nothing is asked; with it, the service is connected to on the way. */
    patchable = 0;
    CHECK(uw_hdmi_set(3440, 1440, 59.94) == UW_HDMI_E_REFUSED && !strcmp(last->reason, "patch_not_applied") && !changes);
    patchable = 1;
    init_rc = 5;
    CHECK(uw_hdmi_set(3440, 1440, 59.94) == UW_HDMI_E_REFUSED && !strcmp(last->reason, "ipmi_not_ready") && !changes);
    init_rc = 0;

    /* There and back, to the mode from before. */
    CHECK(!uw_hdmi_set(3440, 1440, 59.94) && !strcmp(last->line, "OK mode=81 w=3440 h=1440 hz=59.94 rc=0x0 active=81"));
    CHECK(sends == 81 && last->mode == 81 && last->hz100 == 5994 && last->rc == 0);
    CHECK(!uw_hdmi_status() && last->mode == 81 && last->prev == 47 && last->patch == 1 && last->ipmi == 1);
    CHECK(!uw_hdmi_set(2560, 1080, 120) && sends == 83 && uw.prev == 47);
    CHECK(!uw_hdmi_restore() && !strcmp(last->line, "OK mode=47 rc=0x0") && sends == 47);
    changes = 0;
    CHECK(!uw_hdmi_restore() && !changes);

    /* Every mode, by its number and by its size. */
    for (int i = 0; i <= UW_ULTRAWIDE_COUNT; i++) {
        CHECK(!uw_hdmi_set_mode(uw_modes[i].id) && sends == uw_modes[i].id && last->w == uw_modes[i].w);
        CHECK(!uw_hdmi_set(uw_modes[i].w, uw_modes[i].h, uw_modes[i].hz100 / 100.0) && last->mode == uw_modes[i].id);
        CHECK(!uw_hdmi_set(uw_modes[i].w, uw_modes[i].h, uw_modes[i].hz100 > 6000 ? 120 : 60) && last->mode == uw_modes[i].id);
    }
    CHECK(sends == 8 && !uw.ultrawide && uw.prev == -1);

    /* Refused, and accepted but not sent: 16:9 stays, and the request is withdrawn. */
    sends = 47;
    refuses = 84;
    CHECK(uw_hdmi_set(3440, 1440, 119.88) == UW_HDMI_E_REFUSED && last->rc == 0x802a000b && last->active == 47);
    CHECK(!strcmp(last->reason, "console_refused") && uw.prev == -1);
    CHECK(!uw_hdmi_set(3440, 1440, 59.94) && uw_hdmi_set(3440, 1440, 119.88) && sends == 81 && uw.ultrawide);
    CHECK(!uw_hdmi_restore() && sends == 47);
    drops = 81;
    CHECK(uw_hdmi_set(3440, 1440, 59.94) == UW_HDMI_E_REFUSED && !strcmp(last->line, "ERR rc=0x0 reason=not_applied active=8"));
    CHECK(last_asked == 47 && sends == 47 && !uw.ultrawide && uw.prev == -1);
    drops = -1;

    /* The mode from before is refused at the end: 1920x1080 then. */
    CHECK(!uw_hdmi_set_mode(81));
    refuses = 47;
    CHECK(!uw_hdmi_restore() && last->mode == 8 && sends == 8);
    refuses = -1;

    /* Too slow: a timeout, busy meanwhile, undone when it ends, and none of it beside another call. */
    sends = 47;
    slow_ms = 900;
    CHECK(uw_hdmi_set_mode(81) == UW_HDMI_E_REFUSED && !strcmp(last->reason, "timeout"));
    CHECK(!uw_hdmi_ping());
    CHECK(uw_hdmi_set_mode(83) == UW_HDMI_E_REFUSED && !strcmp(last->reason, "busy"));
    slow_ms = 0;
    uw_sleep(1200);
    CHECK(sends == 47 && !uw_hdmi_status() && last->mode == 47 && last->prev == -1);
    CHECK(strstr(logged, "and was undone") != NULL && !overlap);

    /* What is not a command, and clients that hang. */
    CHECK(uw_hdmi_request("HELLO\n", 1000) == UW_HDMI_E_REFUSED && !strcmp(last->line, "ERR rc=0xffffffff reason=bad_command"));
    CHECK(uw_hdmi_request("SET 3840 1600 60\n", 1000) == UW_HDMI_E_REFUSED && !strcmp(last->reason, "unsupported_mode"));
    CHECK(uw_hdmi_request("SET 3440 1440 75\n", 1000) && uw_hdmi_request("SET 3440 1440\n", 1000));
    CHECK(uw_hdmi_request("SET 3440 1440 60 1\n", 1000) && uw_hdmi_request("SET_MODE 47\n", 1000) && sends == 47);
    CHECK(uw_hdmi_request("\n", 1000) == UW_HDMI_E_REFUSED && uw_hdmi_request("GET / HTTP/1.1\r\n\r\n", 1000));
    fd = raw_connect();
    { char junk[400]; memset(junk, 'A', sizeof(junk)); CHECK(send(fd, junk, sizeof(junk), MSG_NOSIGNAL) > 0); }
    CHECK(!uw_hdmi_ping());
    close(fd);
    fd = raw_connect();
    CHECK(send(fd, "PI", 2, 0) == 2);
    begun = uw_now();
    CHECK(!uw_hdmi_ping() && uw_now() - begun < 1000);
    close(fd);
    CHECK(!uw_hdmi_ping());

    /* A second server has no port. */
    CHECK(uw_listen() < 0 && errno == EADDRINUSE);

    /* v3.4: Settings on 1440p sends mode 81 by itself; RESTORE goes back to it. */
    refuses = -1;
    menu_uw = 1;
    sends = 81;
    CHECK(!uw_hdmi_set(3440, 1440, 59.94) && uw.prev == 81 && sends == 81);
    CHECK(strstr(logged, "saved mode 81 to restore (active=81)") != NULL);
    changes = 0;
    CHECK(!uw_hdmi_restore() && !strcmp(last->line, "OK mode=81 rc=0x0") && sends == 81 && !changes);
    CHECK(!uw.ultrawide && uw.prev == -1);

    /* Another ultrawide mode in between: RESTORE asks for mode 81 again. */
    CHECK(!uw_hdmi_set(2560, 1080, 59.94) && uw.prev == 81 && sends == 80);
    CHECK(!uw_hdmi_set(3440, 1440, 59.94) && uw.prev == 81 && sends == 81);   /* a second SET keeps it */
    CHECK(!uw_hdmi_set(2560, 1080, 59.94) && uw.prev == 81 && sends == 80);
    changes = 0;
    CHECK(!uw_hdmi_restore() && !strcmp(last->line, "OK mode=81 rc=0x0") && sends == 81 && changes == 1 && last_asked == 81);

    /* 2560x1080 refused by the monitor: still on 81, and RESTORE leaves it. */
    refuses = 80;
    CHECK(uw_hdmi_set(2560, 1080, 59.94) == UW_HDMI_E_REFUSED && sends == 81);
    refuses = -1;
    changes = 0;
    CHECK(!uw_hdmi_restore() && sends == 81 && !changes);

    /* Settings on 2160p: unchanged from v3.3. */
    menu_uw = 0;
    sends = 47;
    CHECK(!uw_hdmi_set(3440, 1440, 59.94) && uw.prev == 47 && sends == 81);
    CHECK(!uw_hdmi_restore() && !strcmp(last->line, "OK mode=47 rc=0x0") && sends == 47);

    /* Settings on 2160p, mode 81 left over by a crashed program: 1920x1080, as before. */
    sends = 81;
    CHECK(!uw_hdmi_set(3440, 1440, 59.94) && uw.prev == 8);
    CHECK(!uw_hdmi_restore() && sends == 8);

    /* Settings on 1440p, but mode 80 left over (not what the menu sends): 1920x1080. */
    menu_uw = 1;
    sends = 80;
    CHECK(!uw_hdmi_set(3440, 1440, 59.94) && uw.prev == 8);
    CHECK(!uw_hdmi_restore() && sends == 8);

    /* Saved 81, then Settings moved away from 1440p before RESTORE: not back to 81. */
    sends = 81;
    CHECK(!uw_hdmi_set(2560, 1080, 59.94) && uw.prev == 81 && sends == 80);
    menu_uw = 0;
    CHECK(!uw_hdmi_restore() && sends == 8);

    /* RESTORE with nothing saved while Settings 1440p shows mode 81: left alone. */
    menu_uw = 1;
    sends = 81;
    uw.ultrawide = 0;
    uw.prev = -1;
    changes = 0;
    CHECK(!uw_hdmi_restore() && !strcmp(last->line, "OK mode=81 rc=0x0") && sends == 81 && !changes);
    menu_uw = 0;
    CHECK(!uw_hdmi_restore() && sends == 8);    /* without the menu, the old fallback */

    /* QUIT goes back to mode 81 as well. */
    menu_uw = 1;
    sends = 81;
    CHECK(!uw_hdmi_set(2560, 1080, 59.94) && sends == 80 && uw.prev == 81);
    CHECK(!uw_hdmi_request("QUIT\n", 2000) && !strcmp(last->line, "OK BYE") && sends == 81);
    pthread_join(thread, NULL);
    CHECK(server_result == 0 && uw_hdmi_ping() == UW_HDMI_E_UNREACHABLE);

    /* A server that takes the connection and never answers. */
    fd = uw_listen();
    begun = uw_now();
    CHECK(uw_hdmi_request("PING\n", 300) == UW_HDMI_E_TIMEOUT && uw_now() - begun < 600);
    close(fd);


    printf("test-uw-daemon: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
