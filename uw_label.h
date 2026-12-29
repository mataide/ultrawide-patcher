/* SPDX-License-Identifier: MIT */
/* uw_label.h -- NPXS40008 (SceShellUI Settings) Hermes v89 label patcher, merged into uw-patcher v3.6.
 *
 * Repurposes the unused "1080i" Resolution dropdown item to display "3440x1440" (enabled and without
 * the "(Not Supported)" suffix), while leaving "1440p" and all other items untouched. Also patches
 * Video Output Information's '-' fallback (#27491) to display "3440x1440" when mode 81 is active, and
 * automatically cleans up any legacy v2.1-v2.3 patches still present on the 1440p item in RAM.
 *
 * Firmware 0x13400002 only (NPXS40008 Hermes bundle offsets are firmware-specific).
 * Included by uw-patcher.c (both default daemon and -DUNPATCH). Requires say(), notify(),
 * KERNEL_OFFSET_VMSPACE_P_ROOT, and <ps5/kernel.h>, <ps5/mdbg.h> already in scope. */
#ifndef UW_LABEL_H
#define UW_LABEL_H

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <time.h>
#include <unistd.h>

#define UWL_HBC_LEN          0x4ebe08ul
#define UWL_MIN_VMA          0x4ebe00ul
#define UWL_PAYLOAD_PAGE_OFF 0xb30ul
#define UWL_ARENA_START      0x200000000ul
#define UWL_ARENA_END        0x300000000ul
#ifndef UWL_LEGACY_PORT
#define UWL_LEGACY_PORT      9441
#endif
#define UWL_CHUNK            0x100000ul
#define UWL_RESCAN_MS        500
#define UWL_VERIFY_MS        250
#define UWL_MAX_MATCHES      16
#define UWL_MAX_REGIONS      16384
#define UWL_MAX_BIG          256
#define UWL_MAX_HOLD         16
#define UWL_MAX_FAIL         16

#define UWL_NSITES           9
#define UWL_SITE_MAX         64

/* Hermes v89 header of NPXS40008 at payload +0, and a second signature at payload +0x1000. */
static const uint8_t UWL_SIG1[32] = {
    0xc6, 0x1f, 0xbc, 0x03, 0xc1, 0x03, 0x19, 0x1f,
    0x59, 0x00, 0x00, 0x00, 0xfb, 0x05, 0x75, 0x14,
    0x64, 0x29, 0x17, 0x61, 0xde, 0x1f, 0xdc, 0xd9,
    0x57, 0x6f, 0xc2, 0x6a, 0x02, 0x93, 0x0e, 0x10
};
static const uint8_t UWL_SIG2[16] = {
    0x54, 0x3e, 0x1d, 0x06, 0x1e, 0x80, 0x7f, 0x00,
    0x5c, 0x69, 0x4e, 0x16, 0x01, 0x01, 0x00, 0x02
};

struct uwl_site {
    const char *name;
    unsigned long off; /* relative to Hermes payload base */
    size_t len;
    uint8_t orig[UWL_SITE_MAX];
    uint8_t patched[UWL_SITE_MAX];
    uint8_t legacy[UWL_SITE_MAX];
    size_t legacy_len;
};

/* Storage order (not write order). Verified offline against NPXS40008.bin with hbc-disassembler/decompiler. */
static const struct uwl_site uwl_sites[UWL_NSITES] = {
    /* 0: string 4515 bytes: "0x81760D06" -> "3440x14406" (truncated to len 9 by entry4515) */
    { "string4515", 0xc1f8aul, 10,
      { 0x30, 0x78, 0x38, 0x31, 0x37, 0x36, 0x30, 0x44, 0x30, 0x36 },
      { 0x33, 0x34, 0x34, 0x30, 0x78, 0x31, 0x34, 0x34, 0x30, 0x36 }, { 0 }, 0 },
    /* 1: string 4515 table entry: length 10 -> 9 ("3440x1440") */
    { "entry4515", 0x86510ul, 4,
      { 0xcc, 0x57, 0x03, 0x0a },
      { 0xcc, 0x57, 0x03, 0x09 }, { 0 }, 0 },
    /* 2: #10675 +0x1fd (1080i item): r18 = 'msgid_1080i', r19 = '3440x1440' (no I18nPS.t call) */
    { "fn10675_1080i", 0x2f926cul, 14,
      { 0x34, 0x0a, 0x0d, 0x0c, 0x05, 0x71, 0x12, 0x0e, 0x12, 0x51, 0x13, 0x0a, 0x0d, 0x12 },
      { 0x71, 0x12, 0x0e, 0x12, 0x71, 0x13, 0xa3, 0x11, 0x08, 0x13, 0x13, 0x08, 0x13, 0x13 }, { 0 }, 0 },
    /* 3: #10675 +0x2f2 (1440p item): kept original; legacy v2.1-v2.3 form is restored to original */
    { "fn10675_1440p", 0x2f9361ul, 9,
      { 0x71, 0x0a, 0x1f, 0x33, 0x51, 0x12, 0x0d, 0x12, 0x0a },
      { 0x71, 0x0a, 0x1f, 0x33, 0x51, 0x12, 0x0d, 0x12, 0x0a },
      { 0x71, 0x0a, 0xa3, 0x11, 0x08, 0x12, 0x0a, 0x8c, 0x02 }, 9 },
    /* 4: 1440p _msgId buffer entry: kept original; legacy v2.2 form is restored to original */
    { "msgId1440p", 0x1b889ful, 3,
      { 0x51, 0x1f, 0x33 },
      { 0x51, 0x1f, 0x33 },
      { 0x51, 0xa3, 0x11 }, 3 },
    /* 5: #27491 Video Output Information '-' fallback -> '3440x1440' (shown when mode 81 is active) */
    { "fn27491", 0x4d07a3ul, 4,
      { 0x71, 0x04, 0xa3, 0x03 },
      { 0x71, 0x04, 0xa3, 0x11 }, { 0 }, 0 },
    /* 6: #10687 +0x5c: treat props._msgId === 'msgid_1080i' as supported and enabled (no "(Not Supported)") */
    { "fn10687_sup", 0x2fa0ccul, 30,
      { 0x77, 0x06, 0x77, 0x05, 0x8e, 0x14, 0x0a, 0x71, 0x0a, 0xd3, 0x12, 0x77, 0x09, 0xbc, 0x06, 0x0a,
        0x0b, 0x76, 0x09, 0x08, 0x06, 0x09, 0x76, 0x05, 0x08, 0x02, 0x06, 0x08, 0x00, 0x05 },
      { 0x77, 0x02, 0x77, 0x00, 0x8e, 0x1a, 0x0a, 0x71, 0x0a, 0x0e, 0x12, 0xba, 0x13, 0x0a, 0x08, 0x76,
        0x00, 0x71, 0x0a, 0xd3, 0x12, 0xbc, 0x09, 0x0a, 0x0b, 0x76, 0x02, 0x08, 0x02, 0x02 }, { 0 }, 0 },
    /* 7: #10687 +0x8f supported branch. v3.7: Jmp +0x12 to the routine at +0xa1 (v3.6 read a0.props.label,
     *    which #10675 had already computed when module 867 was evaluated). legacy = v3.6 form. */
    { "fn10687_lbl", 0x2fa0fful, 10,
      { 0x34, 0x01, 0x07, 0x08, 0x05, 0x51, 0x05, 0x01, 0x07, 0x08 },
      { 0x8c, 0x12, 0x07, 0x08, 0x05, 0x51, 0x05, 0x01, 0x07, 0x08 },
      { 0x34, 0x01, 0x03, 0x01, 0xc5, 0x34, 0x05, 0x01, 0x00, 0xa1 }, 10 },
    /* 8: #10687 +0xa1..+0xe0 (unsupported branch + rest of that branch, 64 bytes). v3.7 routine, reached
     *    from both branches (supported jumps here, unsupported falls through from +0x9b):
     *      r1 = 'msgid_1080i'; if (r1 !== r8 (props._msgId)) goto L;
     *      r5 = string4515 ('3440x1440'); goto +0xe1;
     *    L: r2 = a0.props; r5 = r2.label;  (fall through to +0xe1)
     *    so the label is decided at fetch/render time from _msgId, not from the cached props.label.
     *    legacy = v3.6 form (19 bytes props.label + original tail). */
    { "fn10687_unsup", 0x2fa111ul, 64,
      { 0x2e, 0x01, 0x00, 0x02, 0x34, 0x02, 0x01, 0x07, 0x11, 0x34, 0x01, 0x02, 0x08, 0x05, 0x51, 0x08, 0x01, 0x02, 0x08,
        0x2e, 0x01, 0x00, 0x02, 0x34, 0x09, 0x01, 0x07, 0x11, 0x34, 0x02, 0x09, 0x08, 0x05, 0x71, 0x01, 0x7e, 0x37, 0x51, 0x01, 0x02, 0x09, 0x01,
        0x03, 0x02, 0x3e, 0x02, 0x08, 0x58, 0x48, 0x3e, 0x02, 0x01, 0xcc, 0x4b, 0x71, 0x01, 0xfa, 0x0b, 0x52, 0x05, 0x06, 0x07, 0x01, 0x02 },
      { 0x71, 0x01, 0x0e, 0x12, 0xbc, 0x32, 0x01, 0x08, 0x71, 0x05, 0xa3, 0x11, 0x8c, 0x34, 0x51, 0x08, 0x01, 0x02, 0x08,
        0x2e, 0x01, 0x00, 0x02, 0x34, 0x09, 0x01, 0x07, 0x11, 0x34, 0x02, 0x09, 0x08, 0x05, 0x71, 0x01, 0x7e, 0x37, 0x51, 0x01, 0x02, 0x09, 0x01,
        0x03, 0x02, 0x3e, 0x02, 0x08, 0x58, 0x48, 0x3e, 0x02, 0x01, 0xcc, 0x4b,
        0x34, 0x02, 0x03, 0x01, 0xc5, 0x34, 0x05, 0x02, 0x00, 0xa1 },
      { 0x34, 0x02, 0x03, 0x01, 0xc5, 0x34, 0x08, 0x02, 0x00, 0xa1, 0x08, 0x02, 0x02, 0x08, 0x01, 0x01, 0x08, 0x09, 0x09,
        0x2e, 0x01, 0x00, 0x02, 0x34, 0x09, 0x01, 0x07, 0x11, 0x34, 0x02, 0x09, 0x08, 0x05, 0x71, 0x01, 0x7e, 0x37, 0x51, 0x01, 0x02, 0x09, 0x01,
        0x03, 0x02, 0x3e, 0x02, 0x08, 0x58, 0x48, 0x3e, 0x02, 0x01, 0xcc, 0x4b, 0x71, 0x01, 0xfa, 0x0b, 0x52, 0x05, 0x06, 0x07, 0x01, 0x02 }, 64 },
};

