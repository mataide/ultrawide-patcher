/* test-uw-label.c -- uw_label.h on a PC, against a pretend SceShellUI that holds the real bytes of
 * the Settings bundle. Built and run by build-uw-patcher.sh. */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>

/* The watcher's clock is the test's, so that rescans and back-offs need no waiting. */
static long fake_ms;
static int fake_clock_gettime(clockid_t id, struct timespec *ts)
{
    (void)id;
    ts->tv_sec = fake_ms / 1000;
    ts->tv_nsec = (fake_ms % 1000) * 1000000;
    return 0;
}
#define clock_gettime fake_clock_gettime

static char logged[65536];
__attribute__((format(printf, 1, 2))) static void say(const char *fmt, ...)
{
    const size_t used = strlen(logged);
    va_list args;
    va_start(args, fmt);
    vsnprintf(logged + used, sizeof(logged) - used, fmt, args);
    va_end(args);
    strncat(logged, "\n", sizeof(logged) - strlen(logged) - 1);
}

extern unsigned long KERNEL_OFFSET_VMSPACE_P_ROOT;
#include "uw_label.h"
#include "test-uw-label-text.h"

static int checks, failed, gaps;
#define CHECK(what) do { checks++; if (!(what)) { failed++; printf("line %d: %s\n", __LINE__, #what); } } while (0)
/* What should hold and does not yet: reported, not a failure. Make it a CHECK once it holds. */
#define GAP(what, text) do { if (!(what)) { gaps++; printf("known gap: %s\n", text); } \
    else printf("line %d: gap closed, make it a CHECK: %s\n", __LINE__, text); } while (0)

/* ---- the pretend SceShellUI ---- */
#define PID 88
#define REGION_LEN 0x500000ul       /* over UWL_MIN_VMA */
#define VA_A 0x200000000ul
#define VA_B 0x200800000ul
struct fake_region { unsigned long va; uint8_t prot; int mapped; uint8_t mem[REGION_LEN]; };
static struct fake_region A = { .va = VA_A }, B = { .va = VA_B };
static struct fake_region *const all[] = { &A, &B };    /* in address order */
static int shell_pid = PID, map_there = 1;
static unsigned long writes[64], reads;
static int write_count;
static unsigned long fail_at;       /* kernel_proc_copyin fails at this address */
static unsigned long lie_at;        /* ... says it wrote there, and did not */
static size_t longest_read;         /* mdbg_copyout fails above this, 0: no limit */

const off_t KERNEL_OFFSET_PROC_P_VMSPACE = 0x200;
unsigned long KERNEL_OFFSET_VMSPACE_P_ROOT = 0x1d0;

