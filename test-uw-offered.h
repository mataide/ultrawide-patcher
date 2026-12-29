/* v3.12: the 21:9 decision follows the offered monitor block, and upgrades from v3.6-v3.11 work. */
static void previous_menu(void) { core(); put(CAVE_AT, CAVE_PREV, CAVE_LEN); put(HOOK_AT, HOOK_PATCHED, HOOK_LEN); }

#ifdef UNPATCH
static void test_offered(void)
{
    expect_original();
    for (int v = 0; v < 2; v++) {
        fresh(); previous_menu(); set_av(AVMGR_V_MODE, v ? V_MODE_1080I : 4);
        CHECK(run() && WROTE(HOOK_AT, CAVE_AT, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted());
    }
    fresh(); core(); put(CAVE_AT, CAVE_PREV, CAVE_LEN);
    CHECK(run() && WROTE(CAVE_AT, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted());
}
#else
static int test_calls, test_refuse;
static video_request test_request;
static uint64_t test_device;

static void test_active(uint8_t mode)
{
    memset(av_mem + AVMGR_PACKED, 0, 8);
    av_mem[AVMGR_PACKED + 1] = mode;
    set_av(AVMGR_PACKED + 4, 1);
}
static int test_change(uint64_t device, const void *audio, const void *video, uint64_t options)
{
    const video_request *v = video;
    (void)audio; (void)options;
    test_calls++;
    test_device = device;
    test_request = *v;
    if (test_refuse) return (int)0x802a000b;
    set_av(0x8348, (uint32_t)getpid());
    if (v->resolution == 0x11 && v->refresh == 3) test_active(81);
    else if (v->resolution == 0x0b) test_active(8);
    else if (v->resolution == 0x09) test_active(2);
    else if (v->resolution == 0x0f) test_active(67);
    else if (v->resolution == 0x0a) test_active(4);
    else test_active(47);
    return 0;
}
static int test_init(void) { return 0; }
static void test_log(const char *line) { say("%s", line); }
static const struct uw_backend test_backend = {
    .patch = backend_patch, .patch_check = backend_patch_check, .init = test_init,
    .change = backend_change, .active = backend_active, .log = test_log,
    .diag = backend_diag, .status_extra = backend_status_extra,
    .menu_ultrawide = backend_menu_ultrawide, .tick = backend_tick, .tick_ms = 500,
};

static void test_caps(uint8_t offered, uint8_t used)
{
    av_mem[0x3720 + 0x392] = offered;
    av_mem[0x3b20 + 0x392] = used;
}
static void test_reset(uint32_t vm, uint8_t active, uint8_t offered, uint8_t used)
{
    fresh();
    set_av(AVMGR_V_MODE, vm);
    test_active(active);
    test_caps(offered, used);
    test_calls = test_refuse = 0;
    memset(&test_request, 0, sizeof(test_request));
    test_device = 0;
    uw_boot_applied = uw_boot_fails = 0;
    uw_boot_next_ms = uw_hook_next_ms = 0;
    uw_boot_startup = 1;
    uw_caps_seen = uw_caps_seen_used = -2;
    uw_wait_logged = -1;
    if (logfile) fclose(logfile);
    logfile = tmpfile();
    CHECK(logfile != NULL);
    CHECK(run());
    av_change = test_change;
    CHECK(uw.job.finished);
    uw.ops = &test_backend;
    uw.ipmi = 1; uw.ultrawide = 0; uw.prev = -1; uw.quit = 0;
}
static char test_logged[32768];
static const char *test_log_text(void)
{
    fflush(logfile);
    fseek(logfile, 0, SEEK_SET);
    size_t n = fread(test_logged, 1, sizeof(test_logged) - 1, logfile);
    test_logged[n] = 0;
    fseek(logfile, 0, SEEK_END);
    return test_logged;
}
static int test_count(const char *hay, const char *needle)
{
    int n = 0;
    for (const char *at = hay; (at = strstr(at, needle)); at += strlen(needle)) n++;
    return n;
}

static void test_offered(void)
{
    const uint8_t *c = CAVE_PATCHED;
    int32_t disp;
    memcpy(&disp, c + 2, sizeof(disp));
    CHECK(c[0] == 0xf6 && c[1] == 0x86 && c[6] == 4 && c[7] == 0x75);
    CHECK((long)0x3b20 + disp == 0x3720 + 0x392);
    CHECK(!memcmp(c + 7, CAVE_PREV + 7, CAVE_LEN - 7));

    /* Every combination: only offered bit 2 decides. */
    for (int hooked = 0; hooked < 2; hooked++)
        for (unsigned o = 0; o < 256; o += 1) {
            if (o != 0 && o != 1 && o != 2 && o != 4 && o != 8 && o != 0x84 && o != 0xfb && o != 0xff) continue;
            for (unsigned u = 0; u < 2; u++) {
                fresh(); if (hooked) all_five();
                fw = TESTED_FW; find_target();
                set_av(AVMGR_V_MODE, V_MODE_1080I);
                test_caps((uint8_t)o, u ? 4 : 0);
                CHECK(monitor_offers_219() == ((o & 4) != 0));
                CHECK(backend_menu_ultrawide() == ((o & 4) != 0));
            }
        }

    /* The console case: Settings on 1080i, Dell offers 21:9, in-use copy cleared. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    CHECK(menu_skipped && !menu_hook_in_place());
    write_count = 0;
    backend_tick();
    CHECK(test_calls == 1 && test_device == HDMI_PRIMARY);
    CHECK(test_request.resolution == 0x11 && test_request.refresh == 3 && test_request.aspect == 3);
    CHECK(backend_active() == 81 && uw.prev == 81 && uw_boot_applied);
    CHECK(strstr(test_log_text(), "startup: Settings is on 1080i -> applying mode 81"));
    CHECK(strstr(test_log_text(), "offered+0x392=0x04 in_use+0x392=0x00"));
    CHECK(strstr(test_log_text(), "after SET mode 81: output is mode 81"));
    backend_tick(); backend_tick();
    CHECK(test_calls == 1 && menu_skipped && !menu_hook_in_place() && write_count == 0);

    /* The user leaves 1080i: no mode is forced back, and the deferred hook is installed. */
    set_av(AVMGR_V_MODE, V_MODE_1440P);
    test_active(67);
    test_caps(0x04, 0x04);
    firmware = 0x12000000; /* a failed preflight keeps the hook pending */
    backend_tick();
    firmware = TESTED_FW;
    CHECK(menu_skipped && test_calls == 1);
    uw_hook_next_ms = 0;
    fw = TESTED_FW;
    write_count = 0;
    backend_tick();
    CHECK(!menu_skipped && menu_hook_in_place() && !unsafe);
    CHECK(test_calls == 1 && backend_active() == 67);

    /* Back to 1080i with the hook installed: the same offered check applies. */
    uw.ipmi = 1;
    set_av(AVMGR_V_MODE, V_MODE_1080I);
    test_active(4);
    test_caps(0x04, 0x00);
    backend_tick();
    CHECK(test_calls == 2 && backend_active() == 81);

    /* Only the in-use bit set must not enable ultrawide. */
    test_reset(V_MODE_1080I, 4, 0x00, 0x04);
    backend_tick(); backend_tick();
    CHECK(test_calls == 0 && backend_active() == 4);
    CHECK(test_count(test_log_text(), "but the monitor does not offer 21:9") == 1);
    CHECK(strstr(test_log_text(), "offered+0x392=0x00 in_use+0x392=0x04"));
    /* The monitor appears later. */
    test_caps(0x04, 0x00);
    backend_tick();
    CHECK(test_calls == 1 && backend_active() == 81);

    /* Unreadable offered block: don't ask. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x04);
    test_fail_read = AVMGR_VA + 0x3720 + 0x392;
    backend_tick();
    CHECK(test_calls == 0 && monitor_offers_219() == -1 && !backend_menu_ultrawide());
    CHECK(strstr(test_log_text(), "offered+0x392=unreadable in_use+0x392=0x04"));
    test_fail_read = 0;

    /* Unreadable in-use block is only diagnostic. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    test_fail_read = AVMGR_VA + 0x3b20 + 0x392;
    CHECK(monitor_offers_219() == 1);
    { int used; CHECK(monitor_caps(&used) == 4 && used == -1); }
    backend_tick();
    CHECK(test_calls == 1 && backend_active() == 81);
    CHECK(strstr(test_log_text(), "offered+0x392=0x04 in_use+0x392=unreadable"));
    test_fail_read = 0;

    /* A refused SET is retried after the backoff, never immediately. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    uw.ipmi = 0;
    backend_tick(); /* also reconnects if the first connection failed */
    CHECK(test_calls == 1 && backend_active() == 81);
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    test_refuse = 1;
    backend_tick();
    CHECK(test_calls == 1 && backend_active() == 4 && !uw_boot_applied && uw_boot_fails == 1);
    backend_tick();
    CHECK(test_calls == 1);
    test_refuse = 0; uw_boot_next_ms = 0;
    backend_tick();
    CHECK(test_calls == 2 && backend_active() == 81);

    /* Other Settings choices are never switched to ultrawide. */
    static const uint32_t others[] = { 0, 2, 4, 6, 19 };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        test_reset(others[i], 8, 0x04, 0x00);
        backend_tick();
        CHECK(test_calls == 0 && backend_active() == 8 && !backend_menu_ultrawide());
    }

    /* Upgrade from the v3.6-v3.11 cave. */
    expect_patched();
    fresh(); previous_menu(); set_av(AVMGR_V_MODE, 4);
    CHECK(run() && WROTE(CAVE_AT) && as_wanted() && menu_hook_in_place());
    fresh(); previous_menu(); set_av(AVMGR_V_MODE, V_MODE_1080I);
    CHECK(run() && untouched() && menu_skipped && !menu_hook_in_place());
    test_active(81);
    backend_tick();
    CHECK(menu_skipped && !memcmp(real(CAVE_AT, CAVE_LEN), CAVE_PREV, CAVE_LEN));
    set_av(AVMGR_V_MODE, V_MODE_1440P);
    uw_hook_next_ms = 0;
    backend_tick();
    CHECK(!menu_skipped && menu_hook_in_place() && as_wanted());
    fresh(); previous_menu(); set_av(AVMGR_V_MODE, 4);
    bad_write_at = CAVE_AT; bad_write_once = 1;
    CHECK(!run() && !memcmp(real(CAVE_AT, CAVE_LEN), CAVE_PREV, CAVE_LEN));
    CHECK(!memcmp(real(HOOK_AT, HOOK_LEN), HOOK_PATCHED, HOOK_LEN));


    /* v3.13: leaving 1080i applies the chosen resolution and releases this daemon's owner. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    backend_tick();
    CHECK(test_calls == 1 && backend_active() == 81 && uw_boot_holds);
    CHECK(rd32(av_mem + 0x8348) == (uint32_t)getpid());
    set_av(AVMGR_V_MODE, 2);
    test_calls = 0;
    backend_tick();
    CHECK(menu_hook_in_place());
    CHECK(test_calls == 1 && test_request.resolution == 0x09 && backend_active() == 2);
    CHECK(rd32(av_mem + 0x8348) == 0xffffffffu && !uw_boot_holds);
    CHECK(strstr(test_log_text(), "handed output back to Settings"));
    CHECK(strstr(test_log_text(), "released owner"));

    /* Returning to 1080i with the hook in place does not SET again. */
    set_av(AVMGR_V_MODE, V_MODE_1080I);
    test_active(81);
    set_av(0x8348, 0xffffffffu);
    test_calls = 0;
    backend_tick();
    CHECK(test_calls == 0 && backend_active() == 81 && rd32(av_mem + 0x8348) == 0xffffffffu);

    /* 1440p */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    backend_tick();
    set_av(AVMGR_V_MODE, V_MODE_1440P);
    backend_tick();
    CHECK(backend_active() == 67 && rd32(av_mem + 0x8348) == 0xffffffffu && menu_hook_in_place());

    /* A client SET is not handed back when Settings later leaves 1080i. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    backend_tick();
    CHECK(uw_boot_holds);
    uw_client_command = 1;
    set_av(AVMGR_V_MODE, 2);
    test_calls = 0;
    backend_tick();
    CHECK(!uw_boot_holds && test_calls == 0 && backend_active() == 81);
    CHECK(rd32(av_mem + 0x8348) == (uint32_t)getpid());

    /* Another live owner is left alone. The test process is alive and is not our recorded owner
     * only if we store a different live pid. pid 1 is alive. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    backend_tick();
    set_av(0x8348, 1);
    set_av(AVMGR_V_MODE, 2);
    test_calls = 0;
    backend_tick();
    CHECK(test_calls == 0 && rd32(av_mem + 0x8348) == 1 && !uw_boot_holds);


    /* Dead previous owner, Settings already left 1080i, output still mode 81. */
    test_reset(2, 81, 0x04, 0x04);
    set_av(0x8348, 999);
    test_calls = 0;
    backend_tick();
    CHECK(test_calls == 1 && backend_active() == 2);
    CHECK(rd32(av_mem + 0x8348) == 0xffffffffu && !uw_boot_holds);

    /* Dead previous owner while Settings is still 1080i: keep mode 81, hand back later. */
    test_reset(V_MODE_1080I, 81, 0x04, 0x04);
    set_av(0x8348, 999);
    test_calls = 0;
    backend_tick();
    CHECK(test_calls == 0 && backend_active() == 81 && uw_boot_holds);
    CHECK(rd32(av_mem + 0x8348) == 999);
    set_av(AVMGR_V_MODE, 0);
    backend_tick();
    CHECK(backend_active() == 8 && rd32(av_mem + 0x8348) == 0xffffffffu);

    /* Dead owner that is not holding mode 81 is cleared. */
    test_reset(0, 8, 0x04, 0x04);
    set_av(0x8348, 999);
    backend_tick();
    CHECK(rd32(av_mem + 0x8348) == 0xffffffffu);

    av_change = NULL;
    uw.ops = &test_backend;
    fclose(logfile); logfile = NULL;
    fresh();
}
#endif