/* Patch order: data sites & legacy 1440p cleanup first, new bytecode last.
 * Unpatch order: bytecode first, then table entry, then string bytes. */
static const int uwl_patch_order[UWL_NSITES]   = { 0, 1, 3, 4, 2, 5, 6, 7, 8 };
static const int uwl_unpatch_order[UWL_NSITES] = { 8, 7, 6, 5, 2, 3, 4, 1, 0 };

struct uwl_region { unsigned long start, end; uint8_t prot, max_prot; };
struct uwl_track  { unsigned long start, end; uint8_t prot, max_prot; int checked_ro; };
struct uwl_hold   { unsigned long base, vstart, vend; int bad_logged; };
struct uwl_fail   { unsigned long base; int count; long next_try_ms; };

static struct uwl_region uwl_regions[UWL_MAX_REGIONS];
static int uwl_nregions, uwl_regions_trunc, uwl_map_ok;
static struct uwl_track uwl_seen[UWL_MAX_BIG], uwl_cur[UWL_MAX_BIG];
static int uwl_nseen, uwl_ncur;
static struct uwl_hold uwl_held[UWL_MAX_HOLD];
static int uwl_nheld;
static struct uwl_fail uwl_fails[UWL_MAX_FAIL];
static int uwl_nfails;
static unsigned long uwl_matches[UWL_MAX_MATCHES];
static int uwl_nmatches, uwl_scan_errs, uwl_quiet;
static int uwl_scan_full, uwl_full_fb_done, uwl_stop_on_match, uwl_early_stopped;
static unsigned long uwl_scan_bytes;
static pid_t uwl_shell_pid = -1;
static int uwl_missing_logged, uwl_map_fail_logged, uwl_first_notified;
static long uwl_last_full, uwl_last_verify;
static unsigned long uwl_full_scans, uwl_patches, uwl_repatches;
static unsigned long uwl_last_base;
static int uwl_have_last;
static int uwl_last_mdbg_rc, uwl_last_mdbg_err, uwl_last_kpc_rc, uwl_last_kpc_err;
static const char *uwl_last_method = "none";

static long uwl_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int uwl_kread(unsigned long kaddr, void *buf, size_t len)
{
    return kernel_copyout((intptr_t)kaddr, buf, len);
}

static int uwl_read_mem(pid_t pid, unsigned long va, void *buf, size_t len)
{
    return mdbg_copyout(pid, (intptr_t)va, buf, len);
}

/* Write ladder: mdbg_copyin first, fallback to kernel_proc_copyin (mdbg_copyin returns EPERM on SceShellUI). */
static int uwl_write_ladder(pid_t pid, unsigned long va, const void *buf, size_t len)
{
    errno = 0;
    uwl_last_mdbg_rc = mdbg_copyin(pid, buf, (intptr_t)va, len);
    uwl_last_mdbg_err = errno;
    uwl_last_kpc_rc = 0;
    uwl_last_kpc_err = 0;
    if (uwl_last_mdbg_rc == 0) { uwl_last_method = "mdbg_copyin"; return 0; }
    errno = 0;
    uwl_last_kpc_rc = kernel_proc_copyin(pid, buf, (intptr_t)va, len);
    uwl_last_kpc_err = errno;
    if (uwl_last_kpc_rc == 0) { uwl_last_method = "kernel_proc_copyin"; return 0; }
    uwl_last_method = "none";
    errno = uwl_last_kpc_err ? uwl_last_kpc_err : uwl_last_mdbg_err;
    return -1;
}

static void uwl_hex(char *out, size_t outsz, const uint8_t *b, size_t n)
{
    size_t k = 0;
    out[0] = 0;
    for (size_t i = 0; i < n && k + 3 < outsz; i++)
        k += (size_t)snprintf(out + k, outsz - k, "%02x", b[i]);
}

static pid_t uwl_find_shellui(void)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t size = 0;
    uint8_t *procs;
    pid_t pid = -1;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) || !(procs = malloc(size += size / 4)) ||
        sysctl(mib, 4, procs, &size, NULL, 0))
        return -1;
    for (uint8_t *at = procs; at + sizeof(int) <= procs + size;) {
        struct kinfo_proc *p = (struct kinfo_proc *)at;
        if (p->ki_structsize <= 0) break;
        at += p->ki_structsize;
        if (pid < 0 && !strncmp(p->ki_comm, "SceShellUI", 10))
            pid = p->ki_pid;
    }
    free(procs);
    return pid;
}

static void uwl_walk_map(pid_t pid)
{
    unsigned long vmspace = 0, entry = 0, left = 0, last = 0;
    intptr_t proc = kernel_get_proc(pid);
    uwl_nregions = 0;
    uwl_regions_trunc = 0;
    uwl_map_ok = 0;
    if (!proc || uwl_kread((unsigned long)proc + (unsigned long)KERNEL_OFFSET_PROC_P_VMSPACE, &vmspace, sizeof(vmspace)) ||
        uwl_kread(vmspace + KERNEL_OFFSET_VMSPACE_P_ROOT, &entry, sizeof(entry)) || !entry)
        return;
    for (int depth = 0; depth < 8192 && !uwl_kread(entry + 0x10, &left, sizeof(left)) && left; depth++)
        entry = left;
    for (int count = 0; count < UWL_MAX_REGIONS && entry; count++) {
        unsigned long start = 0, end = 0;
        uint8_t prot = 0, max_prot = 0;
        if (uwl_kread(entry + 0x20, &start, sizeof(start)) || uwl_kread(entry + 0x28, &end, sizeof(end)) ||
            uwl_kread(entry + 0x64, &prot, 1) || uwl_kread(entry + 0x65, &max_prot, 1))
            break;
        if (start < last || end <= start) break;
        last = end;
        if (uwl_nregions < UWL_MAX_REGIONS) {
            uwl_regions[uwl_nregions++] = (struct uwl_region){ start, end, prot, max_prot };
        } else {
            uwl_regions_trunc = 1;
        }
        if (uwl_kread(entry + 0x08, &entry, sizeof(entry))) break;
    }
    uwl_map_ok = uwl_nregions > 0;
}