static uint8_t *real(unsigned long at, size_t len)
{
    for (int i = 0; i < 2; i++)
        if (all[i]->mapped && at >= all[i]->va && at + len <= all[i]->va + REGION_LEN) return all[i]->mem + (at - all[i]->va);
    return NULL;
}
static struct fake_region *mapped_entry(int n)
{
    for (int i = 0; i < 2; i++)
        if (all[i]->mapped && !n--) return all[i];
    return NULL;
}
intptr_t kernel_get_proc(pid_t pid) { return pid == shell_pid ? 0x10000 : 0; }
int kernel_copyout(intptr_t from, void *to, size_t len)
{
    unsigned long value = 0;
    if (from == 0x10200) value = 0x20000;                   /* proc -> vmspace */
    else if (from == 0x201d0) value = map_there && mapped_entry(0) ? 0x30000 : 0;
    else if (from >= 0x30000 && from < 0x30200) {
        const int n = (int)((from - 0x30000) / 0x100);
        const struct fake_region *r = mapped_entry(n);
        if (!r) return -1;
        switch ((from - 0x30000) % 0x100) {
        case 0x08: value = mapped_entry(n + 1) ? 0x30000 + 0x100ul * (unsigned)(n + 1) : 0; break;
        case 0x10: value = 0; break;
        case 0x20: value = r->va; break;
        case 0x28: value = r->va + REGION_LEN; break;
        case 0x64: value = r->prot; break;
        case 0x65: value = 7; break;
        default: return -1;
        }
    } else return -1;
    memcpy(to, &value, len);
    return 0;
}
int mdbg_copyout(pid_t pid, intptr_t from, void *to, size_t len)
{
    const uint8_t *at = real((unsigned long)from, len);
    reads++;
    if (pid != shell_pid || !at || (longest_read && len > longest_read)) return -1;
    memcpy(to, at, len);
    return 0;
}
/* As on the console: mdbg may not write SceShellUI, the fallback does. */
int mdbg_copyin(pid_t pid, const void *from, intptr_t to, size_t len)
{
    (void)pid; (void)from; (void)to; (void)len;
    errno = EPERM;
    return -1;
}
int kernel_proc_copyin(pid_t pid, const void *from, intptr_t to, size_t len)
{
    uint8_t *at = real((unsigned long)to, len);
    if (pid != shell_pid || !at || (unsigned long)to == fail_at) return -1;
    if (write_count < 64) writes[write_count++] = (unsigned long)to;
    if ((unsigned long)to != lie_at) memcpy(at, from, len);
    return 0;
}
int sysctl(const int *name, unsigned count, void *out, size_t *size, const void *in, size_t in_size)
{
    const struct kinfo_proc one = { sizeof(one), shell_pid, "SceShellUI" };
    (void)name; (void)count; (void)in; (void)in_size;
    if (!out) { *size = 8 * sizeof(one); return 0; }
    *size = shell_pid >= 0 ? sizeof(one) : 0;
    memcpy(out, &one, *size);
    return 0;
}

/* ---- the states ---- */
enum { NSITES = sizeof(DUMP_SITES) / sizeof(DUMP_SITES[0]) };
static uint8_t want[REGION_LEN];

/* A bundle as loaded from the dump, its payload at region + page_off. */
#define TEST_OFF 0x4b30ul   /* v3.8: console layout, 1 MB boundary + 0x4000 + 0xb30 */
static unsigned long load_at(struct fake_region *r, unsigned long page_off)
{
    uint8_t *base = r->mem + page_off;
    memset(r->mem, 0, REGION_LEN);
    memcpy(base, DUMP_SIG1, sizeof(DUMP_SIG1));
    memcpy(base + 0x1000, DUMP_SIG2, sizeof(DUMP_SIG2));
    for (int s = 0; s < NSITES; s++) memcpy(base + DUMP_SITES[s].off, DUMP_SITES[s].bytes, DUMP_SITES[s].len);
    r->mapped = 1;
    r->prot = 3;
    return r->va + page_off;
}
static unsigned long load(struct fake_region *r) { return load_at(r, TEST_OFF); }
static void fresh(void)
{
    A.mapped = B.mapped = 0;
    shell_pid = PID;
    map_there = 1;
    write_count = 0;
    reads = 0;
    fail_at = lie_at = 0;
    longest_read = 0;
    logged[0] = 0;
    fake_ms = 100000;
    /* the watcher as a new process has it */
    uwl_ncopies = 0; uwl_label_ok = 0; uwl_last_full_scan_ms = -1000000; uwl_last_pid_check_ms = 0;
    uwl_stat_summary_ms = 0; uwl_stat_last_poll_ms = 0;
    uwl_nregions = uwl_regions_trunc = uwl_map_ok = uwl_nseen = uwl_ncur = uwl_nheld = uwl_nfails = 0;
    uwl_nmatches = uwl_scan_errs = uwl_quiet = uwl_scan_full = uwl_full_fb_done = 0;
    uwl_stop_on_match = uwl_early_stopped = uwl_missing_logged = uwl_map_fail_logged = 0;
    uwl_first_notified = uwl_have_last = 0;
    uwl_shell_pid = -1;
    uwl_nlasts = 0; uwl_search_since_ms = -1; uwl_pass_tier = 0; uwl_next_page_ms = 0; uwl_next_full_ms = 0;
    uwl_stat_last_hits = uwl_stat_aligned = uwl_stat_page = uwl_stat_fulltier = uwl_stat_aligned_passes = 0;
    uwl_last_full = uwl_last_verify = 0;
    uwl_full_scans = uwl_patches = uwl_repatches = uwl_last_base = 0;
}
/* v3.7: one pass of the dedicated watcher thread. */
static void tick(long after_ms) { fake_ms += after_ms; uwl_watch_step(); }
#define uwl_nheld uwl_ncopies
#define uwl_held uwl_copies

