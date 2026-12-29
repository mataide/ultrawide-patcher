/* test-uw-sites.c -- the five-site logic of uw-patcher.c on a PC, against a pretend SceSysAvControl
 * that holds the real bytes from the memory dump. Built twice by build-uw-patcher.sh: as it is,
 * and with -DUNPATCH. */
#define _GNU_SOURCE
#define UW_PORT 19441
#define UW_HDMI_PORT 19441
#define main uw_main
#include "uw-patcher.c"
#undef main
#include "test-uw-sites-text.h"

static int checks, failed;
#define CHECK(what) do { checks++; if (!(what)) { failed++; printf("line %d: %s\n", __LINE__, #what); } } while (0)

/* ---- the pretend console ---- */
#define PID 77
#define AV_SIZE 0x9000ul
static uint8_t text_mem[0xa4000], before[0xa4000], av_mem[AV_SIZE];
static uint32_t firmware = TESTED_FW;
static int process_there = 1, av_there = 1;
static unsigned long map_end = TEXT_MAP_END;
static unsigned long writes[64];
static int write_count, unsafe;
static unsigned long bad_write_at;      /* a write here fails half way */
static int bad_write_says_ok;           /* and reports success all the same */
static unsigned long bad_write_once;
static int v_mode_after_cave = -1;
static unsigned long test_fail_read;
static char told[4096];

const off_t KERNEL_OFFSET_PROC_P_VMSPACE = 0x200;
unsigned long KERNEL_OFFSET_VMSPACE_P_ROOT = 0x1d0;

static uint8_t *real(unsigned long at, size_t len)
{
    if (at >= TEXT_MAP_START && at + len <= TEXT_MAP_END) return text_mem + (at - TEXT_MAP_START);
    if (av_there && at >= AVMGR_VA && at + len <= AVMGR_VA + AV_SIZE) return av_mem + (at - AVMGR_VA);
    return NULL;
}
static void set_av(unsigned long at, uint32_t value) { memcpy(av_mem + at, &value, 4); }
/* What must hold at every moment: a hook that jumps has its whole cave. */
static void look_safe(void)
{
    if (!memcmp(real(HOOK_AT, HOOK_LEN), HOOK_PATCHED, 5) && memcmp(real(CAVE_AT, CAVE_LEN), CAVE_PATCHED, CAVE_LEN) &&
        memcmp(real(CAVE_AT, CAVE_LEN), CAVE_PREV, CAVE_LEN)) unsafe++;
}
uint32_t kernel_get_fw_version(void) { return firmware; }
/* v3.10: uw_kmem.h wraps these too; uw-patcher never calls them, the stubs only satisfy the link. */
int32_t kernel_copyin(const void *from, intptr_t to, size_t len) { (void)from; (void)to; (void)len; return -1; }
int kernel_proc_copyout(pid_t pid, intptr_t from, void *to, size_t len) { (void)pid; (void)from; (void)to; (void)len; return -1; }
intptr_t kernel_get_proc(pid_t pid) { return pid == PID ? 0x10000 : 0; }
int kernel_copyout(intptr_t from, void *to, size_t len)
{
    unsigned long value = 0;
    switch (from) {
    case 0x10200: value = 0x20000; break;           /* proc -> vmspace */
    case 0x201d0: value = 0x30000; break;           /* vmspace -> root entry */
    case 0x30010: value = 0; break;                 /* left */
    case 0x30020: value = TEXT_MAP_START; break;
    case 0x30028: value = map_end; break;
    case 0x30064: value = 4; break;
    case 0x30065: value = 0; break;
    default: return -1;
    }
    memcpy(to, &value, len);
    return 0;
}
int kernel_proc_copyin(pid_t pid, const void *from, intptr_t to, size_t len)
{
    uint8_t *at = real((unsigned long)to, len);
    if (pid != PID || !at || (unsigned long)to < TEXT_MAP_START) return -1;
    if (write_count < 64) writes[write_count++] = (unsigned long)to;
    if (bad_write_at == (unsigned long)to) {
        memcpy(at, from, len / 2);
        if (bad_write_once) bad_write_at = 0;
        return bad_write_says_ok ? 0 : -1;
    }
    memcpy(at, from, len);
    look_safe();
    if (to == (intptr_t)CAVE_AT && v_mode_after_cave >= 0) set_av(AVMGR_V_MODE, (uint32_t)v_mode_after_cave);
    return 0;
}
int kernel_get_vmem_protection(pid_t pid, intptr_t at, size_t len) { (void)pid; (void)at; (void)len; return 4; }
int kernel_mprotect(pid_t pid, intptr_t at, size_t len, int prot) { (void)pid; (void)at; (void)len; (void)prot; return -1; }
intptr_t kernel_dynlib_dlsym(pid_t pid, uint32_t handle, const char *name) { (void)pid; (void)handle; (void)name; return 0; }
int mdbg_copyout(pid_t pid, intptr_t from, void *to, size_t len)
{
    if (test_fail_read && (unsigned long)from <= test_fail_read && test_fail_read < (unsigned long)from + len) return -1;
    const uint8_t *at = real((unsigned long)from, len);
    if (pid != PID || !at) return -1;
    memcpy(to, at, len);
    return 0;
}
int mdbg_copyin(pid_t pid, const void *from, intptr_t to, size_t len) { (void)pid; (void)from; (void)to; (void)len; return -1; }
int sysctl(const int *name, unsigned count, void *out, size_t *size, const void *in, size_t in_size)
{
    const struct kinfo_proc one = { sizeof(one), PID, TARGET };
    const struct kinfo_proc live = { sizeof(live), 1, "init" };
    (void)name; (void)count; (void)in; (void)in_size;
    if (!out) { *size = 8 * sizeof(one); return 0; }
    memset(out, 0, *size);
    *size = 0;
    if (process_there) { memcpy(out, &one, sizeof(one)); *size = sizeof(one); }
    memcpy((uint8_t *)out + *size, &live, sizeof(live));
    *size += sizeof(live);
    return 0;
}
int sceKernelSendNotificationRequest(int a, notify_t *request, size_t size, int b)
{
    (void)a; (void)size; (void)b;
    snprintf(told, sizeof(told), "%s", request->message);
    return 0;
}
#ifndef UNPATCH
int sceKernelLoadStartModule(const char *a, size_t b, const void *c, uint32_t d, const void *e, int *f)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return -1; }
#endif