static int uwl_confirm_second(pid_t pid, unsigned long base)
{
    uint8_t buf[16];
    return !uwl_read_mem(pid, base + 0x1000, buf, sizeof(buf)) && memcmp(buf, UWL_SIG2, sizeof(UWL_SIG2)) == 0;
}

static int uwl_probe_payload(pid_t pid, unsigned long base)
{
    uint8_t hdr[32];
    return !uwl_read_mem(pid, base, hdr, 32) && memcmp(hdr, UWL_SIG1, 32) == 0 && uwl_confirm_second(pid, base);
}

static void uwl_consider(pid_t pid, unsigned long base)
{
    if (!uwl_confirm_second(pid, base)) return;
    for (int i = 0; i < uwl_nmatches; i++)
        if (uwl_matches[i] == base) return;
    if (uwl_nmatches >= UWL_MAX_MATCHES) return;
    uwl_matches[uwl_nmatches++] = base;
    if (!uwl_quiet) say("label: found NPXS40008 Hermes payload at 0x%lx", base);
}

static int uwl_is_big(const struct uwl_region *r) { return r->end - r->start >= UWL_MIN_VMA; }

static void uwl_scan_region(pid_t pid, const struct uwl_region *r)
{
    static uint8_t buf[UWL_CHUNK + 64];
    unsigned long start = r->start, end = r->end;
    if (!uwl_scan_full) {
        unsigned long a = (start & ~0xffful) + UWL_PAYLOAD_PAGE_OFF;
        if (a < start) a += 0x1000;
        for (; a + 32 <= end; a += 0x1000) {
            uint8_t hdr[32];
            uwl_scan_bytes += 32;
            if (uwl_read_mem(pid, a, hdr, 32)) { uwl_scan_errs++; continue; }
            if (memcmp(hdr, UWL_SIG1, 32) == 0) {
                int before = uwl_nmatches;
                uwl_consider(pid, a);
                if (uwl_stop_on_match && uwl_nmatches > before) { uwl_early_stopped = 1; return; }
            }
        }
        return;
    }
    for (unsigned long at = start; at < end; at += UWL_CHUNK) {
        unsigned long len = end - at;
        if (len > UWL_CHUNK + 32) len = UWL_CHUNK + 32;
        if (len < 32) break;
        uwl_scan_bytes += len;
        if (uwl_read_mem(pid, at, buf, len)) { uwl_scan_errs++; continue; }
        unsigned long lim = len - 32;
        for (unsigned long o = 0; o <= lim; o++) {
            if (buf[o] != UWL_SIG1[0]) continue;
            if (memcmp(buf + o, UWL_SIG1, 32) == 0) {
                int before = uwl_nmatches;
                uwl_consider(pid, at + o);
                if (uwl_stop_on_match && uwl_nmatches > before) { uwl_early_stopped = 1; return; }
            }
        }
    }
}

static int uwl_preflight(pid_t pid, unsigned long base, int *need_patch, int *already_target, int unpatch, int verbose)
{
    int np = 0, at = 0, bad = 0;
    for (int s = 0; s < UWL_NSITES; s++) {
        uint8_t cur[UWL_SITE_MAX];
        char hx[UWL_SITE_MAX * 2 + 1];
        if (uwl_read_mem(pid, base + uwl_sites[s].off, cur, uwl_sites[s].len)) {
            if (verbose) say("label:   PREFLIGHT READ FAIL 0x%lx %s (+0x%lx)", base, uwl_sites[s].name, uwl_sites[s].off);
            bad = 1;
            continue;
        }
        const uint8_t *want = unpatch ? uwl_sites[s].orig : uwl_sites[s].patched;
        int is_want   = memcmp(cur, want, uwl_sites[s].len) == 0;
        int is_orig   = memcmp(cur, uwl_sites[s].orig, uwl_sites[s].len) == 0;
        int is_patch  = memcmp(cur, uwl_sites[s].patched, uwl_sites[s].len) == 0;
        int is_legacy = uwl_sites[s].legacy_len == uwl_sites[s].len &&
                        memcmp(cur, uwl_sites[s].legacy, uwl_sites[s].len) == 0;
        if (is_want) {
            at++;
        } else if (is_orig || is_patch || is_legacy) {
            np++;
        } else {
            uwl_hex(hx, sizeof(hx), cur, uwl_sites[s].len);
            if (verbose) say("label:   PREFLIGHT UNEXPECTED 0x%lx %s (+0x%lx): %s", base, uwl_sites[s].name, uwl_sites[s].off, hx);
            bad = 1;
        }
    }
    if (need_patch) *need_patch = np;
    if (already_target) *already_target = at;
    return bad;
}

static int uwl_fail_find(unsigned long base)
{
    for (int i = 0; i < uwl_nfails; i++)
        if (uwl_fails[i].base == base) return i;
    return -1;
}

static int __attribute__((unused)) uwl_fail_skip(unsigned long base)
{
    int i = uwl_fail_find(base);
    return i >= 0 && uwl_mono_ms() < uwl_fails[i].next_try_ms;
}

static void uwl_fail_clear(unsigned long base)
{
    int i = uwl_fail_find(base);
    if (i >= 0) uwl_fails[i] = uwl_fails[--uwl_nfails];
}

static int uwl_fail_record(unsigned long base)
{
    int i = uwl_fail_find(base);
    if (i < 0) {
        if (uwl_nfails >= UWL_MAX_FAIL) uwl_nfails = 0;
        i = uwl_nfails++;
        uwl_fails[i] = (struct uwl_fail){ base, 0, 0 };
    }
    int first = uwl_fails[i].count == 0;
    uwl_fails[i].count++;
    long backoff = 2000L << (uwl_fails[i].count - 1 > 4 ? 4 : uwl_fails[i].count - 1);
    if (backoff > 30000) backoff = 30000;
    uwl_fails[i].next_try_ms = uwl_mono_ms() + backoff;
    return first;
}

static int uwl_apply_one(pid_t pid, unsigned long base, int unpatch)
{
    const int *ord = unpatch ? uwl_unpatch_order : uwl_patch_order;
    int log_fail = uwl_fail_find(base) < 0;
    for (int k = 0; k < UWL_NSITES; k++) {
        int s = ord[k];
        uint8_t cur[UWL_SITE_MAX];
        const uint8_t *want = unpatch ? uwl_sites[s].orig : uwl_sites[s].patched;
        if (uwl_read_mem(pid, base + uwl_sites[s].off, cur, uwl_sites[s].len)) {
            if (log_fail) say("label:   read before write failed at 0x%lx %s", base, uwl_sites[s].name);
            uwl_fail_record(base);
            return -1;
        }
        if (memcmp(cur, want, uwl_sites[s].len) == 0) continue;
        if (uwl_write_ladder(pid, base + uwl_sites[s].off, want, uwl_sites[s].len)) {
            if (log_fail)
                say("label:   WRITE FAIL 0x%lx %s (+0x%lx): mdbg=%d(e=%d) kpc=%d(e=%d)",
                    base, uwl_sites[s].name, uwl_sites[s].off,
                    uwl_last_mdbg_rc, uwl_last_mdbg_err, uwl_last_kpc_rc, uwl_last_kpc_err);
            uwl_fail_record(base);
            return -1;
        }
    }
    int ok = 1;
    for (int s = 0; s < UWL_NSITES; s++) {
        uint8_t cur[UWL_SITE_MAX];
        const uint8_t *want = unpatch ? uwl_sites[s].orig : uwl_sites[s].patched;
        if (uwl_read_mem(pid, base + uwl_sites[s].off, cur, uwl_sites[s].len) ||
            memcmp(cur, want, uwl_sites[s].len) != 0) {
            if (log_fail) say("label:   VERIFY FAIL 0x%lx %s", base, uwl_sites[s].name);
            ok = 0;
        }
    }
    if (ok) uwl_fail_clear(base);
    else    uwl_fail_record(base);
    return ok ? 0 : 1;
}

static int __attribute__((unused)) uwl_track_find(const struct uwl_track *arr, int n, unsigned long s, unsigned long e, uint8_t prot)
{
    for (int i = 0; i < n; i++)
        if (arr[i].start == s && arr[i].end == e && arr[i].prot == prot) return i;
    return -1;
}

static void __attribute__((unused)) uwl_collect_big(void)
{
    uwl_ncur = 0;
    for (int i = 0; i < uwl_nregions && uwl_ncur < UWL_MAX_BIG; i++) {
        if (!uwl_is_big(&uwl_regions[i])) continue;
        int prev = uwl_track_find(uwl_seen, uwl_nseen, uwl_regions[i].start, uwl_regions[i].end, uwl_regions[i].prot);
        uwl_cur[uwl_ncur++] = (struct uwl_track){
            uwl_regions[i].start, uwl_regions[i].end, uwl_regions[i].prot, uwl_regions[i].max_prot,
            prev >= 0 ? uwl_seen[prev].checked_ro : 0
        };
    }
}