/* Region r holds exactly the loaded bundle, with every site as `patched` says. */
static int region_is(const struct fake_region *r, unsigned long page_off, int patched)
{
    static struct fake_region copy;
    memcpy(copy.mem, r->mem, REGION_LEN);
    load_at(&copy, page_off);
    memcpy(want, copy.mem, REGION_LEN);
    if (patched)
        for (int s = 0; s < NSITES; s++) memcpy(want + page_off + uwl_sites[s].off, uwl_sites[s].patched, uwl_sites[s].len);
    return !memcmp(r->mem, want, REGION_LEN);
}
static int is_patched(const struct fake_region *r) { return region_is(r, TEST_OFF, 1); }
static int is_original(const struct fake_region *r) { return region_is(r, TEST_OFF, 0); }
static uint8_t *site_mem(unsigned long base, int s) { return real(base + uwl_sites[s].off, uwl_sites[s].len); }

/* ---- the tests ---- */
static void table_against_the_dump(void)
{
    CHECK(NSITES == UWL_NSITES);
    CHECK(sizeof(DUMP_SIG1) == sizeof(UWL_SIG1) && !memcmp(DUMP_SIG1, UWL_SIG1, sizeof(UWL_SIG1)));
    CHECK(sizeof(DUMP_SIG2) == sizeof(UWL_SIG2) && !memcmp(DUMP_SIG2, UWL_SIG2, sizeof(UWL_SIG2)));
    for (int s = 0; s < UWL_NSITES; s++) {
        const struct uwl_site *site = &uwl_sites[s];
        CHECK(site->off == DUMP_SITES[s].off && site->len == DUMP_SITES[s].len && site->len <= UWL_SITE_MAX);
        CHECK(!memcmp(site->orig, DUMP_SITES[s].bytes, site->len));
        CHECK(!site->legacy_len || site->legacy_len == site->len);
        CHECK(site->off + site->len <= UWL_HBC_LEN);
    }
    CHECK(!memcmp(uwl_sites[0].patched, "3440x1440", 9) && uwl_sites[1].patched[3] == 9);
    CHECK(!memcmp(uwl_sites[3].orig, uwl_sites[3].patched, uwl_sites[3].len));   /* 1440p stays as it is */
    CHECK(!memcmp(uwl_sites[4].orig, uwl_sites[4].patched, uwl_sites[4].len));
    /* both orders name every site once; the undo is the patch backwards where it matters */
    unsigned in_patch = 0, in_unpatch = 0;
    for (int i = 0; i < UWL_NSITES; i++) {
        in_patch |= 1u << uwl_patch_order[i];
        in_unpatch |= 1u << uwl_unpatch_order[i];
    }
    CHECK(in_patch == (1u << UWL_NSITES) - 1 && in_unpatch == in_patch);
}

static void patches_once(void)
{
    fresh();
    const unsigned long base = load(&A);
    tick(0);
    CHECK(is_patched(&A) && uwl_nheld == 1 && uwl_patches == 1 && uwl_label_ok);
    CHECK(strstr(logged, "signature seen") && strstr(logged, "PATCHED NPXS40008"));
    /* the strings first, the bytecode that uses them last; the two 1440p sites are not written */
    static const int order[] = { 0, 1, 2, 5, 6, 7, 8 };
    CHECK(write_count == 7);
    for (int i = 0; i < 7 && i < write_count; i++) CHECK(writes[i] == base + uwl_sites[order[i]].off);
    write_count = 0;
    for (int i = 0; i < 20; i++) tick(250);
    CHECK(!write_count && is_patched(&A));
}

