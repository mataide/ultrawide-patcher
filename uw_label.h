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
#define UWL_LEGACY_PORT      9441
#define UWL_CHUNK            0x100000ul
#define UWL_RESCAN_MS        500
#define UWL_VERIFY_MS        250
#define UWL_MAX_MATCHES      16
#define UWL_MAX_REGIONS      16384
#define UWL_MAX_BIG          256
#define UWL_MAX_HOLD         16
#define UWL_MAX_FAIL         16

#define UWL_NSITES           9
#define UWL_SITE_MAX         32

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
    /* 7: #10687 +0x8f supported branch: read a0.props.label directly */
    { "fn10687_lbl", 0x2fa0fful, 10,
      { 0x34, 0x01, 0x07, 0x08, 0x05, 0x51, 0x05, 0x01, 0x07, 0x08 },
      { 0x34, 0x01, 0x03, 0x01, 0xc5, 0x34, 0x05, 0x01, 0x00, 0xa1 }, { 0 }, 0 },
    /* 8: #10687 +0xa1 unsupported branch: read a0.props.label directly */
    { "fn10687_unsup", 0x2fa111ul, 19,
      { 0x2e, 0x01, 0x00, 0x02, 0x34, 0x02, 0x01, 0x07, 0x11, 0x34, 0x01, 0x02, 0x08, 0x05, 0x51, 0x08, 0x01, 0x02, 0x08 },
      { 0x34, 0x02, 0x03, 0x01, 0xc5, 0x34, 0x08, 0x02, 0x00, 0xa1, 0x08, 0x02, 0x02, 0x08, 0x01, 0x01, 0x08, 0x09, 0x09 }, { 0 }, 0 },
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

/* One-shot unpatch for uw-unpatcher: restores every resident NPXS40008 copy to original bytes. */
static int __attribute__((unused)) uw_label_unpatch_all(void)
{
    pid_t pid = uwl_find_shellui();
    if (pid < 0) { say("label unpatch: SceShellUI not found"); return 0; }
    uwl_walk_map(pid);
    if (!uwl_map_ok) { say("label unpatch: SceShellUI vm_map unreadable"); return 0; }
    uwl_nmatches = 0;
    uwl_quiet = 0;
    uwl_scan_full = 0;
    uwl_stop_on_match = 0;
    for (int i = 0; i < uwl_nregions; i++) {
        if ((uwl_regions[i].prot & 3) != 3 || !uwl_is_big(&uwl_regions[i])) continue;
        uwl_scan_region(pid, &uwl_regions[i]);
    }
    if (uwl_nmatches == 0) {
        uwl_scan_full = 1;
        for (int i = 0; i < uwl_nregions; i++) {
            if ((uwl_regions[i].prot & 3) != 3 || !uwl_is_big(&uwl_regions[i])) continue;
            uwl_scan_region(pid, &uwl_regions[i]);
        }
        uwl_scan_full = 0;
    }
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