static int __attribute__((unused)) uwl_big_changed(void)
{
    if (uwl_ncur != uwl_nseen) return 1;
    for (int i = 0; i < uwl_ncur; i++)
        if (uwl_track_find(uwl_seen, uwl_nseen, uwl_cur[i].start, uwl_cur[i].end, uwl_cur[i].prot) < 0) return 1;
    return 0;
}

static int __attribute__((unused)) uwl_base_in_rw(unsigned long base)
{
    for (int i = 0; i < uwl_nregions; i++) {
        if ((uwl_regions[i].prot & 3) != 3) continue;
        if (base >= uwl_regions[i].start && base < uwl_regions[i].end &&
            uwl_regions[i].end - base >= UWL_HBC_LEN)
            return 1;
    }
    return 0;
}

static int __attribute__((unused)) uwl_hold_find(unsigned long base)
{
    for (int i = 0; i < uwl_nheld; i++)
        if (uwl_held[i].base == base) return i;
    return -1;
}

static void __attribute__((unused)) uwl_hold_add(unsigned long base, unsigned long vs, unsigned long ve)
{
    int i = uwl_hold_find(base);
    if (i >= 0) { uwl_held[i].vstart = vs; uwl_held[i].vend = ve; return; }
    if (uwl_nheld < UWL_MAX_HOLD) uwl_held[uwl_nheld++] = (struct uwl_hold){ base, vs, ve, 0 };
}

static void __attribute__((unused)) uwl_hold_remove(int i) { uwl_held[i] = uwl_held[--uwl_nheld]; }

static int __attribute__((unused)) uwl_check_held(pid_t shell, const struct uwl_hold *h)
{
    int np, at;
    if (!uwl_probe_payload(shell, h->base)) return -1;
    if (uwl_preflight(shell, h->base, &np, &at, 0, 0)) return -2;
    return at == UWL_NSITES ? 1 : 0;
}

static int __attribute__((unused)) uwl_patch_one_match(pid_t shell, unsigned long base, unsigned long vs, unsigned long ve, const char *why)
{
    int np, at;
    if (uwl_hold_find(base) >= 0) return 1;
    if (uwl_preflight(shell, base, &np, &at, 0, 0)) {
        say("label: 0x%lx found (%s) but preflight failed; not writing", base, why);
        uwl_preflight(shell, base, &np, &at, 0, 1);
        return 0;
    }
    if (at == UWL_NSITES) {
        say("label: NPXS40008 @0x%lx (%s) already patched", base, why);
        uwl_hold_add(base, vs, ve);
        uwl_last_base = base;
        uwl_have_last = 1;
        return 1;
    }
    if (uwl_fail_skip(base)) return 0;
    long ts = uwl_mono_ms();
    if (uwl_apply_one(shell, base, 0)) return 0;
    uwl_patches++;
    say("label: PATCHED NPXS40008 @0x%lx (%s via %s): %d site(s) written in %ld ms",
        base, why, uwl_last_method, np, uwl_mono_ms() - ts);
    uwl_hold_add(base, vs, ve);
    uwl_last_base = base;
    uwl_have_last = 1;
    if (!uwl_first_notified) uwl_first_notified = 1;
    return 1;
}

static int __attribute__((unused)) uwl_scan_and_patch(pid_t shell, const struct uwl_track *t, const char *why)
{
    struct uwl_region rg = { t->start, t->end, t->prot, 0 };
    int before = uwl_nmatches, good = 0;
    uwl_scan_region(shell, &rg);
    for (int m = before; m < uwl_nmatches; m++)
        good += uwl_patch_one_match(shell, uwl_matches[m], t->start, t->end, why);
    return good;
}

static int __attribute__((unused)) uwl_fast_path(pid_t pid)
{
    if (!uwl_have_last) return 0;
    if (uwl_base_in_rw(uwl_last_base) && uwl_probe_payload(pid, uwl_last_base)) {
        if (uwl_patch_one_match(pid, uwl_last_base, 0, 0, "last-known")) return 1;
    }
    unsigned long span = 32ul * 1024 * 1024;
    unsigned long lo = uwl_last_base > span ? uwl_last_base - span : 0;
    unsigned long hi = uwl_last_base + span;
    for (int i = 0; i < uwl_nregions; i++) {
        if ((uwl_regions[i].prot & 3) != 3 || !uwl_is_big(&uwl_regions[i])) continue;
        unsigned long a0 = uwl_regions[i].start > lo ? uwl_regions[i].start : lo;
        unsigned long a1 = uwl_regions[i].end < hi ? uwl_regions[i].end : hi;
        if (a0 >= a1) continue;
        unsigned long a = (a0 & ~0xffful) + UWL_PAYLOAD_PAGE_OFF;
        if (a < a0) a += 0x1000;
        for (; a + 32 <= a1 && a < uwl_regions[i].end; a += 0x1000) {
            if (a == uwl_last_base) continue;
            if (uwl_probe_payload(pid, a) && uwl_patch_one_match(pid, a, uwl_regions[i].start, uwl_regions[i].end, "near-last-known"))
                return 1;
        }
    }
    return 0;
}

/* Stops an older standalone uw-label-patcher daemon on 127.0.0.1:9441 if one is running. */
static void uw_label_stop_legacy(void)
{
    struct sockaddr_in a;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(UWL_LEGACY_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) { close(fd); return; }
    (void)send(fd, "QUIT\n", 5, 0);
    char reply[64] = { 0 };
    struct pollfd p = { fd, POLLIN, 0 };
    if (poll(&p, 1, 1500) > 0) (void)recv(fd, reply, sizeof(reply) - 1, 0);
    close(fd);
    say("label: stopped legacy uw-label-patcher on 127.0.0.1:%d (%s)", UWL_LEGACY_PORT, reply[0] ? "replied" : "closed");
    for (int i = 0; i < 20; i++) {
        int probe = socket(AF_INET, SOCK_STREAM, 0);
        if (probe < 0) break;
        if (connect(probe, (struct sockaddr *)&a, sizeof(a)) != 0) { close(probe); break; }
        close(probe);
        usleep(100000);
    }
}