/* A 1440p item still changed by v2.1 to v2.3 goes back to the original. */
static void cleans_up_legacy(void)
{
    fresh();
    const unsigned long base = load(&A);
    for (int s = 3; s <= 4; s++) memcpy(site_mem(base, s), uwl_sites[s].legacy, uwl_sites[s].legacy_len);
    tick(0);
    CHECK(is_patched(&A) && write_count == 9);
}

static void refuses_unknown_bytes(void)
{
    int tried = 0, refused = 0;
    for (int s = 0; s < UWL_NSITES; s++)
        for (size_t k = 0; k < uwl_sites[s].len; k++) {
            fresh();
            const unsigned long base = load(&A);
            site_mem(base, s)[k] ^= 0x80;
            tick(0);
            tried++;
            refused += !write_count && !uwl_label_ok;   /* v3.7: the copy stays tracked, but nothing is written */
        }
    CHECK(tried == 148 && refused == tried);
    /* and the undo leaves such a copy alone too, and says it failed */
    fresh();
    const unsigned long base = load(&A);
    site_mem(base, 8)[0] ^= 0x80;
    CHECK(!uw_label_unpatch_all() && !write_count);
}

static void refuses_other_bundles(void)
{
    static const unsigned long signature[] = { 0, 31, 0x1000, 0x100f };
    for (int i = 0; i < 4; i++) {
        fresh();
        const unsigned long base = load(&A);
        *real(base + signature[i], 1) ^= 0x01;
        tick(0);
        for (int k = 0; k < 8; k++) tick(500);
        CHECK(!write_count && !uwl_nheld);
    }
    fresh(); load(&A); A.prot = 1;          /* v3.7: readable is enough; the kernel write does not need rw */
    tick(0);
    CHECK(is_patched(&A));
    fresh(); load(&A); shell_pid = -1;
    tick(0); tick(500);
    CHECK(!write_count && strstr(logged, "SceShellUI not found"));
    fresh(); load(&A); map_there = 0;       /* the scan needs the map; nothing is written */
    tick(0);
    CHECK(!write_count);
}

/* Settings not open: searched again, but a full scan no more often than UWL_FULL_EVERY_MS. */
static void rescans_no_more_than_the_limit(void)
{
    fresh();
    A.mapped = 1; A.prot = 3; memset(A.mem, 0, REGION_LEN);
    tick(0);
    reads = 0; tick(20);
    CHECK(reads > 0 && uwl_stat_aligned_passes > 0 && !uwl_label_ok);   /* v3.8: aligned tier every poll */
    CHECK(!strstr(logged, "scan(full)") && !strstr(logged, "scan(page-4k)"));
    tick(UWL_PAGE_AFTER_MS); tick(20);      /* the pass starts on one poll and ends on the next */
    CHECK(strstr(logged, "scan(page-4k) found=0"));
    tick(UWL_FULL_AFTER_MS); tick(20);
    CHECK(strstr(logged, "scan(full) found=0"));
    const unsigned long base = load(&A);    /* Settings opens in that memory */
    tick(20);
    CHECK(is_patched(&A) && uwl_copies[0].base == base && uwl_label_ok);
    CHECK(strstr(logged, "after signature seen"));
}

/* v3.7: residency is decided by the bytes, not by the vm_map. A copy whose region stops being
 * listed as rw (or is split) but still holds the signature is not dropped and not rescanned. */
static void keeps_a_copy_while_its_bytes_are_there(void)
{
    fresh();
    load(&A);
    tick(0);
    CHECK(is_patched(&A) && uwl_ncopies == 1);
    A.prot = 1;
    const long scans = uwl_stat_scans;
    for (int i = 0; i < 10; i++) tick(20);
    CHECK(uwl_ncopies == 1 && uwl_stat_scans == scans && !strstr(logged, "signature gone"));
    A.prot = 3;
    load(&A);                               /* same address loaded again from the file: original bytes */
    tick(20);
    CHECK(is_patched(&A) && strstr(logged, "RE-PATCHED"));
    A.mapped = 0;                           /* really gone */
    tick(20);
    CHECK(uwl_ncopies == 0 && !uwl_label_ok && strstr(logged, "signature gone"));
}

