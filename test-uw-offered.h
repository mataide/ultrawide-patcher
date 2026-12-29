/* v3.12-v3.14 host tests: offered 21:9 check, atomic jt[1] hook on v_mode=1, firmware-native
 * recompute leaving owner=0xffffffff, fallback to VIDEO_ALL_ANY, self-owned release, stale-owner
 * v3.12 takeover, and legacy 0x42cac1 migration/unpatch. Included by test-uw-sites.c. */

static void previous_menu(void)
{
    core();
    put(CAVE_AT, CAVE_PREV, CAVE_LEN);
    put(LEGACY_1080I_AT, LEGACY_1080I_PATCHED, LEGACY_1080I_LEN);
}

static void v312_menu(void)
{
    core();
    put(CAVE_AT, CAVE_V312, CAVE_LEN);
    put(LEGACY_1080I_AT, LEGACY_1080I_PATCHED, LEGACY_1080I_LEN);
}

#ifdef UNPATCH
static void test_offered(void)
{
    expect_original();
    fresh(); previous_menu();
    CHECK(run() && WROTE(0x42cac1, 0x49b384, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted() && !unsafe);
    fresh(); v312_menu();
    CHECK(run() && WROTE(0x42cac1, 0x49b384, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted() && !unsafe);
    fresh(); core(); put(CAVE_AT, CAVE_PREV, CAVE_LEN);
    CHECK(run() && WROTE(0x49b384, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted());
    fresh(); core(); put(CAVE_AT, CAVE_V312, CAVE_LEN);
    CHECK(run() && WROTE(0x49b384, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted());
}
#else
static int test_calls, test_null_calls, test_allany_calls, test_refuse, test_null_noop;

static void test_active(uint32_t mode) { memset(av_mem + AVMGR_PACKED, 0, 8); av_mem[AVMGR_PACKED + 1] = (uint8_t)mode; set_av(AVMGR_PACKED + 4, 1); }
static int test_init_ok(void) { return 0; }
static int test_av_change(uint64_t dev, const void *audio, const void *video, uint64_t opt)
{
    (void)dev; (void)audio; (void)opt;
    test_calls++;
    if (test_refuse) return -1;
    if (!video) {
        test_null_calls++;
        /* Mimic SceSysAvControl 0x411070 -> 0x40bb90 -> 0x42c780 -> jt[1] when owner == -1. */
        if (test_null_noop) return 0;
        if (rd32(av_mem + AVMGR_OWNER) == 0xffffffffu &&
            rd32(av_mem + AVMGR_V_MODE) == V_MODE_1080I &&
            menu_hook_in_place() &&
            (av_mem[AVMGR_MON_ORIG + MON_CAP_392] & CAP_UW1440_60)) {
            test_active(UW_MODE_MENU_UW);
        }
        return 0;
    }
    const video_request *v = (const video_request *)video;
    if (!memcmp(v, &VIDEO_ALL_ANY, sizeof(VIDEO_ALL_ANY))) {
        test_allany_calls++;
        /* Mimic SceSysAvControl 0x40bb90 + 0x40c555..0x40c589: recompute + clear owner & request. */
        uint32_t cur_owner = rd32(av_mem + AVMGR_OWNER);
        if (cur_owner != 0xffffffffu && cur_owner != (uint32_t)getpid()) return (int)0x802a00ffu;
        set_av(AVMGR_OWNER, 0xffffffffu);
        set_av(AVMGR_REQ_COUNT, 0);
        set_av(AVMGR_REQ_SLOT0, 0xffffffffu);
        if (rd32(av_mem + AVMGR_V_MODE) == V_MODE_1080I &&
            menu_hook_in_place() &&
            (av_mem[AVMGR_MON_ORIG + MON_CAP_392] & CAP_UW1440_60)) {
            test_active(UW_MODE_MENU_UW);
        }
        return 0;
    }
    for (int i = 0; i < (int)(sizeof(uw_modes) / sizeof(uw_modes[0])); i++)
        if (uw_modes[i].res == v->resolution && uw_modes[i].ref == v->refresh && uw_modes[i].asp == v->aspect) {
            test_active((uint32_t)uw_modes[i].id);
            set_av(AVMGR_OWNER, (uint32_t)getpid());
            set_av(AVMGR_REQ_COUNT, 1);
            set_av(AVMGR_REQ_SLOT0, (uint32_t)getpid());
            return 0;
        }
    return -1;
}

static const struct uw_backend test_backend = {
    .init = test_init_ok, .change = backend_change, .active = backend_active, .log = backend_log,
    .diag = backend_diag, .patch_check = backend_patch_check, .patch = backend_patch,
    .menu_ultrawide = backend_menu_ultrawide,
};

static void test_reset(uint32_t vm, uint32_t active, uint8_t offered, uint8_t used)
{
    fresh(); all_five();
    set_av(AVMGR_V_MODE, vm);
    test_active(active);
    av_mem[AVMGR_MON_ORIG + MON_CAP_392] = offered;
    av_mem[AVMGR_MON_USED + MON_CAP_392] = used;
    fw = TESTED_FW;
    target_pid = PID;
    layout_ok = 1;
    menu_skipped = 0;
    av_change = test_av_change;
    memset(&uw, 0, sizeof(uw));
    uw.ops = &test_backend;
    uw.ipmi = 1;
    uw.prev = -1;
    uw.job.finished = 1;
    uw_boot_applied = uw_boot_fails = 0;
    uw_boot_next_ms = uw_hook_next_ms = 0;
    uw_boot_startup = 1;
    uw_caps_seen = uw_caps_seen_used = -2;
    uw_wait_logged = -1;
    uw_seen_vm = uw_seen_active = -2;
    uw_seen_owner = 0xfffffffeu;
    uw_foreign_owner_logged = 0xffffffffu;
    test_calls = test_null_calls = test_allany_calls = test_refuse = test_null_noop = 0;
}

static void test_offered(void)
{
    CHECK((logfile = tmpfile()) != NULL);

    /* 1. Startup on 1080i with offered=0x04, in_use=0x00, owner=0xffffffff:
     *    recomputes via video=NULL, switches to mode 81, owner STAYS 0xffffffff, uw.ultrawide stays 0! */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    CHECK(backend_menu_ultrawide() == 1);
    backend_tick();
    CHECK(test_calls == 1 && test_null_calls == 1 && test_allany_calls == 0);
    CHECK(backend_active() == 81 && rd32(av_mem + AVMGR_OWNER) == 0xffffffffu);
    CHECK(uw_boot_applied == 1 && uw.ultrawide == 0 && uw.prev == -1);
    backend_tick(); /* steady state: no second call */
    CHECK(test_calls == 1);

    /* 2. Leaving 1080i to any other resolution and returning to 1080i: owner stays 0xffffffff, no daemon call needed. */
    static const uint32_t others[] = { 0, 2, 4, 6, 19 };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        set_av(AVMGR_V_MODE, others[i]);
        test_active(8);
        backend_tick();
        CHECK(test_calls == 1 && rd32(av_mem + AVMGR_OWNER) == 0xffffffffu && !backend_menu_ultrawide());
    }
    set_av(AVMGR_V_MODE, V_MODE_1080I);
    test_active(81); /* jt[1] hook already chose mode 81 natively */
    backend_tick();
    CHECK(test_calls == 1 && rd32(av_mem + AVMGR_OWNER) == 0xffffffffu);

    /* 3. Fallback: if video=NULL returns 0 without changing active, retries once with VIDEO_ALL_ANY (owner still -1). */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    test_null_noop = 1;
    backend_tick();
    CHECK(test_null_calls == 1 && test_allany_calls == 1 && test_calls == 2);
    CHECK(backend_active() == 81 && rd32(av_mem + AVMGR_OWNER) == 0xffffffffu && uw_boot_applied == 1);

    /* 4. Self-owned release: if our own pid holds ownership on v_mode=1, releases via VIDEO_ALL_ANY -> owner=-1. */
    test_reset(V_MODE_1080I, 81, 0x04, 0x04);
    set_av(AVMGR_OWNER, (uint32_t)getpid());
    set_av(AVMGR_REQ_COUNT, 1);
    set_av(AVMGR_REQ_SLOT0, (uint32_t)getpid());
    backend_tick();
    CHECK(test_allany_calls == 1 && test_null_calls == 0);
    CHECK(backend_active() == 81 && rd32(av_mem + AVMGR_OWNER) == 0xffffffffu && rd32(av_mem + AVMGR_REQ_COUNT) == 0);

    /* 5. Takeover from running v3.12 (stale dead owner pid=0x5d): logs once, does NOT call av_change or poke AvManager. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    set_av(AVMGR_OWNER, 0x5du);
    set_av(AVMGR_REQ_COUNT, 1);
    set_av(AVMGR_REQ_SLOT0, 0x5du);
    backend_tick();
    backend_tick();
    CHECK(test_calls == 0 && rd32(av_mem + AVMGR_OWNER) == 0x5du);

    /* 6. Live foreign owner pid (another running app): does NOT call av_change. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    extra_alive_pid = 0x62;
    set_av(AVMGR_OWNER, 0x62u);
    backend_tick();
    CHECK(test_calls == 0 && rd32(av_mem + AVMGR_OWNER) == 0x62u);
    extra_alive_pid = -1;

    /* 7. Offered bit clear (even if in_use has it): never touches 1080i. */
    test_reset(V_MODE_1080I, 4, 0x00, 0x04);
    CHECK(backend_menu_ultrawide() == 0);
    backend_tick();
    CHECK(test_calls == 0 && backend_active() == 4);

    /* 8. Refused recompute backs off and retries; reconnects if ipmi was 0. */
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    uw.ipmi = 0;
    backend_tick();
    CHECK(test_calls == 1 && backend_active() == 81 && rd32(av_mem + AVMGR_OWNER) == 0xffffffffu);
    test_reset(V_MODE_1080I, 4, 0x04, 0x00);
    test_refuse = 1;
    backend_tick();
    CHECK(test_calls == 1 && backend_active() == 4 && !uw_boot_applied && uw_boot_fails == 1);
    backend_tick();
    CHECK(test_calls == 1);
    test_refuse = 0; uw_boot_next_ms = 0;
    backend_tick();
    CHECK(test_calls == 2 && backend_active() == 81 && rd32(av_mem + AVMGR_OWNER) == 0xffffffffu);

    /* 9. Live upgrade from legacy v3.6-v3.12 0x42cac1 hook (both CAVE_V312 and CAVE_PREV). */
    expect_patched();
    fresh(); v312_menu(); set_av(AVMGR_V_MODE, 4);
    CHECK(run() && WROTE(0x42cac1, 0x49b384, 0x4d41b8) && as_wanted() && menu_hook_in_place() && !unsafe);
    fresh(); previous_menu(); set_av(AVMGR_V_MODE, 4);
    CHECK(run() && WROTE(0x42cac1, 0x49b384, 0x4d41b8) && as_wanted() && menu_hook_in_place() && !unsafe);
    /* When legacy 0x42cac1 is live on v_mode=1, migration defers safely until Settings leaves 1080i. */
    fresh(); v312_menu(); set_av(AVMGR_V_MODE, V_MODE_1080I);
    CHECK(run() && untouched() && menu_skipped && !menu_hook_in_place() && !unsafe);
    set_av(AVMGR_V_MODE, V_MODE_1440P);
    uw_hook_next_ms = 0;
    backend_tick();
    CHECK(!menu_skipped && menu_hook_in_place() && as_wanted() && !unsafe);

    av_change = NULL;
    uw.ops = &test_backend;
    fclose(logfile); logfile = NULL;
    fresh();
}
#endif