/* One periodic tick of the integrated label watcher (called every 250 ms from uw_server). */
static void __attribute__((unused)) uw_label_tick(int force_log)
{
    pid_t pid = uwl_find_shellui();
    if (pid < 0) {
        if (!uwl_missing_logged) { say("label: SceShellUI not found; waiting"); uwl_missing_logged = 1; }
        return;
    }
    uwl_missing_logged = 0;
    if (pid != uwl_shell_pid) {
        if (uwl_shell_pid >= 0) say("label: SceShellUI pid changed %d -> %d", uwl_shell_pid, pid);
        else say("label: SceShellUI pid=%d", pid);
        uwl_shell_pid = pid;
        uwl_nseen = 0;
        uwl_nheld = 0;
        force_log = 1;
    }
    uwl_walk_map(pid);
    if (!uwl_map_ok) {
        if (!uwl_map_fail_logged) { say("label: SceShellUI vm_map unreadable; waiting"); uwl_map_fail_logged = 1; }
        return;
    }
    uwl_map_fail_logged = 0;
    uwl_collect_big();
    int changed = uwl_big_changed();
    long now = uwl_mono_ms();
    int recheck_all = 0;

    for (int i = 0; i < uwl_nheld;) {
        if (!uwl_base_in_rw(uwl_held[i].base)) {
            say("label: evicted unloaded NPXS40008 @0x%lx", uwl_held[i].base);
            uwl_hold_remove(i);
            recheck_all = 1;
            continue;
        }
        i++;
    }
    if (uwl_nheld && (changed || force_log || now - uwl_last_verify >= UWL_VERIFY_MS)) {
        uwl_last_verify = now;
        for (int i = 0; i < uwl_nheld;) {
            int st = uwl_check_held(pid, &uwl_held[i]);
            if (st == 1) { i++; continue; }
            if (st == 0) {
                if (uwl_fail_skip(uwl_held[i].base)) { i++; continue; }
                long ts = uwl_mono_ms();
                if (!uwl_apply_one(pid, uwl_held[i].base, 0)) {
                    uwl_repatches++;
                    say("label: RE-PATCHED NPXS40008 @0x%lx in %ld ms", uwl_held[i].base, uwl_mono_ms() - ts);
                    i++;
                } else {
                    uwl_hold_remove(i);
                    recheck_all = 1;
                }
                continue;
            }
            if (st == -2 && !uwl_held[i].bad_logged)
                say("label: cached NPXS40008 @0x%lx has unexpected bytes; dropped", uwl_held[i].base);
            uwl_hold_remove(i);
            recheck_all = 1;
        }
    }

    int do_full = force_log || recheck_all || (uwl_nheld == 0 && now - uwl_last_full >= UWL_RESCAN_MS);
    uwl_scan_bytes = 0;
    uwl_scan_errs = 0;
    uwl_nmatches = 0;
    uwl_quiet = 1;
    if ((do_full || changed) && uwl_nheld == 0 && uwl_have_last) {
        if (uwl_fast_path(pid)) do_full = 0;
    }
    if ((do_full || changed) && uwl_nheld == 0) {
        int scanned = 0;
        uwl_stop_on_match = 1;
        uwl_early_stopped = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < uwl_ncur; i++) {
                int in_arena = uwl_cur[i].start < UWL_ARENA_END && uwl_cur[i].end > UWL_ARENA_START;
                if (in_arena != (pass == 0)) continue;
                if ((uwl_cur[i].prot & 3) != 3) continue;
                int is_new = uwl_track_find(uwl_seen, uwl_nseen, uwl_cur[i].start, uwl_cur[i].end, uwl_cur[i].prot) < 0;
                if (!do_full && !is_new) continue;
                scanned++;
                (void)uwl_scan_and_patch(pid, &uwl_cur[i], is_new ? "new VMA" : "scan");
            }
        }
        if (uwl_nmatches == 0 && uwl_nheld == 0 && !uwl_scan_full && !uwl_full_fb_done && scanned > 0) {
            uwl_full_fb_done = 1;
            uwl_scan_full = 1;
            uwl_nmatches = 0;
            for (int i = 0; i < uwl_ncur; i++) {
                if ((uwl_cur[i].prot & 3) != 3) continue;
                (void)uwl_scan_and_patch(pid, &uwl_cur[i], "full-fallback");
            }
            if (uwl_nmatches == 0) uwl_scan_full = 0;
        }
        uwl_stop_on_match = 0;
        if (uwl_nheld > 0) { uwl_last_base = uwl_held[0].base; uwl_have_last = 1; }
        if (do_full) { uwl_last_full = uwl_mono_ms(); uwl_full_scans++; }
    }
    memcpy(uwl_seen, uwl_cur, sizeof(struct uwl_track) * (size_t)uwl_ncur);
    uwl_nseen = uwl_ncur;
}


/* ======================= v3.7 label watcher (dedicated thread) =======================
 *
 * v3.6 ran the watcher as a 250 ms tick on the 9440 server thread and decided "evicted" from the
 * vm_map (uwl_base_in_rw). Its scan read 32 bytes per 4 KB page (one mdbg_copyout syscall each), and
 * kept scanning after the match, so the first patch came ~10 s after the watcher started and every
 * re-detection ~8-9 s after an "evicted".
 *
 * v3.7:
 *  - own thread, never blocked by the server, SceSysAvControl or AvSetting calls;
 *  - residency is decided only by the bytes at the candidate base (SIG1 at +0, SIG2 at +0x1000),
 *    checked every UWL_POLL_US; no vm_map walk and no eviction heuristic while a copy is held;
 *  - scans read UWL_CHUNK (1 MB) per syscall and stop at the first match;
 *  - timing diagnostics: first sighting -> patched, scan duration, poll gaps, loop cost.
 */
#include <pthread.h>

#define UWL_POLL_US        20000   /* held copy: check its bytes every 20 ms */
#define UWL_SEARCH_US      50000   /* no copy held: targeted scan cadence */
#define UWL_FULL_EVERY_MS  200     /* no copy held: full scan at most every 200 ms (chunked reads) */
#define UWL_PID_CHECK_MS   1000
#define UWL_SUMMARY_MS     60000
#define UWL_MAX_COPIES     4

struct uwl_copy {
    unsigned long base;
    long seen_ms;          /* when the signature was first seen after being absent */
    int patched;           /* all sites verified patched */
    int bad_logged;
};

static struct uwl_copy uwl_copies[UWL_MAX_COPIES];
static int uwl_ncopies;
static volatile int uwl_label_ok;          /* read by the server thread for STATUS */
static volatile int uwl_thread_started;
static long uwl_stat_polls, uwl_stat_scans, uwl_stat_full, uwl_stat_max_loop_us, uwl_stat_max_gap_ms;
static long uwl_stat_last_poll_ms, uwl_stat_summary_ms;
static unsigned long uwl_stat_scan_bytes;
static long __attribute__((unused)) uwl_last_full_scan_ms = -1000000;
static long uwl_last_pid_check_ms;
static int __attribute__((unused)) uwl_gone_logged;

static long uwl_mono_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void uwl_sleep_us(long us)
{
    struct timespec t = { us / 1000000, (us % 1000000) * 1000 };
    nanosleep(&t, NULL);
}

/* Classify one site: 0 = target (patched when patching), 1 = known other form, -1 = unexpected/unreadable. */
static int uwl_site_class(pid_t pid, unsigned long base, int s, int unpatch)
{
    uint8_t cur[UWL_SITE_MAX];
    const struct uwl_site *st = &uwl_sites[s];
    if (uwl_read_mem(pid, base + st->off, cur, st->len)) return -1;
    const uint8_t *want = unpatch ? st->orig : st->patched;
    if (memcmp(cur, want, st->len) == 0) return 0;
    if (memcmp(cur, st->orig, st->len) == 0 || memcmp(cur, st->patched, st->len) == 0) return 1;
    if (st->legacy_len == st->len && memcmp(cur, st->legacy, st->len) == 0) return 1;
    return -1;
}

/* Returns number of sites not yet at target, or -1 if any site is unexpected. */
static int uwl_copy_state(pid_t pid, unsigned long base, int unpatch)
{
    int need = 0;
    for (int s = 0; s < UWL_NSITES; s++) {
        int c = uwl_site_class(pid, base, s, unpatch);
        if (c < 0) return -1;
        need += c;
    }
    return need;
}

static const char *uwl_state_name(int need) { return need < 0 ? "unexpected" : need == 0 ? "patched" : "needs-patch"; }

/* Chunked scan of one region. Uses 1 MB reads; a chunk that fails falls back to 4 KB page reads. */
static void uwl_scan_region_fast(pid_t pid, const struct uwl_region *r)
{
    static uint8_t buf[UWL_CHUNK + 64];
    for (unsigned long at = r->start; at < r->end; at += UWL_CHUNK) {
        unsigned long len = r->end - at;
        if (len > UWL_CHUNK + 32) len = UWL_CHUNK + 32;
        if (len < 32) break;
        uwl_scan_bytes += len;
        if (uwl_read_mem(pid, at, buf, len) == 0) {
            unsigned long lim = len - 32;
            for (unsigned long o = 0; o <= lim; o++) {
                if (buf[o] != UWL_SIG1[0]) continue;
                if (memcmp(buf + o, UWL_SIG1, 32) == 0) {
                    int before = uwl_nmatches;
                    uwl_consider(pid, at + o);
                    if (uwl_stop_on_match && uwl_nmatches > before) { uwl_early_stopped = 1; return; }
                }
            }
            continue;
        }
        uwl_scan_errs++;
        unsigned long pend = at + UWL_CHUNK < r->end ? at + UWL_CHUNK : r->end;
        for (unsigned long p = at; p + 32 <= pend; p += 0x1000) {
            unsigned long plen = pend - p < 0x1000 + 32 ? pend - p : 0x1000 + 32;
            if (plen < 32) break;
            if (uwl_read_mem(pid, p, buf, plen)) { uwl_scan_errs++; continue; }
            for (unsigned long o = 0; o + 32 <= plen; o++) {
                if (buf[o] != UWL_SIG1[0]) continue;
                if (memcmp(buf + o, UWL_SIG1, 32) == 0) {
                    int before = uwl_nmatches;
                    uwl_consider(pid, p + o);
                    if (uwl_stop_on_match && uwl_nmatches > before) { uwl_early_stopped = 1; return; }
                }
            }
        }
    }
}

static int uwl_region_readable(const struct uwl_region *r) { return (r->prot & 1) != 0; }