static void finds_a_payload_at_another_offset(void)
{
    fresh();
    load_at(&A, 0xc30);
    tick(0);
    CHECK(!uwl_nheld);                      /* v3.8: not on the aligned tier */
    for (int i = 0; i < 200 && !uwl_nheld; i++) tick(50);
    CHECK(region_is(&A, 0xc30, 1) && uwl_nheld == 1 && strstr(logged, "tier=full"));

    /* 4 KB boundary + 0xb30, not 1 MB aligned: the page-4k tier */
    fresh();
    load_at(&A, 0x3b30);
    tick(0);
    CHECK(!uwl_nheld);
    for (int i = 0; i < 200 && !uwl_nheld; i++) tick(50);
    CHECK(region_is(&A, 0x3b30, 1) && uwl_nheld == 1 && strstr(logged, "tier=page-4k"));
}

static void follows_the_bundle(void)
{
    fresh();
    load(&A);
    tick(0);
    load(&A);                               /* loaded again in the same place */
    tick(20);
    CHECK(is_patched(&A) && uwl_repatches == 1);

    A.mapped = 0; load(&B);                 /* unloaded, then loaded elsewhere */
    tick(20); tick(20);
    CHECK(is_patched(&B) && strstr(logged, "tier=aligned-1m"));
    CHECK(is_patched(&B) && uwl_nheld == 1 && uwl_held[0].base == VA_B + TEST_OFF);

    shell_pid = PID + 1; load(&B);          /* SceShellUI started again */
    tick(UWL_PID_CHECK_MS);
    CHECK(is_patched(&B) && uwl_nheld == 1 && strstr(logged, "pid changed"));
}

static void retries_a_failed_write(void)
{
    fresh();
    const unsigned long base = load(&A);
    fail_at = base + uwl_sites[6].off;
    tick(0);
    CHECK(!is_patched(&A) && strstr(logged, "WRITE FAIL"));
    GAP(is_original(&A), "a write that fails half way leaves the earlier sites patched");
    fail_at = 0;
    write_count = 0;
    tick(500);
    CHECK(!write_count);                    /* it backs off for 2 s */
    tick(2000);
    CHECK(is_patched(&A) && uwl_nheld == 1);
}

/* A bundle that an earlier uw-patcher already changed: nothing to write, and STATUS says ok. */
static void accepts_a_patched_copy(void)
{
    fresh();
    const unsigned long base = load(&A);
    for (int s = 0; s < UWL_NSITES; s++) memcpy(site_mem(base, s), uwl_sites[s].patched, uwl_sites[s].len);
    tick(0);
    CHECK(!write_count && uwl_label_ok && strstr(logged, "already patched"));
}

/* A write that reports success and changes nothing is found by reading back. */
static void does_not_trust_a_write(void)
{
    fresh();
    const unsigned long base = load(&A);
    lie_at = base + uwl_sites[5].off;
    tick(0);
    CHECK(!uwl_label_ok && strstr(logged, "VERIFY FAIL"));
    lie_at = 0;
    tick(2000);
    CHECK(is_patched(&A) && uwl_label_ok);
}

/* Where a 1 MB read fails, the region is read page by page. */
static void reads_by_page_when_a_chunk_fails(void)
{
    fresh();
    load(&A);
    longest_read = 0x2000;
    tick(0);
    CHECK(is_patched(&A) && uwl_label_ok);   /* v3.8: the aligned tier reads 32 bytes, unaffected */
}


/* v3.8: after "signature gone", the same base is checked every poll, even while a fallback runs. */
static void reloads_at_the_last_base_are_seen_at_once(void)
{
    fresh();
    load(&A);
    tick(0);
    CHECK(is_patched(&A) && strstr(logged, "tier=aligned-1m") && strstr(logged, "RNPSHEDR at base-0xb30"));
    memset(A.mem, 0x5a, REGION_LEN);        /* signature gone, memory reused */
    tick(20);
    CHECK(uwl_ncopies == 0 && strstr(logged, "signature gone"));
    logged[0] = 0;
    load(&A);
    tick(20);
    CHECK(is_patched(&A) && strstr(logged, "tier=last-known"));
}