/* ---- the states ---- */
static void put(unsigned long at, const void *bytes, size_t len) { memcpy(real(at, len), bytes, len); }
static void fresh(void)
{
    memset(text_mem, 0x90, sizeof(text_mem));
    for (size_t i = 0; i < sizeof(REAL_ANCHORS) / sizeof(REAL_ANCHORS[0]); i++)
        put(REAL_ANCHORS[i].at, REAL_ANCHORS[i].bytes, REAL_ANCHORS[i].len);
    put(0x43dff0, REAL_1, sizeof(REAL_1));
    put(0x43fcb0, REAL_2, sizeof(REAL_2));
    put(0x433c48, REAL_3, sizeof(REAL_3));
    put(0x49b374, REAL_CAVE, sizeof(REAL_CAVE));
    put(HOOK_VA, REAL_HOOK, sizeof(REAL_HOOK));
    memset(av_mem, 0, sizeof(av_mem));
    set_av(AVMGR_V_MODE, 4);
    set_av(AVMGR_1440P_CONFIRMED, 1);
    firmware = TESTED_FW;
    process_there = av_there = 1;
    map_end = TEXT_MAP_END;
    bad_write_at = bad_write_once = 0;
    bad_write_says_ok = 0;
    v_mode_after_cave = -1;
    test_fail_read = 0;
    write_count = unsafe = 0;
    told[0] = 0;
}
static void core(void) { put(0x43e003, "\xeb\x0c", 2); put(0x43fcc8, "\xf7", 1); put(0x433c5c, "\x02", 1); }
static void menu(void) { put(CAVE_AT, CAVE_PATCHED, CAVE_LEN); put(HOOK_AT, HOOK_PATCHED, HOOK_LEN); }
static int run(void) { write_count = 0; memcpy(before, text_mem, sizeof(before)); return apply_patch(); }
static int untouched(void) { return !write_count && !memcmp(before, text_mem, sizeof(before)); }
static int wrote(int count, const unsigned long *list) { return write_count == count && !memcmp(writes, list, (size_t)count * sizeof(*list)); }
#define WROTE(...) wrote((int)(sizeof((const unsigned long[]){ __VA_ARGS__ }) / sizeof(long)), (const unsigned long[]){ __VA_ARGS__ })
static uint8_t want[0xa4000];
__attribute__((unused)) static void expect_original(void) { fresh(); memcpy(want, text_mem, sizeof(want)); }
__attribute__((unused)) static void expect_patched(void) { fresh(); core(); menu(); memcpy(want, text_mem, sizeof(want)); }
static int as_wanted(void) { return !memcmp(want, text_mem, sizeof(want)); }