/* Scan for NPXS40008 copies. mode 0: near last-known (+-32 MB), 1: arena, 2: everything readable. */
static int __attribute__((unused)) uwl_scan_for_copies(pid_t pid, int mode)
{
    long t0 = uwl_mono_us();
    uwl_walk_map(pid);
    if (!uwl_map_ok) return 0;
    uwl_nmatches = 0;
    uwl_scan_bytes = 0;
    uwl_scan_errs = 0;
    uwl_quiet = 1;
    uwl_stop_on_match = 0;
    unsigned long span = 32ul * 1024 * 1024;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < uwl_nregions; i++) {
            const struct uwl_region *r = &uwl_regions[i];
            if (!uwl_region_readable(r) || r->end - r->start < 0x2000) continue;
            int in_arena = r->start < UWL_ARENA_END && r->end > UWL_ARENA_START;
            if (in_arena != (pass == 0)) continue;
            struct uwl_region sub = *r;
            if (mode == 0) {
                if (!uwl_have_last) continue;
                unsigned long lo = uwl_last_base > span ? uwl_last_base - span : 0, hi = uwl_last_base + span;
                if (sub.start < lo) sub.start = lo & ~0xffful;
                if (sub.end > hi) sub.end = hi;
                if (sub.start >= sub.end) continue;
            }
            uwl_scan_region_fast(pid, &sub);
        }
        if (uwl_nmatches) break;
    }
    uwl_stat_scans++;
    uwl_stat_scan_bytes += uwl_scan_bytes;
    long dt = uwl_mono_us() - t0;
    if (uwl_nmatches || dt > 200000)
        say("label: scan(%s) found=%d in %ld.%03ld ms, %lu KB read, %d read errors",
            mode == 0 ? "near-last" : mode == 1 ? "arena" : "full", uwl_nmatches, dt / 1000, dt % 1000,
            uwl_scan_bytes / 1024, uwl_scan_errs);
    return uwl_nmatches;
}

static int uwl_copy_find(unsigned long base)
{
    for (int i = 0; i < uwl_ncopies; i++)
        if (uwl_copies[i].base == base) return i;
    return -1;
}

static void uwl_copy_add(unsigned long base, long seen_ms)
{
    if (uwl_copy_find(base) >= 0 || uwl_ncopies >= UWL_MAX_COPIES) return;
    uwl_copies[uwl_ncopies++] = (struct uwl_copy){ base, seen_ms, 0, 0 };
    uwl_last_base = base;
    uwl_have_last = 1;
}

static void uwl_copy_remove(int i)
{
    uwl_copies[i] = uwl_copies[--uwl_ncopies];
}


/* ======================= v3.8 tiered search =======================
 *
 * v3.7 read every readable byte of SceShellUI in 1 MB chunks: a full scan took 9-11 s and read
 * 2.3 GB, and while it ran the last-known base was not checked, so a reload there was missed for
 * ~10 s. Every NPXS40008 base seen on the console ends in 0x04b30 (0x20d104b30, 0x20d504b30,
 * 0x20e504b30, 0x20de04b30): the RNPSHEDR container starts at 1 MB + 0x4000 (rnps-diag-v3:
 * "container of NPXS40008 resident at 0x20d104000") and the Hermes payload is at container +0xb30
 * (NPXS40008.bin: "RNPSHEDR" at 0, u32 at +0x1c = 0xb30, SIG1 at 0xb30, SIG2 at 0x1b30).
 *
 * v3.8, every 20 ms while no copy is held:
 *  - tier "last-known": the remembered bases (up to UWL_LAST_MAX), two small reads each; also
 *    between the chunks of any scan, so no scan delays it by more than ~UWL_SLICE_US;
 *  - tier "aligned-1m": 32 bytes at every 1 MB boundary + 0x4b30 in the big regions (~1k reads);
 *  - tier "page-4k": 32 bytes at every 4 KB boundary + 0xb30, only after UWL_PAGE_AFTER_MS without
 *    a hit, sliced;
 *  - tier "full": every byte, only after UWL_FULL_AFTER_MS without a hit, sliced.
 * Every tier is tried again from the start on its next pass, so a copy mapped meanwhile is found. */

#define UWL_LAST_MAX        4
#define UWL_SLICE_US        8000     /* scan work between two last-known checks */
#define UWL_ALIGNED_OFF     0x4b30ul /* 1 MB boundary + 0x4000 (container) + 0xb30 (payload) */
#define UWL_PAGE_AFTER_MS   3000
#define UWL_FULL_AFTER_MS   8000
#define UWL_PAGE_REDO_MS    1000
#define UWL_FULL_REDO_MS    5000

static unsigned long uwl_lasts[UWL_LAST_MAX];
static int uwl_nlasts;
static long uwl_search_since_ms = -1;  /* when the search for a copy began (watcher start / signature gone) */
static int uwl_pass_tier;              /* fallback pass in progress: 0 none, 2 page-4k, 3 full */
static int uwl_pass_region;
static unsigned long uwl_pass_at;
static long uwl_pass_started_us, uwl_pass_work_us;
static unsigned long uwl_pass_bytes;
static int uwl_pass_errs;
static long uwl_next_page_ms, uwl_next_full_ms;
static long uwl_stat_last_hits, uwl_stat_aligned, uwl_stat_page, uwl_stat_fulltier, uwl_stat_aligned_passes;
static long uwl_stat_max_aligned_us;

static void uwl_remember(unsigned long base)
{
    int i;
    for (i = 0; i < uwl_nlasts; i++)
        if (uwl_lasts[i] == base) break;
    if (i == uwl_nlasts && uwl_nlasts < UWL_LAST_MAX) uwl_nlasts++;
    if (i == UWL_LAST_MAX) i = UWL_LAST_MAX - 1;
    for (; i > 0; i--) uwl_lasts[i] = uwl_lasts[i - 1];
    uwl_lasts[0] = base;
    uwl_last_base = base;
    uwl_have_last = 1;
}

static int uwl_rnpshedr_before(pid_t pid, unsigned long base)
{
    uint8_t m[8];
    if (base < UWL_PAYLOAD_PAGE_OFF || uwl_read_mem(pid, base - UWL_PAYLOAD_PAGE_OFF, m, sizeof(m))) return -1;
    return memcmp(m, "RNPSHEDR", 8) == 0;
}

/* "orig", "patched", "v3.6/legacy" or "other" for one site, read-only. */
static const char *uwl_site_form(pid_t pid, unsigned long base, int s)
{
    uint8_t cur[UWL_SITE_MAX];
    const struct uwl_site *st = &uwl_sites[s];
    if (uwl_read_mem(pid, base + st->off, cur, st->len)) return "unreadable";
    if (!memcmp(cur, st->orig, st->len)) return "orig";
    if (!memcmp(cur, st->patched, st->len)) return "patched";
    if (st->legacy_len == st->len && !memcmp(cur, st->legacy, st->len)) return "v3.6/legacy";
    return "other";
}

/* A copy was found: log the tier, the timing, the alignment and the label sites, then keep it. */
static void uwl_adopt(pid_t pid, unsigned long base, const char *tier)
{
    long seen = uwl_mono_ms();
    long since = uwl_search_since_ms >= 0 ? seen - uwl_search_since_ms : 0;
    int need = uwl_copy_state(pid, base, 0);
    int rnps = uwl_rnpshedr_before(pid, base);
    say("label: NPXS40008 signature seen @0x%lx (tier=%s), state=%s, %ld ms after the search began, "
        "base&0xfffff=0x%05lx (aligned-1m expects 0x%05lx), RNPSHEDR at base-0xb30: %s",
        base, tier, uwl_state_name(need), since, base & 0xfffff, UWL_ALIGNED_OFF,
        rnps < 0 ? "unreadable" : rnps ? "yes" : "no");
    /* Read-only: whether module 867 (#10675) has already run is not recorded in the bundle, but a
     * copy whose label sites are still original was loaded from the file and not patched before. */
    say("label:   sites at first sight: #10675 1080i=%s, #10687 +0x8f=%s, #10687 +0xa1=%s "
        "(module 867 evaluation is not visible in the bundle)",
        uwl_site_form(pid, base, 2), uwl_site_form(pid, base, 7), uwl_site_form(pid, base, 8));
    uwl_remember(base);
    uwl_copy_add(base, seen);
    uwl_search_since_ms = -1;
    uwl_pass_tier = 0;
}