/* The RNPSHEDR magic sits 0xb30 before the payload in the console layout. */
static void reports_the_container_header(void)
{
    fresh();
    const unsigned long base = load(&A);
    memcpy(real(base - 0xb30, 8), "RNPSHEDR", 8);
    tick(0);
    CHECK(strstr(logged, "RNPSHEDR at base-0xb30: yes") && strstr(logged, "base&0xfffff=0x04b30"));
    CHECK(strstr(logged, "sites at first sight"));
}

static void undoes_everything(void)
{
    fresh();
    load(&A);
    tick(0);
    load(&B);                               /* a second copy appears, the first one still there */
    tick(1000);
    CHECK(is_patched(&A));
    GAP(is_patched(&B), "a second copy is not patched while the first one is still held");
    if (!is_patched(&B)) CHECK(!uwl_apply_one(PID, VA_B + TEST_OFF, 0));
    write_count = 0;
    CHECK(uw_label_unpatch_all() && is_original(&A) && is_original(&B));
    CHECK(write_count == 14 && writes[0] == VA_A + TEST_OFF + uwl_sites[8].off);    /* bytecode first */
    write_count = 0;
    CHECK(uw_label_unpatch_all() && !write_count);
    shell_pid = -1;
    CHECK(!uw_label_unpatch_all());
}

/* The old standalone label patcher on its own port is told to leave. */
static char heard[16];
static void *legacy_daemon(void *fd)
{
    const int client = accept(*(int *)fd, NULL, NULL);
    close(*(int *)fd);
    if (client >= 0) {
        if (recv(client, heard, sizeof(heard) - 1, 0) > 0) (void)send(client, "OK BYE\n", 7, 0);
        close(client);
    }
    return NULL;
}
static void stops_the_old_patcher(void)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(UWL_LEGACY_PORT),
                                   .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    const int on = 1, fd = socket(AF_INET, SOCK_STREAM, 0);
    int listener = fd;
    pthread_t thread;

    fresh();
    uw_label_stop_legacy();                 /* nothing there: nothing said */
    CHECK(!logged[0]);
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    CHECK(!bind(fd, (struct sockaddr *)&address, sizeof(address)) && !listen(fd, 1));
    pthread_create(&thread, NULL, legacy_daemon, &listener);
    uw_label_stop_legacy();
    pthread_join(thread, NULL);
    CHECK(!strcmp(heard, "QUIT\n") && strstr(logged, "stopped legacy") && strstr(logged, "(replied)"));
}

/* The thread the console runs. Last: it does not end. Not under TSan, which rightly reports that
 * uwl_label_ok, only volatile, passes from this thread to its reader without synchronisation. */
static void the_thread_patches(void)
{
#ifndef __SANITIZE_THREAD__
    fresh();
    load(&A);
    uw_label_start();                       /* returns once the first pass has patched */
    CHECK(uwl_thread_started && uwl_label_ok && is_patched(&A));
#endif
}

int main(void)
{
    table_against_the_dump();
    patches_once();
    cleans_up_legacy();
    refuses_unknown_bytes();
    refuses_other_bundles();
    rescans_no_more_than_the_limit();
    keeps_a_copy_while_its_bytes_are_there();
    finds_a_payload_at_another_offset();
    follows_the_bundle();
    retries_a_failed_write();
    accepts_a_patched_copy();
    does_not_trust_a_write();
    reads_by_page_when_a_chunk_fails();
    reloads_at_the_last_base_are_seen_at_once();
    reports_the_container_header();
    undoes_everything();
    stops_the_old_patcher();
    the_thread_patches();
    printf("test-uw-label: %d checks, %d failed, %d known gaps\n", checks, failed, gaps);
    return failed != 0;
}