/* Any surrounding byte that is not the known one stops the tool before it writes. */
static void refusals(void (*state)(void))
{
    static const struct { unsigned long from, to; } around[] = {
        { 0x43dff8, 0x43e003 }, { 0x43e005, 0x43e011 }, { 0x43fcb0, 0x43fcc8 }, { 0x43fcc9, 0x43fcd5 },
        { 0x433c48, 0x433c5c }, { 0x433c5d, 0x433c6d }, { 0x49b374, 0x49b384 }, { 0x49b3b6, 0x49b3d0 },
        { 0x42cab1, 0x42cac1 }, { 0x42cacb, 0x42cae2 },
    };
    int refused = 0, tried = 0;
    for (size_t i = 0; i < sizeof(around) / sizeof(around[0]); i++)
        for (unsigned long at = around[i].from; at < around[i].to; at++) {
            fresh(); state();
            *real(at, 1) ^= 0x01;
            tried++;
            refused += !run() && untouched();
        }
    CHECK(tried == 176 && refused == tried);
    /* A changed byte inside a site is neither original nor patched. */
    static const struct { unsigned long at; int len; } sites[] = { { 0x43e003, 2 }, { 0x43fcc8, 1 }, { 0x433c5c, 1 }, { CAVE_AT, CAVE_LEN }, { HOOK_AT, HOOK_LEN } };
    refused = tried = 0;
    for (int i = 0; i < 5; i++)
        for (int k = 0; k < sites[i].len; k++) {
            fresh(); state();
            *real(sites[i].at + (unsigned long)k, 1) ^= 0x40;
            tried++;
            refused += !run() && untouched();
        }
    CHECK(tried == 64 && refused == tried);
    fresh(); state(); firmware = 0x12000000; CHECK(!run() && untouched());
    fresh(); state(); process_there = 0; CHECK(!run() && untouched());
    fresh(); state(); av_there = 0; CHECK(!run() && untouched());
    fresh(); state(); map_end = 0x4a0000; CHECK(!run() && untouched());
}
static void nothing(void) { }
static void all_five(void) { core(); menu(); }
static void on_1320(void) { firmware = 0x13200000; }
static void all_five_on_1320(void) { all_five(); on_1320(); }

/* v3.5: another 13.xx is patched when all the code that matters is the known one, else left alone. */
static void other_firmware(void (*state)(void))
{
    static const uint32_t same_code[] = { 0x13000000, 0x13200000, 0x13420000, 0x13600001 };
    static const uint32_t never[] = { 0x12700000, 0x12ffffff, 0x14000000, 0 };
    int refused = 0, tried = 0, tested_goes_on = 0;
    CHECK(sizeof(REAL_ANCHORS) / sizeof(REAL_ANCHORS[0]) == ANCHORS);
    for (int i = 0; i < 4; i++) {
        fresh(); state(); firmware = same_code[i];
        CHECK(run() && as_wanted() && !unsafe && layout_ok);
        CHECK(run() && untouched());
        fresh(); state(); firmware = never[i];
        CHECK(!run() && untouched() && strstr(told, "needs firmware 13.xx"));
    }
    for (int i = 0; i < ANCHORS; i++) {
        CHECK(REAL_ANCHORS[i].at == anchors[i].va && REAL_ANCHORS[i].len == anchors[i].len && anchors[i].len <= ANCHOR_MAX);
        for (unsigned long k = 0; k < anchors[i].len; k++) {
            fresh(); state(); firmware = 0x13200000;
            *real(anchors[i].va + k, 1) ^= 0x01;
            tried++;
            refused += !run() && untouched() && !layout_ok && strstr(told, "13.20 is not compatible") && strstr(told, REPORT_URL);
#ifndef UNPATCH
            CHECK(backend_patch_check() == 0 && backend_active() == -1 && backend_init() == -1 && !backend_menu_ultrawide());
#endif
            if (k) continue;
            fresh(); state();
            *real(anchors[i].va, 1) ^= 0x01;
            tested_goes_on += run();        /* on the tested firmware they are only noted */
        }
    }
    CHECK(tried == 498 && refused == tried && tested_goes_on == ANCHORS);
}