/* Checks the remembered bases. 1 when one holds a copy (adopted). */
static int uwl_check_lasts(pid_t pid)
{
    for (int i = 0; i < uwl_nlasts; i++) {
        unsigned long base = uwl_lasts[i];
        if (uwl_copy_find(base) >= 0) continue;
        if (uwl_probe_payload(pid, base)) {
            uwl_stat_last_hits++;
            uwl_adopt(pid, base, "last-known");
            return 1;
        }
    }
    return 0;
}

static int uwl_region_candidate(const struct uwl_region *r)
{
    return uwl_region_readable(r) && r->end - r->start >= UWL_MIN_VMA;
}

/* Regions in scan order: the arena first, then the rest. */
static int uwl_ordered_region(int index, struct uwl_region *out)
{
    int n = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < uwl_nregions; i++) {
            const struct uwl_region *r = &uwl_regions[i];
            if (!uwl_region_candidate(r)) continue;
            int in_arena = r->start < UWL_ARENA_END && r->end > UWL_ARENA_START;
            if (in_arena != (pass == 0)) continue;
            if (n++ == index) { *out = *r; return 1; }
        }
    return 0;
}

/* Tier aligned-1m: one pass over every 1 MB boundary + 0x4b30. 1 when a copy was adopted. */
static int uwl_scan_aligned(pid_t pid)
{
    long t0 = uwl_mono_us(), slice = t0;
    unsigned long bytes = 0;
    uwl_walk_map(pid);
    if (!uwl_map_ok) return 0;
    uwl_stat_aligned_passes++;
    for (int index = 0;; index++) {
        struct uwl_region r;
        if (!uwl_ordered_region(index, &r)) break;
        unsigned long a = (r.start & ~0xffffful) + UWL_ALIGNED_OFF;
        if (a < r.start) a += 0x100000;
        for (; a + 32 <= r.end; a += 0x100000) {
            uint8_t hdr[32];
            bytes += 32;
            if (!uwl_read_mem(pid, a, hdr, 32) && !memcmp(hdr, UWL_SIG1, 32) && uwl_confirm_second(pid, a)) {
                uwl_stat_aligned++;
                uwl_stat_scan_bytes += bytes;
                uwl_adopt(pid, a, "aligned-1m");
                return 1;
            }
            long now = uwl_mono_us();
            if (now - slice >= UWL_SLICE_US) {
                slice = now;
                if (uwl_check_lasts(pid)) { uwl_stat_scan_bytes += bytes; return 1; }
            }
        }
    }
    long dt = uwl_mono_us() - t0;
    if (dt > uwl_stat_max_aligned_us) uwl_stat_max_aligned_us = dt;
    uwl_stat_scan_bytes += bytes;
    return 0;
}

static void uwl_pass_begin(pid_t pid, int tier)
{
    uwl_walk_map(pid);
    uwl_pass_tier = uwl_map_ok ? tier : 0;
    uwl_pass_region = 0;
    uwl_pass_at = 0;
    uwl_pass_started_us = uwl_mono_us();
    uwl_pass_work_us = 0;
    uwl_pass_bytes = 0;
    uwl_pass_errs = 0;
}

/* One slice of the fallback pass. 1 when a copy was adopted (by the pass or by a last-known check). */
static int uwl_pass_slice(pid_t pid)
{
    static uint8_t buf[UWL_CHUNK + 64];
    long slice = uwl_mono_us();
    const int tier = uwl_pass_tier;
    for (;;) {
        struct uwl_region r;
        if (!uwl_ordered_region(uwl_pass_region, &r)) {
            long dt = uwl_mono_us() - uwl_pass_started_us;
            uwl_stat_scans++;
            say("label: scan(%s) found=0 in %ld.%03ld ms (work %ld.%03ld ms, sliced), %lu KB read, %d read errors",
                tier == 2 ? "page-4k" : "full", dt / 1000, dt % 1000, uwl_pass_work_us / 1000, uwl_pass_work_us % 1000,
                uwl_pass_bytes / 1024, uwl_pass_errs);
            uwl_pass_tier = 0;
            if (tier == 2) uwl_next_page_ms = uwl_mono_ms() + UWL_PAGE_REDO_MS;
            else uwl_next_full_ms = uwl_mono_ms() + UWL_FULL_REDO_MS;
            return 0;
        }
        if (tier == 2) {
            if (!uwl_pass_at) {
                uwl_pass_at = (r.start & ~0xffful) + UWL_PAYLOAD_PAGE_OFF;
                if (uwl_pass_at < r.start) uwl_pass_at += 0x1000;
            }
            for (; uwl_pass_at + 32 <= r.end; uwl_pass_at += 0x1000) {
                uint8_t hdr[32];
                unsigned long a = uwl_pass_at;
                uwl_pass_bytes += 32;
                if (uwl_read_mem(pid, a, hdr, 32)) uwl_pass_errs++;
                else if (!memcmp(hdr, UWL_SIG1, 32) && uwl_confirm_second(pid, a)) {
                    uwl_stat_page++;
                    uwl_pass_tier = 0;
                    uwl_adopt(pid, a, "page-4k");
                    return 1;
                }
                long now = uwl_mono_us();
                if (now - slice >= UWL_SLICE_US) {
                    uwl_pass_work_us += now - slice;
                    uwl_pass_at += 0x1000;
                    return uwl_check_lasts(pid);
                }
            }
        } else {
            if (!uwl_pass_at) uwl_pass_at = r.start;
            while (uwl_pass_at < r.end) {
                unsigned long at = uwl_pass_at;
                unsigned long len = r.end - at;
                if (len > UWL_CHUNK + 32) len = UWL_CHUNK + 32;
                uwl_pass_at = at + UWL_CHUNK;
                if (len < 32) break;
                uwl_pass_bytes += len;
                if (uwl_read_mem(pid, at, buf, len)) {
                    uwl_pass_errs++;
                    /* a failed chunk: page by page, as v3.7 */
                    unsigned long pend = at + UWL_CHUNK < r.end ? at + UWL_CHUNK : r.end;
                    for (unsigned long p = at; p + 32 <= pend; p += 0x1000) {
                        unsigned long plen = pend - p < 0x1000 + 32 ? pend - p : 0x1000 + 32;
                        if (uwl_read_mem(pid, p, buf, plen)) { uwl_pass_errs++; continue; }
                        for (unsigned long o = 0; o + 32 <= plen; o++) {
                            if (buf[o] != UWL_SIG1[0] || memcmp(buf + o, UWL_SIG1, 32) || !uwl_confirm_second(pid, p + o)) continue;
                            uwl_stat_fulltier++;
                            uwl_pass_tier = 0;
                            uwl_adopt(pid, p + o, "full");
                            return 1;
                        }
                    }
                } else {
                    for (unsigned long o = 0; o + 32 <= len; o++) {
                        if (buf[o] != UWL_SIG1[0] || memcmp(buf + o, UWL_SIG1, 32) || !uwl_confirm_second(pid, at + o)) continue;
                        uwl_stat_fulltier++;
                        uwl_pass_tier = 0;
                        uwl_adopt(pid, at + o, "full");
                        return 1;
                    }
                }
                long now = uwl_mono_us();
                if (now - slice >= UWL_SLICE_US) {
                    uwl_pass_work_us += now - slice;
                    return uwl_check_lasts(pid);
                }
            }
        }
        uwl_pass_region++;
        uwl_pass_at = 0;
    }
}

/* Search step while no copy is held. */
static void uwl_search_step(pid_t pid)
{
    long now = uwl_mono_ms();
    if (uwl_search_since_ms < 0) uwl_search_since_ms = now;
    if (uwl_check_lasts(pid)) return;
    if (uwl_scan_aligned(pid)) return;
    now = uwl_mono_ms();
    if (uwl_pass_tier) { (void)uwl_pass_slice(pid); return; }
    long elapsed = now - uwl_search_since_ms;
    if (elapsed >= UWL_FULL_AFTER_MS && now >= uwl_next_full_ms) uwl_pass_begin(pid, 3);
    else if (elapsed >= UWL_PAGE_AFTER_MS && now >= uwl_next_page_ms) uwl_pass_begin(pid, 2);
}

/* Make one resident copy patched. Logs timing from the first sighting. */
static void uwl_service_copy(pid_t pid, struct uwl_copy *c, long now)
{
    int need = uwl_copy_state(pid, c->base, 0);
    if (need == 0) {
        if (!c->patched) {
            say("label: NPXS40008 @0x%lx already patched (v3.7 bytes), %ld ms after signature seen", c->base, now - c->seen_ms);
            c->patched = 1;
        }
        return;
    }
    if (need < 0) {
        if (!c->bad_logged) {
            int np, at;
            say("label: NPXS40008 @0x%lx has unexpected bytes; not writing", c->base);
            uwl_preflight(pid, c->base, &np, &at, 0, 1);
            c->bad_logged = 1;
        }
        c->patched = 0;
        return;
    }
    c->bad_logged = 0;
    if (uwl_fail_skip(c->base)) return;
    int was = c->patched;
    long t0 = uwl_mono_us();
    int rc = uwl_apply_one(pid, c->base, 0);
    long dt = uwl_mono_us() - t0;
    if (rc == 0) {
        uwl_patches++;
        c->patched = 1;
        if (was) uwl_repatches++;
        say("label: %s NPXS40008 @0x%lx via %s: %d site(s) needed change, write %ld.%03ld ms, %ld ms after signature seen",
            was ? "RE-PATCHED" : "PATCHED", c->base, uwl_last_method, need, dt / 1000, dt % 1000,
            uwl_mono_ms() - c->seen_ms);
    } else {
        c->patched = 0;
    }
}

static void uwl_update_ok(void)
{
    int ok = uwl_ncopies > 0;
    for (int i = 0; i < uwl_ncopies; i++)
        if (!uwl_copies[i].patched) ok = 0;
    uwl_label_ok = ok;
}

static void uwl_watch_step(void)
{
    long now = uwl_mono_ms();
    if (uwl_stat_last_poll_ms && now - uwl_stat_last_poll_ms > uwl_stat_max_gap_ms)
        uwl_stat_max_gap_ms = now - uwl_stat_last_poll_ms;
    uwl_stat_last_poll_ms = now;
    uwl_stat_polls++;

    if (uwl_shell_pid < 0 || now - uwl_last_pid_check_ms >= UWL_PID_CHECK_MS) {
        uwl_last_pid_check_ms = now;
        pid_t pid = uwl_find_shellui();
        if (pid < 0) {
            if (!uwl_missing_logged) { say("label: SceShellUI not found; waiting"); uwl_missing_logged = 1; }
            uwl_ncopies = 0;
            uwl_label_ok = 0;
            return;
        }
        uwl_missing_logged = 0;
        if (pid != uwl_shell_pid) {
            if (uwl_shell_pid >= 0) say("label: SceShellUI pid changed %d -> %d", uwl_shell_pid, pid);
            else say("label: SceShellUI pid=%d", pid);
            uwl_shell_pid = pid;
            uwl_ncopies = 0;
        }
    }
    pid_t pid = uwl_shell_pid;

    /* 1. Held copies: decide by the bytes only. */
    for (int i = 0; i < uwl_ncopies;) {
        struct uwl_copy *c = &uwl_copies[i];
        if (!uwl_probe_payload(pid, c->base)) {
            uint8_t hdr[8] = { 0 };
            int rc = uwl_read_mem(pid, c->base, hdr, sizeof(hdr));
            say("label: NPXS40008 @0x%lx signature gone (header read rc=%d bytes=%02x%02x%02x%02x%02x%02x%02x%02x); searching again",
                c->base, rc, hdr[0], hdr[1], hdr[2], hdr[3], hdr[4], hdr[5], hdr[6], hdr[7]);
            uwl_remember(c->base);
            uwl_copy_remove(i);
            uwl_search_since_ms = uwl_mono_ms();
            continue;
        }
        uwl_service_copy(pid, c, now);
        i++;
    }

    /* 2-3. Nothing held: last-known bases, then the aligned tier, then sliced fallbacks. */
    if (uwl_ncopies == 0) {
        uwl_search_step(pid);
        for (int i = 0; i < uwl_ncopies; i++) uwl_service_copy(pid, &uwl_copies[i], uwl_mono_ms());
    }
    uwl_update_ok();

    if (now - uwl_stat_summary_ms >= UWL_SUMMARY_MS) {
        if (uwl_stat_summary_ms) {
            say("label: watcher stats: polls=%ld scans=%ld full=%ld copies=%d ok=%d max_poll_gap=%ld ms max_loop=%ld.%03ld ms scan_read=%lu KB",
                uwl_stat_polls, uwl_stat_scans, uwl_stat_full, uwl_ncopies, uwl_label_ok, uwl_stat_max_gap_ms,
                uwl_stat_max_loop_us / 1000, uwl_stat_max_loop_us % 1000, uwl_stat_scan_bytes / 1024);
            say("label: watcher tiers: last_known_hits=%ld aligned_hits=%ld aligned_passes=%ld max_aligned=%ld.%03ld ms page_hits=%ld full_hits=%ld remembered=%d",
                uwl_stat_last_hits, uwl_stat_aligned, uwl_stat_aligned_passes, uwl_stat_max_aligned_us / 1000,
                uwl_stat_max_aligned_us % 1000, uwl_stat_page, uwl_stat_fulltier, uwl_nlasts);
        }
        uwl_stat_summary_ms = now;
        uwl_stat_max_gap_ms = 0;
        uwl_stat_max_loop_us = 0;
    }
}

static void *uwl_watch_thread(void *arg)
{
    (void)arg;
    say("label: watcher thread started (poll %d ms, byte-based residency, tiers last-known / aligned-1m / page-4k / full)",
        UWL_POLL_US / 1000);
    for (;;) {
        long t0 = uwl_mono_us();
        uwl_watch_step();
        long dt = uwl_mono_us() - t0;
        if (dt > uwl_stat_max_loop_us) uwl_stat_max_loop_us = dt;
        long left = UWL_POLL_US - dt;
        if (left > 0) uwl_sleep_us(left);
    }
    return NULL;
}

/* Starts the dedicated watcher thread and waits briefly for its first pass (for the startup status). */
static void __attribute__((unused)) uw_label_start(void)
{
    pthread_attr_t attr;
    pthread_t th;
    if (uwl_thread_started) return;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &attr, uwl_watch_thread, NULL);
    pthread_attr_destroy(&attr);
    if (rc) { say("label: can't start watcher thread: %d", rc); return; }
    uwl_thread_started = 1;
    for (int i = 0; i < 300 && !uwl_label_ok; i++) uwl_sleep_us(10000);
}

/* One-shot unpatch for uw-unpatcher: restores every resident NPXS40008 copy to original bytes. */
static int __attribute__((unused)) uw_label_unpatch_all(void)
{
    pid_t pid = uwl_find_shellui();
    if (pid < 0) { say("label unpatch: SceShellUI not found"); return 0; }
    uwl_walk_map(pid);
    if (!uwl_map_ok) { say("label unpatch: SceShellUI vm_map unreadable"); return 0; }
    uwl_nmatches = 0;
    uwl_quiet = 0;
    uwl_stop_on_match = 0;
    const char *tier = "aligned-1m";
    for (int index = 0;; index++) {
        struct uwl_region r;
        if (!uwl_ordered_region(index, &r)) break;
        unsigned long a = (r.start & ~0xffffful) + UWL_ALIGNED_OFF;
        if (a < r.start) a += 0x100000;
        for (; a + 32 <= r.end; a += 0x100000)
            if (uwl_probe_payload(pid, a)) uwl_consider(pid, a);
    }
    if (!uwl_nmatches) {
        tier = "page-4k";
        for (int index = 0;; index++) {
            struct uwl_region r;
            if (!uwl_ordered_region(index, &r)) break;
            unsigned long a = (r.start & ~0xffful) + UWL_PAYLOAD_PAGE_OFF;
            if (a < r.start) a += 0x1000;
            for (; a + 32 <= r.end; a += 0x1000)
                if (uwl_probe_payload(pid, a)) uwl_consider(pid, a);
        }
    }
    if (!uwl_nmatches) {
        tier = "full";
        for (int i = 0; i < uwl_nregions; i++) {
            if (!(uwl_regions[i].prot & 1) || uwl_regions[i].end - uwl_regions[i].start < 0x2000) continue;
            uwl_scan_region_fast(pid, &uwl_regions[i]);
        }
    }
    say("label unpatch: search tier=%s matches=%d", tier, uwl_nmatches);
    int restored = 0, already = 0, failed = 0;
    for (int m = 0; m < uwl_nmatches; m++) {
        unsigned long base = uwl_matches[m];
        int np, at;
        if (uwl_preflight(pid, base, &np, &at, 1, 1)) { failed++; continue; }
        if (at == UWL_NSITES) { already++; continue; }
        if (!uwl_apply_one(pid, base, 1)) restored++;
        else failed++;
    }
    say("label unpatch: matches=%d restored=%d already_orig=%d failed=%d", uwl_nmatches, restored, already, failed);
    return failed == 0;
}

#endif