#include "test-uw-offered.h"

int main(void)
{
    /* The tables of uw-patcher.c against the dump. */
    CHECK(sizeof(REAL_CAVE) == CAVE_WIN && !memcmp(REAL_CAVE, CAVE_CTX, CAVE_WIN));
    CHECK(sizeof(REAL_HOOK) == HOOK_WIN && !memcmp(REAL_HOOK, HOOK_CTX, HOOK_WIN));
    CHECK(!memcmp(REAL_2, SITE2_CTX, SITE2_LEN) && !memcmp(REAL_3, SITE3_CTX, SITE3_LEN));

#ifdef UNPATCH
    expect_original();
    fresh(); all_five();
    CHECK(run() && WROTE(0x42cac1, 0x49b384, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted() && !unsafe);
    CHECK(run() && untouched());                                        /* again: nothing to do */
    fresh(); core();                                                    /* left by v3.2 or by the skip */
    CHECK(run() && WROTE(0x43e003, 0x43fcc8, 0x433c5c) && as_wanted());
    fresh(); core(); put(CAVE_AT, CAVE_PATCHED, CAVE_LEN);              /* a cave without its hook */
    CHECK(run() && WROTE(0x49b384, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted());
    fresh(); all_five(); set_av(AVMGR_V_MODE, V_MODE_1080I);                       /* undoing is never refused */
    CHECK(run() && WROTE(0x42cac1, 0x49b384, 0x43e003, 0x43fcc8, 0x433c5c) && as_wanted() && !unsafe);
    for (int quiet = 0; quiet < 2; quiet++) {                           /* the hook stays: so does the cave */
        fresh(); all_five(); bad_write_at = HOOK_AT; bad_write_says_ok = quiet;
        CHECK(!run() && !memcmp(real(CAVE_AT, CAVE_LEN), CAVE_PATCHED, CAVE_LEN));
        CHECK(WROTE(0x42cac1) && *real(0x43e003, 1) == 0xeb);
    }
    refusals(all_five);
    refusals(nothing);
    refusals(all_five_on_1320);
    refusals(on_1320);
    expect_original();
    other_firmware(all_five);
    test_offered();
    printf("test-uw-sites (unpatcher): %d checks, %d failed\n", checks, failed);
#else
    char line[512];

    expect_patched();
    fresh();
    CHECK(run() && WROTE(0x43e003, 0x43fcc8, 0x433c5c, 0x49b384, 0x42cac1) && as_wanted() && !unsafe && !menu_skipped);
    CHECK(backend_patch_check() == 1 && menu_hook_in_place());
    CHECK(run() && untouched());
    fresh(); core();                                                    /* v3.2 is in place */
    CHECK(run() && WROTE(0x49b384, 0x42cac1) && as_wanted());
    for (uint32_t mode = 0; mode < 20; mode++) {                        /* only 1440p is held back */
        fresh(); set_av(AVMGR_V_MODE, mode);
        CHECK(run() && (mode == V_MODE_1080I ? write_count == 3 && menu_skipped : write_count == 5 && as_wanted() && !menu_skipped));
    }

    /* 1440p is selected: sites 1 to 3 and the service go on, the hook waits for the next load. */
    fresh(); set_av(AVMGR_V_MODE, V_MODE_1080I);
    CHECK(run() && WROTE(0x43e003, 0x43fcc8, 0x433c5c) && menu_skipped && strstr(told, "the menu hook is installed automatically when Settings leaves 1080i"));
    CHECK(!memcmp(real(CAVE_VA, CAVE_WIN), REAL_CAVE, CAVE_WIN) && !memcmp(real(HOOK_VA, HOOK_WIN), REAL_HOOK, HOOK_WIN));
    CHECK(backend_patch_check() == 1 && !menu_hook_in_place());
    CHECK(run() && untouched() && menu_skipped);
    set_av(AVMGR_V_MODE, 4);
    CHECK(run() && WROTE(0x49b384, 0x42cac1) && as_wanted() && !menu_skipped);
    set_av(AVMGR_V_MODE, V_MODE_1080I);                                            /* already hooked: nothing to skip */
    CHECK(run() && untouched() && !menu_skipped && menu_hook_in_place());
    fresh(); v_mode_after_cave = V_MODE_1080I;                                     /* selected between the two writes */
    CHECK(run() && WROTE(0x43e003, 0x43fcc8, 0x433c5c, 0x49b384) && menu_skipped && !unsafe);
    fresh(); core(); put(HOOK_AT, HOOK_PATCHED, HOOK_LEN); set_av(AVMGR_V_MODE, V_MODE_1080I);     /* a hook without its cave */
    CHECK(run() && WROTE(0x49b384) && as_wanted());

    /* Writes that fail, or say they went through and did not. */
    for (int quiet = 0; quiet < 2; quiet++) {
        fresh(); bad_write_at = CAVE_AT; bad_write_once = 1; bad_write_says_ok = quiet;
        CHECK(!run() && WROTE(0x43e003, 0x43fcc8, 0x433c5c, 0x49b384, 0x49b384) && !unsafe);
        CHECK(!memcmp(real(CAVE_VA, CAVE_WIN), REAL_CAVE, CAVE_WIN) && !memcmp(real(HOOK_VA, HOOK_WIN), REAL_HOOK, HOOK_WIN));
        CHECK(backend_patch_check() == 1);
        fresh(); bad_write_at = HOOK_AT; bad_write_once = 1; bad_write_says_ok = quiet;
        CHECK(!run() && !memcmp(real(HOOK_VA, HOOK_WIN), REAL_HOOK, HOOK_WIN) && !unsafe);
        fresh(); bad_write_at = 0x43fcc8; bad_write_says_ok = quiet;
        CHECK(!run() && WROTE(0x43e003, 0x43fcc8));                     /* and nothing after it */
    }
    refusals(nothing);
    refusals(all_five);
    refusals(on_1320);
    refusals(all_five_on_1320);
    expect_patched();
    other_firmware(nothing);

    /* The log and STATUS. */
    fresh(); set_av(AVMGR_V_MODE, 19);
    find_target();
    fw = TESTED_FW;
    backend_status_extra(line, sizeof(line));
    CHECK(strstr(line, " s4=cc s5=orig vm=19 c1440=1 ") && strlen(line) + 90 < 383);
    all_five(); memset(av_mem, 0xff, sizeof(av_mem));                   /* the longest it gets */
    backend_status_extra(line, sizeof(line));
    CHECK(strstr(line, " s4=cave s5=jmp vm=4294967295 ") && strlen(line) + 90 < 383);
    CHECK((logfile = tmpfile()) != NULL);
    set_av(AVMGR_V_MODE, V_MODE_1080I); set_av(AVMGR_1440P_CONFIRMED, 3); set_av(AVMGR_V_COLOR_DEPTH, 1); set_av(AVMGR_V_HDR, 0);
    backend_diag("test");
    { static char log[8192]; rewind(logfile); log[fread(log, 1, sizeof(log) - 1, logfile)] = 0;
      CHECK(strstr(log, "0x49b384 : cave") && strstr(log, "0x42cac1 : jmp"));
      CHECK(strstr(log, "v_mode=1 (+0x2c30) 1440p_confirmed=3 (+0x2cb0) color_depth=1 (+0x2c38) hdr=0 (+0x2c44)")); }
    fclose(logfile); logfile = NULL;
    /* v3.11: verify uw_kmem bypasses pthread while disabled (CRT startup/teardown) and locks when enabled. */
    {
        unsigned long e0 = uw_kmem_early, c0 = uw_kmem_calls;
        uw_kmem_disable();
        CHECK(__wrap_kernel_get_proc(PID) == 0x10000);
        CHECK(uw_kmem_early == e0 + 1 && uw_kmem_calls == c0);
        uw_kmem_enable();
        CHECK(__wrap_kernel_get_proc(PID) == 0x10000);
        CHECK(uw_kmem_early == e0 + 1 && uw_kmem_calls == c0 + 1);
        uw_kmem_disable();
        CHECK(__wrap_kernel_get_proc(PID) == 0x10000);
        CHECK(uw_kmem_early == e0 + 2 && uw_kmem_calls == c0 + 1);
    }
    test_offered();
    printf("test-uw-sites (patcher): %d checks, %d failed\n", checks, failed);
#endif
    return failed != 0;
}
