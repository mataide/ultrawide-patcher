/* uw-patcher.c  --  native ultrawide HDMI for the PS5: the SceSysAvControl patch (v3.5: five sites), and
 *                    a small local service that changes the HDMI mode for other programs
 *
 * Built twice from this one file:
 *     uw-patcher.elf     (default)      v3: patch, then stay and serve 127.0.0.1:9440
 *     uw-unpatcher.elf   (-DUNPATCH)    ask a running uw-patcher to leave, then restore all five sites
 *
 * 1. The patch (as in v2, byte for byte the same ladder and checks)
 * -----------------------------------------------------------------
 * One conditional jump inside SceSysAvControl's EDID/ultrawide filter at 0x43df40, so that the
 * ultrawide capability bytes (+0x392, +0x3b9) survive negotiation:
 *
 *     0x43e003:  75 06   jne 0x43e00b   (original, DISCARD ultrawide path)
 *          ->    EB 0C   jmp 0x43e011   (patched,  KEEP    ultrawide path)
 *
 * The KEEP path still masks: +0x392 &= 0x87 and +0x3b9 &= 0xe3. See UW-PATCHER.md for the modes
 * that leaves reachable (3440x1440@119.88 is not one of them).
 *
 * 2. The service (uw_daemon.h, UW-DAEMON-PROTOCOL.md)
 * ---------------------------------------------------
 * A title can't load libSceIpmi.sprx (0x80020063, ESDKVERSION), so it can't ask SceSysAvControl
 * for a mode itself. This payload can: it holds the libSceAvSetting client the probes used and
 * asks for what a client on 127.0.0.1 asks it for. Starting it changes no mode.
 *
 * It stays by not returning from main: the loader gave it a process of its own. fork() and
 * daemon() are not used (the SDK has stubs for them; the console may refuse).
 *
 * Write primitive (verified against ps5-payload-sdk, NOT guessed)
 * --------------------------------------------------------------
 * The patch site lives in SceSysAvControl's .text mapping:
 *     start=0x400000 end=0x4a4000  prot=0x4 (--x)  max_prot=0x0 (---)
 * i.e. execute-only, max protection = none. A userspace mprotect cannot grant
 * write here (max_prot=0x0). We therefore do NOT use kernel_mprotect /
 * kernel_set_vmem_protection at all.
 *
 * Instead we use mdbg_copyin() -- the SDK's kernel-debugger memory write.
 * From ps5-payload-sdk crt/mdbg.c, mdbg_copyin()/mdbg_copyout() both call
 * mdbg_memop(), which:
 *   1. temporarily raises our own ucred to SCE_AUTHID_COREDUMP + full caps
 *      (16x 0xff), then
 *   2. issues SYS_mdbg_call with MDBG_MEMOP_WRITE (0x13) / READ (0x12).
 * The kernel mdbg service copies through the target's PHYSICAL pages
 * (proc_rwmem-equivalent); it does NOT consult the vm_map_entry prot/max_prot
 * at all. Proof: hdmi-probe14 READ exactly these bytes (0x43dff0..0x43e048)
 * out of this same prot=0x4 / max_prot=0x0 mapping with mdbg_copyout and every
 * check PASSed. mdbg_copyin is the identical path with memop=WRITE, so the
 * 2-byte write succeeds on the execute-only page with no protection change and
 * nothing to restore. This is exactly how a debugger writes a breakpoint into
 * read-only/exec-only text.
 */
#include "uw_hdmi_client.h"
#ifndef UNPATCH
#include "uw_daemon.h"
#endif

#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>

#include <pthread.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>

/* v3.10: kernel-memory calls are serialized by uw_kmem.h, linked with -Wl,--wrap (build-uw-patcher.sh) */
#include "uw_kmem.h"

#define TARGET      "SceSysAvControl.elf"
#define TESTED_FW   0x13400002u
#define FW_MAJOR    0x13u           /* v3.5: every 13.xx is tried, see anchors[] */
#define REPORT_URL  "github.com/mataide/ultrawide-patcher/issues"
#define VERSION     "v3.15"

#ifdef UNPATCH
#  define OUT  "/data/pc5-uw-unpatcher"
#  define TOOL "uw-unpatcher"
#else
#  define OUT  "/data/pc5-uw-patcher"
#  define TOOL "uw-patcher"
#  define LOG_DIR "/data/uw-patcher"
#  define LOG LOG_DIR "/uw-patcher.log"
#endif

/* SceSysAvControl .text, firmware 0x13400002, load base 0x400000. */
#define TEXT_START        0x43dff0ul
#define TEXT_END          0x43e048ul            /* inclusive */
#define TEXT_LEN          (TEXT_END - TEXT_START + 1)   /* 0x59 = 89 bytes */
#define PATCH_SITE        0x43e003ul
#define PATCH_OFF         (PATCH_SITE - TEXT_START)      /* 0x13 */

#define TEXT_MAP_START    0x400000ul
#define TEXT_MAP_END      0x4a4000ul
#define RODATA_MAP_START  0x4a4000ul
#define RODATA_MAP_END    0x4e4000ul

/* AvManager pre-state (read-only, informational). */
#define AVMGR_VA          0x4e8998ul
#define AVMGR_DUMP_LEN    0x9000ul
#define AVMGR_REQ_APPID   0x8340ul   /* VideoRequestManager: owner appId */
#define AVMGR_REQ_COUNT   0x8344ul   /* VideoRequestManager: stored request count */
#define AVMGR_OWNER       0x8348ul   /* VideoRequestManager: owner pid (0xffffffff = system) */
#define AVMGR_REQ_SLOT0   0x834cul   /* VideoRequestManager: 4 request slots, stride 0xb4 */
#define AVMGR_REQ_SLOT1   0x8400ul
#define AVMGR_REQ_SLOT2   0x84b4ul
#define AVMGR_REQ_SLOT3   0x8568ul
#define AVMGR_REQ_DIRTY   0x861cul
#define AVMGR_MON_ORIG    0x3720ul   /* monitor-info as reported by the kernel */
#define AVMGR_MON_USED    0x3b20ul   /* filtered copy mode negotiation reads   */
#define AVMGR_FLAGS       0x36e0ul
#define FLAGS_LEN         0x20ul
#define MON_CAP_392       0x392ul
#define CAP_UW1440_60     0x04u

/* Original and patched 2-byte opcodes at 0x43e003. */
static const uint8_t ORIG_BYTES[2]    = { 0x75, 0x06 };  /* jne 0x43e00b */
static const uint8_t PATCHED_BYTES[2] = { 0xeb, 0x0c };  /* jmp 0x43e011 */

#ifdef UNPATCH
#  define FROM_BYTES PATCHED_BYTES   /* EB 0C */
#  define TO_BYTES   ORIG_BYTES      /* 75 06 */
#  define ALREADY_MSG   "ALREADY_ORIGINAL"
#else
#  define FROM_BYTES ORIG_BYTES      /* 75 06 */
#  define TO_BYTES   PATCHED_BYTES   /* EB 0C */
#  define ALREADY_MSG   "ALREADY_PATCHED"
#endif

/* Context bytes that MUST surround the patch site verbatim (UW-DRIVER-DESIGN
 * s.2.1). If these differ we are not looking at the function we think we are,
 * so we abort without writing. */
static const uint8_t CTX_BEFORE[] = {           /* 0x43dff8..0x43e002 (11) */
    0x49, 0x8b, 0x87, 0x00, 0x10, 0x00, 0x00, 0x80, 0x78, 0x01, 0x00
};
static const uint8_t CTX_AFTER[] = {            /* 0x43e005..0x43e010 (12) */
    0x80, 0x78, 0x03, 0x00, 0x74, 0x30, 0x80, 0x78, 0x11, 0x00, 0x74, 0x2a
};
#define CTX_BEFORE_OFF  (0x43dff8ul - TEXT_START)   /* 0x08 */
#define CTX_AFTER_OFF   (0x43e005ul - TEXT_START)   /* 0x15 */

/* v3.2 sites 2 and 3. Each window holds the changed byte and the context around it.
 * A context byte is checked only when it is not the changed byte, so the check
 * passes whether the site is original or already patched. */
#define SITE2_VA     0x43fcb0ul
#define SITE2_LEN    0x25ul                 /* 0x43fcb0..0x43fcd4 */
#define SITE2_AT     0x43fcc8ul
#define SITE3_VA     0x433c48ul
#define SITE3_LEN    0x25ul                 /* 0x433c48..0x433c6c */
#define SITE3_AT     0x433c5cul

static const uint8_t SITE2_ORIG[1]    = { 0xf3 };
static const uint8_t SITE2_PATCHED[1] = { 0xf7 };
static const uint8_t SITE2_CTX[SITE2_LEN] = {   /* 0x43fcb0..0x43fcd4, site byte at +0x18 */
    0x48, 0x0f, 0xba, 0xe2, 0x2f, 0x0f, 0x83, 0xc5, 0xfe, 0xff, 0xff, 0x80, 0xa6, 0x6f, 0x03, 0x00,
    0x00, 0x39, 0x80, 0xa6, 0x92, 0x03, 0x00, 0x00, 0xf3, 0x80, 0xa6, 0xb9, 0x03, 0x00, 0x00, 0xf3,
    0x48, 0x0f, 0xba, 0xe2, 0x2e
};
static const uint8_t SITE3_ORIG[1]    = { 0x00 };
static const uint8_t SITE3_PATCHED[1] = { 0x02 };
static const uint8_t SITE3_CTX[SITE3_LEN] = {   /* 0x433c48..0x433c6c, site byte at +0x14 */
    0x48, 0x89, 0xc8, 0x48, 0x83, 0xc8, 0x04, 0x45, 0x84, 0xc0, 0x48, 0x0f, 0x45, 0xc1, 0x48, 0x89,
    0xc1, 0x48, 0x81, 0xc9, 0x00, 0x00, 0x04, 0x00, 0x40, 0x84, 0xf6, 0x48, 0x0f, 0x45, 0xc8, 0x89,
    0xf8, 0x48, 0x89, 0x0a, 0xc3
};

/* v3.14: Settings > 1080i (labeled "3440x1440" by uw_label.h) sends 3440x1440@59.94 (mode 81)
 * when the monitor offers it, leaving 1440p (v_mode=6) completely untouched (native 2560x1440).
 *
 * Site 5, the hook: jump-table entry jt[1] at 0x4d41b8 (.rodata, 4-byte aligned relative offset
 *   from 0x4d41b4 used by 0x42c9e2..0x42c9f0): -0xa7700 (0x42cab4) -> -0x38e30 (0x49b384).
 *   Because 0x42cab4..0x42cad2 is never modified and 0x4d41b8 is an aligned 4-byte write, the
 *   hook is atomic on x86-64 and safe to install even while v_mode=1 is active.
 * Site 4, the cave: 49-byte trampoline (+ 1 int3 pad byte = 50 bytes, matching v3.6-v3.12 length)
 *   inside the 60 int3 bytes at 0x49b384..0x49b3bf:
 *
 *   49b384  test byte [rsi-0x6e], 4      rsi = monitor copy in use (AvManager+0x3b20);
 *                                        -0x6e = 0x3720 + 0x392 - 0x3b20: the offered capabilities
 *   49b38b  jne  49b392
 *   49b38d  jmp  42cab4                  no 21:9: unmodified original 1080i arm
 *   49b392  movabs r8, 0xffff02ffffff00ff  replayed prefix from 0x42cab4
 *   49b39c  and  r10, r8                   replayed prefix from 0x42cabe
 *   49b39f  movabs r8, 0x1100000003      21:9: res=0x11, ref=3
 *   49b3a9  or   r10, 0x5100             mode 81 (0x51)
 *   49b3b0  jmp  42cad2                  original store and continue */
#define CAVE_VA     0x49b374ul
#define CAVE_WIN    0x5cul                  /* 0x49b374..0x49b3cf */
#define CAVE_AT     0x49b384ul
#define CAVE_LEN    50
#define HOOK_VA     0x4d41a8ul
#define HOOK_WIN    0x30ul                  /* 0x4d41a8..0x4d41d7 (.rodata jump table) */
#define HOOK_AT     0x4d41b8ul              /* jt[1], 4-byte aligned */
#define HOOK_LEN    4

/* Legacy v3.3-v3.5 hook at 0x42c41d (1440p): restored automatically if found still in RAM. */
#define LEGACY_HOOK_AT  0x42c41dul
#define LEGACY_HOOK_LEN 7
#define LEGACY_CAVE_LEN 58
static const uint8_t LEGACY_HOOK_ORIG[LEGACY_HOOK_LEN]    = { 0x48, 0x8d, 0x0d, 0xd4, 0x7f, 0x0a, 0x00 };
static const uint8_t LEGACY_HOOK_PATCHED[LEGACY_HOOK_LEN] = { 0xe9, 0x62, 0xef, 0x06, 0x00, 0x66, 0x90 };

/* Legacy v3.6-v3.12 10-byte inline hook at 0x42cac1: migrated/unpatched automatically if found. */
#define LEGACY_1080I_AT  0x42cac1ul
#define LEGACY_1080I_LEN 10
static const uint8_t LEGACY_1080I_ORIG[LEGACY_1080I_LEN] = {
    0x49, 0xb8, 0x03, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x00
};
static const uint8_t LEGACY_1080I_PATCHED[LEGACY_1080I_LEN] = {
    0xe9, 0xbe, 0xe8, 0x06, 0x00, 0x0f, 0x1f, 0x44, 0x00, 0x00
};

static const uint8_t CAVE_PATCHED[CAVE_LEN] = {
    0xf6, 0x86, 0x92, 0xff, 0xff, 0xff, 0x04, 0x75, 0x05, 0xe9, 0x22, 0x17, 0xf9, 0xff, 0x49, 0xb8,
    0xff, 0x00, 0xff, 0xff, 0xff, 0x02, 0xff, 0xff, 0x4d, 0x21, 0xc2, 0x49, 0xb8, 0x03, 0x00, 0x00,
    0x00, 0x11, 0x00, 0x00, 0x00, 0x49, 0x81, 0xca, 0x00, 0x51, 0x00, 0x00, 0xe9, 0x1d, 0x17, 0xf9,
    0xff, 0xcc,
};
/* v3.12 cave (offered check, old 0x42cac1 target). Recognized for live upgrade / unpatch. */
static const uint8_t CAVE_V312[CAVE_LEN] = {
    0xf6, 0x86, 0x92, 0xff, 0xff, 0xff, 0x04, 0x75, 0x13, 0x49, 0xb8, 0x03, 0x00, 0x00, 0x00, 0x0a,
    0x00, 0x00, 0x00, 0x49, 0x81, 0xca, 0x00, 0x04, 0x00, 0x00, 0xeb, 0x11, 0x49, 0xb8, 0x03, 0x00,
    0x00, 0x00, 0x11, 0x00, 0x00, 0x00, 0x49, 0x81, 0xca, 0x00, 0x51, 0x00, 0x00, 0xe9, 0x1c, 0x17,
    0xf9, 0xff,
};
/* v3.6-v3.11 cave (in-use check, old 0x42cac1 target). Recognized for live upgrade / unpatch. */
static const uint8_t CAVE_PREV[CAVE_LEN] = {
    0xf6, 0x86, 0x92, 0x03, 0x00, 0x00, 0x04, 0x75, 0x13, 0x49, 0xb8, 0x03, 0x00, 0x00, 0x00, 0x0a,
    0x00, 0x00, 0x00, 0x49, 0x81, 0xca, 0x00, 0x04, 0x00, 0x00, 0xeb, 0x11, 0x49, 0xb8, 0x03, 0x00,
    0x00, 0x00, 0x11, 0x00, 0x00, 0x00, 0x49, 0x81, 0xca, 0x00, 0x51, 0x00, 0x00, 0xe9, 0x1c, 0x17,
    0xf9, 0xff,
};
static const uint8_t CAVE_CTX[CAVE_WIN] = {     /* site at +0x10, then 10 cc and the next function */
    0x74, 0xf9, 0x48, 0xff, 0xc0, 0x48, 0xff, 0xca, 0x74, 0xbd, 0x39, 0xf8, 0x75, 0xef, 0xeb, 0xbc,
    0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0xf0, 0x48, 0x01, 0xd0, 0x72, 0x1c, 0x48, 0x39, 0xc5, 0x73,
};
static const uint8_t HOOK_PATCHED[HOOK_LEN] = { 0xd0, 0x71, 0xfc, 0xff };
static const uint8_t HOOK_CTX[HOOK_WIN] = {     /* site at +0x10 (0x4d41b8) */
    0x5b, 0x85, 0xf5, 0xff, 0x7f, 0x85, 0xf5, 0xff, 0xa9, 0x85, 0xf5, 0xff, 0x3f, 0x88, 0xf5, 0xff,
    0x00, 0x89, 0xf5, 0xff, 0xe0, 0x88, 0xf5, 0xff, 0x45, 0x89, 0xf5, 0xff, 0xb7, 0x88, 0xf5, 0xff,
    0xb7, 0x88, 0xf5, 0xff, 0x8b, 0x89, 0xf5, 0xff, 0x0f, 0x8d, 0xf5, 0xff, 0x0f, 0x8d, 0xf5, 0xff,
};

/* The settings SceSysAvControl works with (AvManager+0x29b0, its field +0x280 and so on). The
 * table before them at +0x29b0..+0x2c2f holds the registry defaults, not the current values. */
#define AVMGR_V_MODE          0x2c30ul  /* 0 1080p, 1 1080i, 2 720p, 4 2160p, 6 1440p, 19 automatic */
#define AVMGR_V_COLOR_DEPTH   0x2c38ul
#define AVMGR_V_HDR           0x2c44ul
#define AVMGR_1440P_CONFIRMED 0x2cb0ul
#define V_MODE_1080I          1
#define V_MODE_1440P          6

extern unsigned long KERNEL_OFFSET_VMSPACE_P_ROOT;
/* KERNEL_OFFSET_PROC_P_VMSPACE comes from <ps5/kernel.h> as const off_t. */

/* v3.5: every other address and field this tool relies on, as code of firmware 0x13400002 that uses it
 * (FNV-1a of the bytes). A 13.xx other than the tested one must have all of them, besides the bytes
 * around the five sites, or nothing is written and no mode is changed: the cave jumps to 0x42c44d and
 * 0x42c521, and v_mode decides whether the hook may be written. None of them overlaps a site. */
#define ANCHOR_MAX 0x100
static const struct { unsigned long va; unsigned len; uint64_t hash; const char *what; } anchors[] = {
    { 0x42c9b0ul, 0x100, 0x48bbec114f1df904ull, "1080i switch, before the hook" },
    { 0x42cae2ul, 0xb4, 0x592b0d2d06533db8ull, "1080i switch, after the hook" },
    { 0x4007f0ul, 0x07, 0x72893b50461d84d5ull, "AvManager address" },
    { 0x400e9aul, 0x07, 0x8dba0fce42210eceull, "monitor as reported +0x3720" },
    { 0x40bfa1ul, 0x0d, 0xb7dd15b1b72c1008ull, "1440p confirmed +0x2cb0, monitor in use +0x3b20" },
    { 0x40c512ul, 0x06, 0x0099ef1f81be306eull, "owner +0x8348" },
    { 0x40c8fbul, 0x06, 0x09141399f9d2031full, "resolution setting +0x2c30" },
    { 0x40d381ul, 0x17, 0x7ecc982a8ebbe834ull, "HDMI mode in use +0x4db8, +0x4e24" },
};
enum { ANCHORS = sizeof(anchors) / sizeof(anchors[0]) };

typedef struct { char unused[45]; char message[3075]; } notify_t;
int sceKernelSendNotificationRequest(int, notify_t *, size_t, int);

static FILE *logfile;
static pthread_mutex_t say_lock = PTHREAD_MUTEX_INITIALIZER; /* v3.7: label watcher thread logs too */
static pid_t target_pid = -1;
static uint32_t fw;
static int layout_ok;       /* set by apply_patch: the code is that of the tested firmware everywhere it matters */

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

__attribute__((format(printf, 1, 2))) static void say(const char *fmt, ...)
{
    va_list args;
    pthread_mutex_lock(&say_lock);
    if (logfile) {
        fprintf(logfile, "[%8ld ms] ", now_ms());
        va_start(args, fmt);
        vfprintf(logfile, fmt, args);
        va_end(args);
        fputc('\n', logfile);
        fflush(logfile);
        fsync(fileno(logfile));
    }
    pthread_mutex_unlock(&say_lock);
}

static void notify(const char *text)
{
    notify_t request = { 0 };
    snprintf(request.message, sizeof(request.message), "%s", text);
    sceKernelSendNotificationRequest(0, &request, sizeof(request), 0);
}

#include "uw_label.h"
#include "uw_ui.h"

static void sync_file(FILE *f)
{
    if (f) { fflush(f); fsync(fileno(f)); }
}

static int write_file(const char *path, const uint8_t *buf, unsigned long len)
{
    FILE *f = fopen(path, "wb");
    if (!f) { say("    can't create %s errno=%d", path, errno); return -1; }
    fwrite(buf, 1, len, f);
    sync_file(f);
    fclose(f);
    return 0;
}

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, sizeof(v)); return v; }

static int word(unsigned long addr, unsigned long *val)
{
    return kernel_copyout((intptr_t)addr, val, sizeof(*val));
}

/* Read-only copy out of the target. Uses mdbg (the debugger physical-page
 * path), which can read the execute-only .text mapping. */
static int t_copyout(pid_t pid, unsigned long va, void *buf, size_t len)
{
    return mdbg_copyout(pid, (intptr_t)va, buf, len);
}

static unsigned long read_mem(pid_t pid, unsigned long va, uint8_t *buf, unsigned long len)
{
    const unsigned long CHUNK = 0x4000ul;
    unsigned long failed = 0;
    for (unsigned long done = 0; done < len; done += CHUNK) {
        unsigned long n = len - done < CHUNK ? len - done : CHUNK;
        memset(buf + done, 0xa5, n);
        if (t_copyout(pid, va + done, buf + done, n)) failed++;
    }
    return failed;
}

static uint64_t fnv1a(const uint8_t *bytes, size_t len)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < len; i++) hash = (hash ^ bytes[i]) * 0x100000001b3ull;
    return hash;
}

/* One bit per anchor that is there. */
static unsigned check_anchors(void)
{
    unsigned found = 0;
    for (int i = 0; i < ANCHORS; i++) {
        uint8_t now[ANCHOR_MAX];
        if (!read_mem(target_pid, anchors[i].va, now, anchors[i].len) && fnv1a(now, anchors[i].len) == anchors[i].hash)
            found |= 1u << i;
    }
    return found;
}

/* ---- vm_map_entry covering 0x43e000 --------------------------------------
 * FreeBSD 11 layout (same offsets probe12/13/14 used): next +0x08, left +0x10,
 * start +0x20, end +0x28, protection +0x64, max_protection +0x65. */
struct mapinfo {
    int found;
    unsigned long start, end;
    uint8_t prot, max_prot;
};

static void walk_map(pid_t pid, unsigned long target_va, struct mapinfo *mi)
{
    unsigned long vmspace = 0, entry = 0, left = 0, last = 0;
    intptr_t proc = kernel_get_proc(pid);
    memset(mi, 0, sizeof(*mi));
    if (!proc ||
        word((unsigned long)proc + (unsigned long)KERNEL_OFFSET_PROC_P_VMSPACE, &vmspace) ||
        word(vmspace + KERNEL_OFFSET_VMSPACE_P_ROOT, &entry) || !entry)
        return;
    for (int depth = 0; depth < 4096 && !word(entry + 0x10, &left) && left; depth++)
        entry = left;
    for (int count = 0; count < 4096 && entry; count++) {
        unsigned long start = 0, end = 0;
        uint8_t prot = 0, max_prot = 0;
        if (word(entry + 0x20, &start) || word(entry + 0x28, &end) ||
            kernel_copyout((intptr_t)(entry + 0x64), &prot, sizeof(prot)) ||
            kernel_copyout((intptr_t)(entry + 0x65), &max_prot, sizeof(max_prot)))
            break;
        if (start < last || end <= start) break;
        last = end;
        if (target_va >= start && target_va < end) {
            mi->found = 1;
            mi->start = start;
            mi->end = end;
            mi->prot = prot;
            mi->max_prot = max_prot;
            return;
        }
        if (word(entry + 0x08, &entry)) break;
    }
}

static void find_target(void)
{
    target_pid = -1;
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t size = 0;
    uint8_t *procs;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) || !(procs = malloc(size += size / 4)) ||
        sysctl(mib, 4, procs, &size, NULL, 0)) {
        say("processes not listed, errno=%d", errno);
        return;
    }
    for (uint8_t *at = procs; at < procs + size;) {
        struct kinfo_proc *proc = (struct kinfo_proc *)at;
        if (proc->ki_structsize <= 0) break;
        at += proc->ki_structsize;
        if (!strcmp(proc->ki_comm, TARGET) || !strcmp(proc->ki_comm, "SceSysAvControl")) {
            target_pid = proc->ki_pid;
            break;
        }
    }
    free(procs);
}

#ifndef UNPATCH
/* 1 if pid is currently in the kernel process table, 0 if dead, -1 if sysctl failed. */
static int pid_is_alive(pid_t pid)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t size = 0;
    uint8_t *procs;
    int alive = 0;
    if (pid <= 0) return 0;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) || !(procs = malloc(size += size / 4)) ||
        sysctl(mib, 4, procs, &size, NULL, 0))
        return -1;
    for (uint8_t *at = procs; at < procs + size;) {
        struct kinfo_proc *proc = (struct kinfo_proc *)at;
        if (proc->ki_structsize <= 0) break;
        at += proc->ki_structsize;
        if (proc->ki_pid == pid) { alive = 1; break; }
    }
    free(procs);
    return alive;
}
#endif

/* Write len bytes at addr with the v2 ladder:
 *   1) kernel_proc_copyin() directly
 *   2) kernel_mprotect(page, RWX) + kernel_proc_copyin / mdbg_copyin,
 *      always restoring the original page protection afterward.
 * Returns 0 when the write reported success. */
static int write_bytes(unsigned long addr, const uint8_t *nb, size_t len, const struct mapinfo *mi)
{
    const char *used_method = "none";
    int wr;

    errno = 0;
    wr = kernel_proc_copyin(target_pid, nb, (intptr_t)addr, len);
    say("  0x%lx step1 kernel_proc_copyin -> %d (errno=%d)", addr, wr, errno);
    if (wr == 0) {
        used_method = "kernel_proc_copyin";
    } else {
        intptr_t page = (intptr_t)(addr & ~0x3ffful);
        int orig_prot = kernel_get_vmem_protection(target_pid, page, 0x4000);
        say("  0x%lx step2 orig_prot=0x%x (mi.prot=0x%x)", addr, orig_prot, mi->prot);
        errno = 0;
        int mp = kernel_mprotect(target_pid, page, 0x4000, 7);
        say("  0x%lx step2 kernel_mprotect(RWX) -> %d (errno=%d)", addr, mp, errno);
        if (mp == 0) {
            errno = 0;
            wr = kernel_proc_copyin(target_pid, nb, (intptr_t)addr, len);
            say("  0x%lx step2a kernel_proc_copyin -> %d (errno=%d)", addr, wr, errno);
            if (wr == 0) {
                used_method = "kernel_mprotect+kernel_proc_copyin";
            } else {
                errno = 0;
                wr = mdbg_copyin(target_pid, nb, (intptr_t)addr, len);
                say("  0x%lx step2b mdbg_copyin -> %d (errno=%d)", addr, wr, errno);
                if (wr == 0) used_method = "kernel_mprotect+mdbg_copyin";
            }
            int restore_p = (orig_prot >= 0) ? orig_prot : (int)mi->prot;
            errno = 0;
            int mp2 = kernel_mprotect(target_pid, page, 0x4000, restore_p);
            say("  0x%lx step2 restore kernel_mprotect(0x%x) -> %d (errno=%d)", addr, restore_p, mp2, errno);
        }
    }
    say("  0x%lx write result: wr=%d method=%s", addr, wr, used_method);
    return wr;
}

enum { CAVE = 3, HOOK = 4, SITES = 5, SITE_WIN_MAX = 0x60 };
_Static_assert(TEXT_LEN <= SITE_WIN_MAX && CAVE_WIN <= SITE_WIN_MAX && HOOK_WIN <= SITE_WIN_MAX, "site windows");

/* Set by apply_patch: the 1440p menu hook was left out because 1440p is selected. */
static int menu_skipped;

struct site {
    unsigned long addr;
    unsigned len;
    unsigned long win_va;
    unsigned long win_len;
    const uint8_t *orig;
    const uint8_t *patched;
    const uint8_t *ctx;         /* expected window; NULL for site 1, checked separately */
    unsigned long site_off;
    uint8_t pre[SITE_WIN_MAX];
    uint8_t post[SITE_WIN_MAX];
    int have;
    int is_orig, is_patched;
    int wrote;
};

static int window_ctx_ok(const struct site *st)
{
    if (!st->have || !st->ctx) return 0;
    for (unsigned long i = 0; i < st->win_len; i++) {
        if (i >= st->site_off && i < st->site_off + st->len) continue;
        if (st->pre[i] != st->ctx[i]) return 0;
    }
    return 1;
}

/* What this tool wants site k to be. */
static const uint8_t *site_target(const struct site *st)
{
#ifdef UNPATCH
    return st->orig;
#else
    return st->patched;
#endif
}

/* 1: the len bytes at st->addr are exactly want, read back from the target now. */
static int site_is(const struct site *st, const uint8_t *want)
{
    uint8_t now[SITE_WIN_MAX];
    return !read_mem(target_pid, st->addr, now, st->len) && !memcmp(now, want, st->len);
}

/* Writes one site and reads it back before the next one is touched. 0: it is in place. */
static int write_site(struct site *st, const struct mapinfo *mi)
{
    const uint8_t *to = site_target(st);
    int bad;

    say("  site 0x%lx writing %u byte(s)", st->addr, st->len);
    bad = write_bytes(st->addr, to, st->len, mi);
    st->wrote = 1;                  /* a write that failed may still have changed bytes */
    if (!site_is(st, to)) bad = 1;
    say("  site 0x%lx readback %s", st->addr, bad ? "FAILED" : "ok");
    return bad;
}

#ifndef UNPATCH
/* The resolution chosen in Settings, as SceSysAvControl holds it now; -1 when it can't be read. */
static int read_v_mode(void)
{
    uint8_t raw[4];
    return read_mem(target_pid, AVMGR_VA + AVMGR_V_MODE, raw, sizeof(raw)) ? -1 : (int)rd32(raw);
}

/* A half-written cave or hook must not stay: put the original bytes back. */
static void roll_back(struct site *st, const struct mapinfo *mi)
{
    int bad = write_bytes(st->addr, st->orig, st->len, mi) || !site_is(st, st->orig);
    say("  site 0x%lx rolled back to the original bytes: %s", st->addr, bad ? "FAILED, reboot the PS5" : "ok");
}
#endif

/* The writes and every check around them. 1: the sites are as this tool wants them (for the
 * patcher also when only the 1440p menu hook was left out because 1440p is selected).
 * Nothing is written unless firmware, process, mapping, AvManager and the context of all
 * five sites match, and every site holds either its original or its patched bytes.
 * On a 13.xx that is not the tested one, all of anchors[] must match too.
 *
 * Order. Patch: 1, 2, 3, cave, hook: the hook never points at a cave that isn't there.
 * Unpatch: hook, cave, 1, 2, 3: the cave is only wiped once nothing jumps to it. */
static int apply_patch(void)
{
    struct mapinfo mi = { 0 }, mi_ro = { 0 };
    static uint8_t avbuf[AVMGR_DUMP_LEN];
    int have_av = 0, map_ok = 0, ro_map_ok = 0, legacy_1080i_live = 0;
    uint32_t owner = 0;
    uint8_t cap_orig = 0, cap_used = 0;
    int wrote_any = 0, overall_pass = 0;
    int v_mode = -1, confirmed = -1;
    const char *verdict = "ABORTED";
#ifdef UNPATCH
    static const int order[SITES] = { HOOK, CAVE, 0, 1, 2 };
#else
    static const int order[SITES] = { 0, 1, 2, CAVE, HOOK };
#endif

    struct site sites[SITES] = {
        { .addr = PATCH_SITE, .len = 2, .win_va = TEXT_START, .win_len = TEXT_LEN,
          .orig = ORIG_BYTES, .patched = PATCHED_BYTES, .ctx = NULL, .site_off = PATCH_OFF },
        { .addr = SITE2_AT, .len = 1, .win_va = SITE2_VA, .win_len = SITE2_LEN,
          .orig = SITE2_ORIG, .patched = SITE2_PATCHED, .ctx = SITE2_CTX, .site_off = SITE2_AT - SITE2_VA },
        { .addr = SITE3_AT, .len = 1, .win_va = SITE3_VA, .win_len = SITE3_LEN,
          .orig = SITE3_ORIG, .patched = SITE3_PATCHED, .ctx = SITE3_CTX, .site_off = SITE3_AT - SITE3_VA },
        { .addr = CAVE_AT, .len = CAVE_LEN, .win_va = CAVE_VA, .win_len = CAVE_WIN,
          .orig = CAVE_CTX + (CAVE_AT - CAVE_VA), .patched = CAVE_PATCHED, .ctx = CAVE_CTX, .site_off = CAVE_AT - CAVE_VA },
        { .addr = HOOK_AT, .len = HOOK_LEN, .win_va = HOOK_VA, .win_len = HOOK_WIN,
          .orig = HOOK_CTX + (HOOK_AT - HOOK_VA), .patched = HOOK_PATCHED, .ctx = HOOK_CTX, .site_off = HOOK_AT - HOOK_VA },
    };

    menu_skipped = 0;
    mkdir(OUT, 0777);
    fw = kernel_get_fw_version();
    int fw_ok = (fw >> 24 == FW_MAJOR), tested = (fw == TESTED_FW);
    layout_ok = 0;

    find_target();
    int pid_ok = (target_pid >= 0);
    if (pid_ok) say("found " TARGET " pid=%d", target_pid);
    else        say(TARGET " not found");

    if (pid_ok) {
        walk_map(target_pid, PATCH_SITE, &mi);
        walk_map(target_pid, HOOK_AT, &mi_ro);
        map_ok = mi.found;
        ro_map_ok = mi_ro.found;
        /* If an older v3.3-v3.5 1440p hook is still in RAM at 0x42c41d, restore it and clear the
         * old 58-byte cave before preflight so upgrading from v3.5 works without a reboot. */
        uint8_t leg[LEGACY_HOOK_LEN];
        if (map_ok && mi.start == TEXT_MAP_START && mi.end == TEXT_MAP_END &&
            !read_mem(target_pid, LEGACY_HOOK_AT, leg, sizeof(leg)) &&
            !memcmp(leg, LEGACY_HOOK_PATCHED, sizeof(leg))) {
            say("legacy v3.3-v3.5 1440p hook found at 0x%lx: restoring original bytes", LEGACY_HOOK_AT);
            if (!write_bytes(LEGACY_HOOK_AT, LEGACY_HOOK_ORIG, sizeof(LEGACY_HOOK_ORIG), &mi)) {
                usleep(200000);
                uint8_t cc[LEGACY_CAVE_LEN];
                memset(cc, 0xcc, sizeof(cc));
                (void)write_bytes(CAVE_AT, cc, sizeof(cc), &mi);
            }
        }
        /* If an older v3.6-v3.12 10-byte inline hook is still in RAM at 0x42cac1, restore it when
         * safe (unpatcher always; patcher when v_mode != 1) before migrating to the jt[1] hook. */
        uint8_t leg1080[LEGACY_1080I_LEN];
        if (map_ok && mi.start == TEXT_MAP_START && mi.end == TEXT_MAP_END &&
            !read_mem(target_pid, LEGACY_1080I_AT, leg1080, sizeof(leg1080)) &&
            !memcmp(leg1080, LEGACY_1080I_PATCHED, sizeof(leg1080))) {
#ifdef UNPATCH
            say("legacy v3.6-v3.12 1080i hook found at 0x%lx: restoring original bytes", LEGACY_1080I_AT);
            if (!write_bytes(LEGACY_1080I_AT, LEGACY_1080I_ORIG, sizeof(LEGACY_1080I_ORIG), &mi))
                usleep(200000);
            else
                legacy_1080i_live = 1;
#else
            const int cur_vm = read_v_mode();
            if (cur_vm >= 0 && cur_vm != V_MODE_1080I) {
                say("legacy v3.6-v3.12 1080i hook found at 0x%lx (v_mode=%d): migrating to jt[1]", LEGACY_1080I_AT, cur_vm);
                if (!write_bytes(LEGACY_1080I_AT, LEGACY_1080I_ORIG, sizeof(LEGACY_1080I_ORIG), &mi))
                    usleep(200000);
                else
                    legacy_1080i_live = 1;
            } else {
                say("legacy v3.6-v3.12 1080i hook at 0x%lx kept while v_mode=%d (deferred until Settings leaves 1080i)",
                    LEGACY_1080I_AT, cur_vm);
                legacy_1080i_live = 1;
            }
#endif
        }
        for (int k = 0; k < SITES; k++)
            sites[k].have = !read_mem(target_pid, sites[k].win_va, sites[k].pre, sites[k].win_len);
        if (sites[0].have) write_file(OUT "/pre-text.bin", sites[0].pre, TEXT_LEN);
    }
    int have_text = sites[0].have;
    uint8_t *pre = sites[0].pre;
    uint8_t *post = sites[0].post;

    int ctx_ok[SITES];
    ctx_ok[0] = have_text &&
        !memcmp(pre + CTX_BEFORE_OFF, CTX_BEFORE, sizeof(CTX_BEFORE)) &&
        !memcmp(pre + CTX_AFTER_OFF,  CTX_AFTER,  sizeof(CTX_AFTER));
    int all_ctx = ctx_ok[0];
    for (int k = 1; k < SITES; k++) all_ctx &= ctx_ok[k] = window_ctx_ok(&sites[k]);

    /* maps already walked above (.text for sites 0..3, .rodata for site 4 jt[1]) */
    int map_match = map_ok && mi.start == TEXT_MAP_START && mi.end == TEXT_MAP_END &&
                    ro_map_ok && mi_ro.start == RODATA_MAP_START && mi_ro.end == RODATA_MAP_END;
    int sites_in_map = map_match;
    for (int k = 0; k < SITES; k++) {
        const struct mapinfo *m = (k == HOOK) ? &mi_ro : &mi;
        if (sites[k].addr < m->start || sites[k].addr + sites[k].len > m->end) sites_in_map = 0;
    }

    const unsigned anchors_found = pid_ok ? check_anchors() : 0;
    const int anchors_ok = anchors_found == (1u << ANCHORS) - 1;
    layout_ok = anchors_ok && all_ctx && map_match;

    if (pid_ok && !read_mem(target_pid, AVMGR_VA, avbuf, AVMGR_DUMP_LEN)) {
        have_av = 1;
        owner    = rd32(avbuf + AVMGR_OWNER);
        cap_orig = avbuf[AVMGR_MON_ORIG + MON_CAP_392];
        cap_used = avbuf[AVMGR_MON_USED + MON_CAP_392];
        v_mode    = (int)rd32(avbuf + AVMGR_V_MODE);
        confirmed = (int)rd32(avbuf + AVMGR_1440P_CONFIRMED);
    }

    {
        FILE *f = fopen(OUT "/pre-avmgr-summary.txt", "w");
        if (f) {
            fprintf(f, TOOL ": AvManager pre-state (read-only, informational)\n\n");
            if (have_av) {
                fprintf(f, "  +0x8348 owner_pid       = 0x%08x%s\n",
                        owner, owner == 0xffffffffu ? " (no owner)" : "");
                fprintf(f, "  +0x3720.+0x392 reported = 0x%02x%s\n",
                        cap_orig, cap_orig == CAP_UW1440_60 ? " (21:9 3440x1440@60 offered)" : "");
                fprintf(f, "  +0x3b20.+0x392 negotiat = 0x%02x\n", cap_used);
                fprintf(f, "  +0x36e0 flags[1,3,5,0x11] = %u %u %u %u\n",
                        avbuf[AVMGR_FLAGS + 1], avbuf[AVMGR_FLAGS + 3],
                        avbuf[AVMGR_FLAGS + 5], avbuf[AVMGR_FLAGS + 0x11]);
                fprintf(f, "  +0x2c30 v_mode          = %d\n", v_mode);
                fprintf(f, "  +0x2cb0 1440p_confirmed = %d\n", confirmed);
            } else {
                fprintf(f, "  AvManager not readable\n");
            }
            sync_file(f);
            fclose(f);
        }
    }

    int states_ok = 1;
    for (int k = 0; k < SITES; k++) {
        struct site *st = &sites[k];
        if (!st->have) { states_ok = 0; continue; }
        st->is_orig = !memcmp(st->pre + st->site_off, st->orig, st->len);
        st->is_patched = !memcmp(st->pre + st->site_off, st->patched, st->len);
        if (k == CAVE && (!memcmp(st->pre + st->site_off, CAVE_V312, CAVE_LEN) ||
                          !memcmp(st->pre + st->site_off, CAVE_PREV, CAVE_LEN))) st->is_patched = 1;
        if (!st->is_orig && !st->is_patched) states_ok = 0;
    }

    int preflight_ok = fw_ok && (tested || layout_ok) && pid_ok && have_text && all_ctx &&
                       map_match && sites_in_map && have_av && states_ok;
    say("firmware 0x%08x: %s, anchors=0x%02x %s", fw, tested ? "tested" : fw_ok ? "13.xx, not tested" : "not 13.xx",
        anchors_found, anchors_ok ? "all there" : "NOT all there");
    say("preflight: fw=%d pid=%d text=%d ctx=%d%d%d%d%d map=%d av=%d states=%d v_mode=%d 1440p_confirmed=%d -> %s",
        fw_ok, pid_ok, have_text, ctx_ok[0], ctx_ok[1], ctx_ok[2], ctx_ok[3], ctx_ok[4], map_match, have_av,
        states_ok, v_mode, confirmed, preflight_ok ? "OK" : "ABORT");
    for (int k = 0; k < SITES; k++) {
        struct site *st = &sites[k];
        if (!st->have) { say("  site 0x%lx pre = unreadable", st->addr); continue; }
        say("  site 0x%lx pre = %02x.. (%u) %s", st->addr, st->pre[st->site_off], st->len,
            st->is_orig ? "(original)" : st->is_patched ? "(patched)" : "(unexpected)");
    }

    if (!preflight_ok) {
        verdict = (!states_ok && fw_ok && (tested || layout_ok) && pid_ok && have_text && all_ctx)
                  ? "ABORTED_UNEXPECTED_SITE" : fw_ok && !tested && !layout_ok ? "ABORTED_OTHER_CODE" : "ABORTED_PREFLIGHT";
    } else {
        int need = 0, failed = 0;
        for (int i = 0; i < SITES && !failed; i++) {
            const int k = order[i];
            struct site *st = &sites[k];
            const struct mapinfo *m = (k == HOOK) ? &mi_ro : &mi;
#ifdef UNPATCH
            /* Only wipe the cave when nothing jumps to it, and after a thread that was in it left. */
            if (k == CAVE && !st->is_orig) {
                if (!site_is(&sites[HOOK], sites[HOOK].orig) || legacy_1080i_live) {
                    say("  the hook is not back to its original bytes, the cave stays");
                    failed = 1;
                    break;
                }
                usleep(200000);
            }
            if (k == HOOK && st->is_patched && v_mode == V_MODE_1080I)
                say("  note: 1080i/3440x1440 is selected in Settings (v_mode=1); jt[1] restore is 4-byte atomic");
#else
            /* v3.14: jt[1] at 0x4d41b8 is a 4-byte aligned atomic write and 0x42cab4..0x42cad2 is
             * untouched, so installing CAVE then HOOK is safe even when v_mode=1. Only defer when a
             * legacy v3.6-v3.12 10-byte hook at 0x42cac1 is still live on v_mode=1. */
            if (k >= CAVE && legacy_1080i_live) {
                menu_skipped = 1;
                say("  1080i jt[1] migration SKIPPED at 0x%lx: legacy 0x42cac1 hook is live on v_mode=1", st->addr);
                break;
            }
            if (k == HOOK && !st->is_patched && !site_is(&sites[CAVE], CAVE_PATCHED)) {
                say("  the cave is not in place, the hook is not written");
                failed = 1;
                break;
            }
#endif
            if (!memcmp(st->pre + st->site_off, site_target(st), st->len)) {
                say("  site 0x%lx already in the target state, no write", st->addr);
                continue;
            }
            need++;
            wrote_any = 1;
            if (write_site(st, m)) {
                failed = 1;
#ifndef UNPATCH
                if (k == HOOK || (k == CAVE && sites[HOOK].is_orig)) roll_back(st, m);
#endif
            }
        }
        if (failed) {
            verdict = "WRITE_FAILED";
        } else {
            int read_ok = 1, all_target = 1, others_ok = 1;
            for (int k = 0; k < SITES; k++) {
                struct site *st = &sites[k];
                /* Skipped: whatever this run left there is as it was, or a finished cave. */
                const int skipped = menu_skipped && k >= CAVE && !st->wrote;
                const uint8_t *to = skipped ? st->pre + st->site_off : site_target(st);
                if (read_mem(target_pid, st->win_va, st->post, st->win_len)) { read_ok = 0; continue; }
                if (memcmp(st->post + st->site_off, to, st->len)) all_target = 0;
                for (unsigned long i = 0; i < st->win_len; i++) {
                    if (i >= st->site_off && i < st->site_off + st->len) continue;
                    if (st->post[i] != st->pre[i]) others_ok = 0;
                }
            }
            if (read_ok) write_file(OUT "/post-text.bin", post, TEXT_LEN);
            struct mapinfo mi2, mi_ro2;
            walk_map(target_pid, PATCH_SITE, &mi2);
            walk_map(target_pid, HOOK_AT, &mi_ro2);
            int map_same = mi2.found && mi2.start == mi.start && mi2.end == mi.end &&
                           mi2.prot == mi.prot && mi2.max_prot == mi.max_prot &&
                           mi_ro2.found && mi_ro2.start == mi_ro.start && mi_ro2.end == mi_ro.end &&
                           mi_ro2.prot == mi_ro.prot && mi_ro2.max_prot == mi_ro.max_prot;
            if (!read_ok)         verdict = "READBACK_FAILED";
            else if (!all_target) verdict = "VERIFY_SITE_FAILED";
            else if (!others_ok)  verdict = "VERIFY_COLLATERAL_CHANGE";
            else if (!map_same)   verdict = "VERIFY_MAP_CHANGED";
            else if (menu_skipped) { verdict = "PATCHED_OK_MENU_HOOK_SKIPPED"; overall_pass = 1; }
            else if (!need)     { verdict = ALREADY_MSG; overall_pass = 1; }
            else                { verdict = "PATCHED_OK"; overall_pass = 1; }
            say("readback all_target=%d others_ok=%d map_same=%d changed=%d -> %s",
                all_target, others_ok, map_same, need, verdict);
        }
    }

    if (!wrote_any && have_text) {
        if (!read_mem(target_pid, TEXT_START, post, TEXT_LEN))
            write_file(OUT "/post-text.bin", post, TEXT_LEN);
    }

    {
        FILE *f = fopen(OUT "/summary.txt", "w");
        if (f) {
            fprintf(f, TOOL " summary (" VERSION ", five sites)\n");
            fprintf(f, "===============================\n\n");
#ifdef UNPATCH
            fprintf(f, "Action: restore hook 0x42c41d, cave 0x49b384, 0x43e003, 0x43fcc8, 0x433c5c, in this order.\n");
#else
            fprintf(f, "Action: patch 0x43e003, 0x43fcc8, 0x433c5c, cave 0x49b384, hook 0x42c41d, in this order.\n");
#endif
            fprintf(f, "This step makes no mode change and touches no /dev/hdmi.\n\n");
            fprintf(f, "  [%s] firmware 13.xx (got 0x%08x, %s)\n", fw_ok ? "PASS" : "FAIL", fw, tested ? "tested" : "NOT TESTED");
            for (int i = 0; i < ANCHORS; i++) {
                const int there = anchors_found >> i & 1;
                uint8_t now[ANCHOR_MAX];
                fprintf(f, "  [%s] 0x%lx %s\n", there ? "PASS" : tested ? "NOTE" : "FAIL", anchors[i].va, anchors[i].what);
                if (there || !pid_ok || read_mem(target_pid, anchors[i].va, now, anchors[i].len)) continue;
                fprintf(f, "         found:");
                for (unsigned k = 0; k < anchors[i].len && k < 24; k++) fprintf(f, " %02x", now[k]);
                fprintf(f, "\n");
            }
            fprintf(f, "  [%s] " TARGET " located by name (pid=%d)\n", pid_ok ? "PASS" : "FAIL", target_pid);
            fprintf(f, "  [%s] site 1 window readable\n", have_text ? "PASS" : "FAIL");
            for (int k = 0; k < SITES; k++)
                fprintf(f, "  [%s] site %d (0x%lx) surrounding bytes match\n", ctx_ok[k] ? "PASS" : "FAIL", k + 1, sites[k].addr);
            fprintf(f, "  [%s] vm_map_entry covering the sites = 0x%lx..0x%lx (expect 0x%lx..0x%lx)\n",
                    map_match ? "PASS" : "FAIL", mi.start, mi.end, TEXT_MAP_START, TEXT_MAP_END);
            fprintf(f, "  [%s] AvManager readable (pre-state captured)\n", have_av ? "PASS" : "FAIL");
            fprintf(f, "  [%s] every site is original or patched\n", states_ok ? "PASS" : "FAIL");
            for (int k = 0; k < SITES; k++) {
                struct site *st = &sites[k];
                fprintf(f, "  site 0x%lx pre :", st->addr);
                if (st->have) for (unsigned i = 0; i < st->len; i++) fprintf(f, " %02x", st->pre[st->site_off + i]);
                fprintf(f, "%s\n", st->wrote ? "  (written)" : "");
            }
            fprintf(f, "  v_mode=%d 1440p_confirmed=%d\n", v_mode, confirmed);
            if (menu_skipped)
                fprintf(f, "  1080i menu hook SKIPPED: the daemon installs it when Settings leaves 1080i\n");
            fprintf(f, "  wrote: %s\n", wrote_any ? "yes" : "no");
            fprintf(f, "\nVERDICT: %s  (%s)\n", verdict, overall_pass ? "PASS" : "FAIL");
            sync_file(f);
            fclose(f);
        }
    }

    say("patch: %s (wrote=%s), report in " OUT, verdict, wrote_any ? "yes" : "no");
    if (!fw_ok) {
        notify(TOOL " " VERSION ": needs firmware 13.xx. Nothing was changed");
    } else if (!tested && !layout_ok) {
        char msg[256];
        snprintf(msg, sizeof(msg), TOOL " " VERSION ": firmware %x.%02x is not compatible, nothing was changed. "
                 "Please report it with " OUT "/summary.txt: " REPORT_URL, fw >> 24, fw >> 16 & 0xff);
        notify(msg);
    } else if (menu_skipped) {
        notify(TOOL " " VERSION ": running; the menu hook is installed automatically when Settings leaves 1080i");
    } else if (!overall_pass || wrote_any) {
        char msg[256];
        snprintf(msg, sizeof(msg), TOOL ": %s (wrote=%s)", verdict, wrote_any ? "yes" : "no");
        notify(msg);
    }
    return overall_pass;
}

#ifdef UNPATCH

int main(void)
{
    int result;

    mkdir(OUT, 0777);
    if (!(logfile = fopen(OUT "/probe.log", "w"))) {
        notify(TOOL ": can't write " OUT);
        return 1;
    }
    say(TOOL " " VERSION " starting, firmware 0x%08x", kernel_get_fw_version());
    /* A running uw-patcher puts 16:9 back and ends, while the mode it set is still allowed. */
    result = uw_hdmi_request("QUIT\n", UW_HDMI_CHANGE_MS);
    if (result == UW_HDMI_E_UNREACHABLE) {
        say("no uw-patcher on 127.0.0.1:%d (errno=%d)", UW_HDMI_PORT, uw_hdmi_last()->error);
    } else {
        say("uw-patcher asked to quit: %d %s", result, uw_hdmi_last()->line);
        for (int i = 0; i < 30 && uw_hdmi_ping() != UW_HDMI_E_UNREACHABLE; i++) usleep(100000);
    }
    uw_label_stop_legacy();
    result = apply_patch();
    if (fw == TESTED_FW) {
        if (!uw_label_unpatch_all()) result = 0;
        if (!uw_ui_unpatch()) result = 0;
    } else {
        say("label and ui unpatch: skipped on firmware 0x%08x (tested on 0x%08x only)", fw, TESTED_FW);
    }
    fclose(logfile);
    return result ? 0 : 2;
}

#else /* the service */

int sceKernelLoadStartModule(const char *, size_t, const void *, uint32_t, const void *, int *);

/* libSceAvSetting, firmware 0x13400002, offsets from its load base (probe11 to probe13). */
#define AVS_INIT       0x77f0l
#define AVS_CHANGE     0x6bf0l
#define AVS_GOT_PLT    0x1c040ul
#define AVS_PLT        0x11cb0ul
#define AVMGR_CUR_HDMI 0x4db8ul     /* the mode in use: 0x30 bytes, ref at +0x10, res at +0x14 */
#define AVMGR_PACKED   0x4e24ul     /* its packed form, the mode number in bits 15:8 */
#define MON_CAP_3B9    0x3b9ul
#define HDMI_PRIMARY   0x7000ull

/* What sceAvControlChangeOutputMode takes for the picture: 0xff is any. */
typedef struct {
    uint32_t encoding, range, colorimetry, depth;
    uint32_t refresh, resolution;
    uint32_t content, aspect;
    uint32_t reserved[4];           /* all ones, or the service refuses it */
} video_request;
_Static_assert(sizeof(video_request) == 0x30 && offsetof(video_request, refresh) == 0x10 &&
               offsetof(video_request, aspect) == 0x1c, "the service's video request");

static int (*av_init)(void);
static int (*av_change)(uint64_t device, const void *audio, const void *video, uint64_t options);
static int ipmi_handle = -1, setting_handle = -1, load_result = -1, init_result = -1;

/* The addresses in this file are the ones of the firmware that is running. */
static int addresses_ok(void) { return fw == TESTED_FW || (fw >> 24 == FW_MAJOR && layout_ok); }

static void backend_log(const char *line) { say("%s", line); }

/* libSceIpmi first: libSceAvSetting's imports from it are bound as that one loads, and its first
 * call would crash without them. */
static int load_libraries(void)
{
    static const unsigned long ipmi_slots[] = { 0x1c098, 0x1c0a0, 0x1c0b0, 0x1c0c0 };
    int result = 0;
    intptr_t init, change, base;

    if (av_change) return 0;
    if (ipmi_handle < 0)
        ipmi_handle = sceKernelLoadStartModule("/system/common/lib/libSceIpmi.sprx", 0, NULL, 0, NULL, &result);
    say("libSceIpmi.sprx: 0x%08x", (unsigned)ipmi_handle);
    if (ipmi_handle < 0) return ipmi_handle;
    if (setting_handle < 0)
        setting_handle = sceKernelLoadStartModule("/system/common/lib/libSceAvSetting.sprx", 0, NULL, 0, NULL, &result);
    say("libSceAvSetting.sprx: 0x%08x", (unsigned)setting_handle);
    if (setting_handle < 0) return setting_handle;
    /* v3.10: v3.9 got 0 for both symbols in 2 of 3 runs (kernel reads racing with the label thread's
     * kernel reads, see uw_kmem.h). Resolve under the kernel-memory lock, retry, and if the handle
     * still gives nothing, look the library up again (a fresh load returns its handle). */
    for (int attempt = 1; attempt <= 6; attempt++) {
        init = kernel_dynlib_dlsym(getpid(), (uint32_t)setting_handle, "sceAvSettingInit");
        change = kernel_dynlib_dlsym(getpid(), (uint32_t)setting_handle, "sceAvControlChangeOutputMode");
        if (init && change) break;
        say("libSceAvSetting: attempt %d: handle 0x%08x sceAvSettingInit=0x%lx sceAvControlChangeOutputMode=0x%lx",
            attempt, (unsigned)setting_handle, (unsigned long)init, (unsigned long)change);
        if (attempt == 3) {
            int again = sceKernelLoadStartModule("/system/common/lib/libSceAvSetting.sprx", 0, NULL, 0, NULL, &result);
            say("libSceAvSetting.sprx loaded again: 0x%08x (result %d)", (unsigned)again, result);
            if (again >= 0) setting_handle = again;
        }
        usleep(200000);
    }
    if (!init || !change || init - change != AVS_INIT - AVS_CHANGE) {
        say("libSceAvSetting: sceAvSettingInit=0x%lx sceAvControlChangeOutputMode=0x%lx, not the known library",
            (unsigned long)init, (unsigned long)change);
        return -1;
    }
    say("libSceAvSetting: sceAvSettingInit=0x%lx sceAvControlChangeOutputMode=0x%lx base=0x%lx",
        (unsigned long)init, (unsigned long)change, (unsigned long)(init - AVS_INIT));
    base = init - AVS_INIT;
    for (size_t i = 0; i < sizeof(ipmi_slots) / sizeof(ipmi_slots[0]); i++) {
        const uint64_t value = *(volatile uint64_t *)(base + (intptr_t)ipmi_slots[i]);
        if (!value || value == (uint64_t)base + AVS_PLT + (ipmi_slots[i] - AVS_GOT_PLT) * 2 + 6) {
            say("libSceAvSetting: its import at +0x%lx is not bound", ipmi_slots[i]);
            return -1;
        }
    }
    av_init = (int (*)(void))init;
    av_change = (int (*)(uint64_t, const void *, const void *, uint64_t))change;
    return 0;
}

static int backend_init(void)
{
    if (!addresses_ok()) return -1;
    if ((load_result = load_libraries()) != 0) return load_result;
    return init_result = av_init();
}

/* Firmware 0x40abc0 / 0x4d1dc0 all-any video request: 0x42adc0 returns 1, so 0x40bb90 recomputes
 * HDMI from Settings (v_mode -> 0x42c780 -> jt[1]) and then 0x40c555..0x40c589 clears +0x8348 to
 * 0xffffffff and removes the stored request from +0x8340 via 0x431ac0. */
static const video_request VIDEO_ALL_ANY = {
    .encoding = 0xff, .range = 0xff, .colorimetry = 0xff, .depth = 0xff,
    .refresh = ~0u, .resolution = ~0u, .content = 0xff, .aspect = 0xff,
    .reserved = { ~0u, ~0u, ~0u, ~0u },
};

struct owner_state {
    int ok;
    uint32_t app_id, req_count, owner, dirty;
    uint32_t slots[4];
};

static struct owner_state read_owner_state(void)
{
    struct owner_state st;
    uint8_t raw[0x10];
    memset(&st, 0, sizeof(st));
    st.app_id = st.owner = 0xffffffffu;
    for (int i = 0; i < 4; i++) st.slots[i] = 0xffffffffu;
    if (!addresses_ok() || target_pid < 0) return st;
    if (read_mem(target_pid, AVMGR_VA + AVMGR_REQ_APPID, raw, 0x10)) return st;
    st.app_id = rd32(raw + 0);
    st.req_count = rd32(raw + 4);
    st.owner = rd32(raw + 8);
    st.slots[0] = rd32(raw + 12);
    static const unsigned long slot_offs[3] = { AVMGR_REQ_SLOT1, AVMGR_REQ_SLOT2, AVMGR_REQ_SLOT3 };
    for (int i = 0; i < 3; i++) {
        uint8_t sraw[4];
        if (!read_mem(target_pid, AVMGR_VA + slot_offs[i], sraw, 4)) st.slots[i + 1] = rd32(sraw);
    }
    {
        uint8_t draw[4];
        if (!read_mem(target_pid, AVMGR_VA + AVMGR_REQ_DIRTY, draw, 4)) st.dirty = rd32(draw);
    }
    st.ok = 1;
    return st;
}

static int backend_active(void);

static int backend_change(const struct uw_mode *mode)
{
    if (!mode) {
        /* v3.14: firmware-native system mode recompute (with owner=0xffffffff).
         * - When owner == our pid: send VIDEO_ALL_ANY so 0x40bb90 recomputes AND clears +0x8348/+0x8340.
         * - When owner == 0xffffffff: send video=NULL so 0x411070 skips taking ownership and 0x40bb90
         *   recomputes directly through 0x42c780 -> jt[1]. Fall back once to VIDEO_ALL_ANY if needed. */
        const struct owner_state os = read_owner_state();
        const uint32_t self = (uint32_t)getpid();
        if (os.ok && os.owner == self) {
            say("recompute: own pid 0x%x holds output -> releasing via all-any video request", self);
            return av_change(HDMI_PRIMARY, NULL, &VIDEO_ALL_ANY, 0);
        }
        say("recompute: requesting system mode recompute (video=NULL, owner=0x%x)", os.ok ? os.owner : 0xffffffffu);
        int rc = av_change(HDMI_PRIMARY, NULL, NULL, 0);
        if (rc == 0 && read_v_mode() == V_MODE_1080I && backend_active() != UW_MODE_MENU_UW) {
            say("recompute: video=NULL returned 0 with active=%d -> retrying with all-any video request",
                backend_active());
            rc = av_change(HDMI_PRIMARY, NULL, &VIDEO_ALL_ANY, 0);
        }
        return rc;
    }
    const video_request video = {
        .encoding = 0xff, .range = 0xff, .colorimetry = 0xff, .depth = 0xff,
        .refresh = mode->ref, .resolution = mode->res, .content = 0xff, .aspect = mode->asp,
        .reserved = { ~0u, ~0u, ~0u, ~0u },
    };
    return av_change(HDMI_PRIMARY, NULL, &video, 0);
}

/* The three sites a SET needs. The menu hook is not one of them: a SET works without it. */
static int backend_patch_check(void)
{
    uint8_t text[TEXT_LEN];
    if (!addresses_ok()) return 0;
    if (target_pid < 0 || read_mem(target_pid, TEXT_START, text, TEXT_LEN)) {
        find_target();      /* the service may have started again, unpatched */
        if (target_pid < 0 || read_mem(target_pid, TEXT_START, text, TEXT_LEN)) return -1;
    }
    uint8_t b2 = 0, b3 = 0;
    if (read_mem(target_pid, SITE2_AT, &b2, 1) || read_mem(target_pid, SITE3_AT, &b3, 1)) return -1;
    return !memcmp(text + CTX_BEFORE_OFF, CTX_BEFORE, sizeof(CTX_BEFORE)) &&
           !memcmp(text + CTX_AFTER_OFF, CTX_AFTER, sizeof(CTX_AFTER)) &&
           !memcmp(text + PATCH_OFF, PATCHED_BYTES, sizeof(PATCHED_BYTES)) &&
           b2 == SITE2_PATCHED[0] && b3 == SITE3_PATCHED[0];
}

static int menu_hook_in_place(void)
{
    uint8_t cave[CAVE_LEN], hook[HOOK_LEN];
    return target_pid >= 0 && !read_mem(target_pid, CAVE_AT, cave, CAVE_LEN) && !read_mem(target_pid, HOOK_AT, hook, HOOK_LEN) &&
           !memcmp(cave, CAVE_PATCHED, CAVE_LEN) && !memcmp(hook, HOOK_PATCHED, HOOK_LEN);
}

static int backend_patch(void)
{
    say("the patch is not in place, applying it");
    return apply_patch();
}

/* Read-only: what the AV service says the HDMI output is. */
static int backend_active(void)
{
    uint8_t packed[8];
    if (!addresses_ok() || target_pid < 0 || read_mem(target_pid, AVMGR_VA + AVMGR_PACKED, packed, sizeof(packed)))
        return -1;
    return packed[1] <= 96 && rd32(packed + 4) ? packed[1] : -1;
}

/* The interface is adjusted while the output is 21:9 (uw_ui.h). An unreadable mode changes nothing. */
static void tell_ui(int active)
{
    const struct uw_mode *mode = uw_mode_by_id(active);
    if (active >= 0) uw_ui_wide(mode && mode->asp == 3);
}

/* The gates, for the log: what the monitor offers and what the filter left of it. */
static void __attribute__((unused)) log_output(void)
{
    static uint8_t av[AVMGR_DUMP_LEN];
    if (!addresses_ok() || target_pid < 0 || read_mem(target_pid, AVMGR_VA, av, sizeof(av))) {
        say("  output        : can't be read");
        return;
    }
    say("  output        : mode=%d res=0x%x ref=0x%x asp=0x%x owner=0x%x", backend_active(),
        rd32(av + AVMGR_CUR_HDMI + 0x14), rd32(av + AVMGR_CUR_HDMI + 0x10), rd32(av + AVMGR_CUR_HDMI + 0x1c),
        rd32(av + AVMGR_OWNER));
    say("  monitor       : product=0x%02x%02x 21:9 offered=0x%02x in use=0x%02x, 32:9 offered=0x%02x in use=0x%02x",
        av[AVMGR_MON_ORIG + 3], av[AVMGR_MON_ORIG + 2], av[AVMGR_MON_ORIG + MON_CAP_392],
        av[AVMGR_MON_USED + MON_CAP_392], av[AVMGR_MON_ORIG + MON_CAP_3B9], av[AVMGR_MON_USED + MON_CAP_3B9]);
}


/* v3.1, read-only diagnostics. Nothing here writes the AV service or changes a mode.
 * Logged at startup, on STATUS, and before and after every SET / SET_MODE.
 * Besides the fields v3 logged, this records what the encoding and colour/depth checks
 * after the aspect-3 checker 0x433c00 read from the monitor copy (0x433290 -> 0x434620,
 * 0x4347f0 -> 0x434ce0), and monitor+0x94, which 0x432af0 tests after negotiation. */
static uint8_t diag_site[2];
static int diag_site_ok;
static uint8_t diag_site2, diag_site3;
static int diag_site2_ok, diag_site3_ok;
static uint8_t diag_cave[CAVE_LEN], diag_hook[HOOK_LEN];
static int diag_cave_ok, diag_hook_ok;

static const char *diag_cave_state(void)
{
    return !diag_cave_ok ? "unreadable" : !memcmp(diag_cave, CAVE_PATCHED, CAVE_LEN) ? "cave" :
           (!memcmp(diag_cave, CAVE_V312, CAVE_LEN) || !memcmp(diag_cave, CAVE_PREV, CAVE_LEN)) ? "old-cave" :
           !memcmp(diag_cave, CAVE_CTX + (CAVE_AT - CAVE_VA), CAVE_LEN) ? "cc" : "unexpected";
}

static const char *diag_hook_state(void)
{
    return !diag_hook_ok ? "unreadable" : !memcmp(diag_hook, HOOK_PATCHED, HOOK_LEN) ? "jt1" :
           !memcmp(diag_hook, HOOK_CTX + (HOOK_AT - HOOK_VA), HOOK_LEN) ? "orig" : "unexpected";
}
static uint8_t diag_av[AVMGR_DUMP_LEN];
static int diag_av_ok;

static void diag_read(void)
{
    diag_site_ok = diag_site2_ok = diag_site3_ok = diag_cave_ok = diag_hook_ok = diag_av_ok = 0;
    if (!addresses_ok()) return;
    if (target_pid < 0) find_target();
    if (target_pid < 0) return;
    diag_site_ok = !read_mem(target_pid, PATCH_SITE, diag_site, sizeof(diag_site));
    diag_site2_ok = !read_mem(target_pid, SITE2_AT, &diag_site2, 1);
    diag_site3_ok = !read_mem(target_pid, SITE3_AT, &diag_site3, 1);
    diag_cave_ok = !read_mem(target_pid, CAVE_AT, diag_cave, sizeof(diag_cave));
    diag_hook_ok = !read_mem(target_pid, HOOK_AT, diag_hook, sizeof(diag_hook));
    diag_av_ok = !read_mem(target_pid, AVMGR_VA, diag_av, sizeof(diag_av));
    if (!diag_av_ok || !diag_site_ok || !diag_site2_ok || !diag_site3_ok || !diag_cave_ok || !diag_hook_ok) {
        find_target();
        if (target_pid < 0) return;
        diag_site_ok = !read_mem(target_pid, PATCH_SITE, diag_site, sizeof(diag_site));
        diag_site2_ok = !read_mem(target_pid, SITE2_AT, &diag_site2, 1);
        diag_site3_ok = !read_mem(target_pid, SITE3_AT, &diag_site3, 1);
        diag_cave_ok = !read_mem(target_pid, CAVE_AT, diag_cave, sizeof(diag_cave));
        diag_hook_ok = !read_mem(target_pid, HOOK_AT, diag_hook, sizeof(diag_hook));
        diag_av_ok = !read_mem(target_pid, AVMGR_VA, diag_av, sizeof(diag_av));
    }
}

static uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, sizeof(v)); return v; }

static void diag_monitor(const char *name, unsigned long base)
{
    const uint8_t *m = diag_av + base;
    say("  %-6s +0x%04lx: product=0x%02x%02x +0x392=0x%02x +0x3b9=0x%02x +0x393=0x%02x +0x394=0x%02x",
        name, base, m[3], m[2], m[MON_CAP_392], m[MON_CAP_3B9], m[0x393], m[0x394]);
    say("  %-6s encoding : +0x6c=0x%08x +0x6d=0x%02x +0x74=0x%02x +0x75=0x%02x +0x76=0x%02x +0x77=0x%02x +0x78=0x%02x +0x358=0x%02x",
        name, rd32(m + 0x6c), m[0x6d], m[0x74], m[0x75], m[0x76], m[0x77], m[0x78], m[0x358]);
    say("  %-6s colour   : +0x94=0x%04x +0x350=0x%04x +0x352=0x%04x +0x354=0x%04x +0x378=0x%08x",
        name, rd16(m + 0x94), rd16(m + 0x350), rd16(m + 0x352), rd16(m + 0x354), rd32(m + 0x378));
}

static void backend_diag(const char *when)
{
    diag_read();
    say("diag %s%s", when, uw_busy() ? " (a mode change is still running)" : "");
    if (diag_site_ok) say("  site 0x43e003 : %02x %02x%s", diag_site[0], diag_site[1],
                          !memcmp(diag_site, PATCHED_BYTES, 2) ? " (EB 0C KEEP)" :
                          !memcmp(diag_site, ORIG_BYTES, 2) ? " (75 06 original)" : " (unexpected)");
    else say("  site 0x43e003 : can't be read");
    if (diag_site2_ok) say("  site 0x43fcc8 : %02x%s", diag_site2,
                           diag_site2 == 0xf7 ? " (F7 keep bit 0x04)" :
                           diag_site2 == 0xf3 ? " (F3 original)" : " (unexpected)");
    else say("  site 0x43fcc8 : can't be read");
    if (diag_site3_ok) say("  site 0x433c5c : %02x%s", diag_site3,
                           diag_site3 == 0x02 ? " (02 colour retry)" :
                           diag_site3 == 0x00 ? " (00 original)" : " (unexpected)");
    else say("  site 0x433c5c : can't be read");
    say("  site 0x49b384 : %s", diag_cave_state());
    say("  site 0x4d41b8 : %s", diag_hook_state());
    if (!diag_av_ok) {
        say("  AvManager     : can't be read");
        return;
    }
    say("  settings      : v_mode=%u (+0x2c30) 1440p_confirmed=%u (+0x2cb0) color_depth=%u (+0x2c38) hdr=%u (+0x2c44)",
        rd32(diag_av + AVMGR_V_MODE), rd32(diag_av + AVMGR_1440P_CONFIRMED),
        rd32(diag_av + AVMGR_V_COLOR_DEPTH), rd32(diag_av + AVMGR_V_HDR));
    say("  flags +0x36e0 : [1]=0x%02x [3]=0x%02x [5]=0x%02x [8]=0x%02x [0x11]=0x%02x",
        diag_av[AVMGR_FLAGS + 1], diag_av[AVMGR_FLAGS + 3], diag_av[AVMGR_FLAGS + 5],
        diag_av[AVMGR_FLAGS + 8], diag_av[AVMGR_FLAGS + 0x11]);
    say("  fake +0x4760  : 0x%08x", rd32(diag_av + 0x4760));
    diag_monitor("offered", AVMGR_MON_ORIG);
    diag_monitor("in use", AVMGR_MON_USED);
    say("  21:9 check    : offered+0x392=0x%02x in_use+0x392=0x%02x (decision uses offered)",
        diag_av[AVMGR_MON_ORIG + MON_CAP_392], diag_av[AVMGR_MON_USED + MON_CAP_392]);
    say("  output +0x4db8: mode=%d res=0x%x ref=0x%x asp=0x%x enc=0x%x range=0x%x color=0x%x depth=0x%x content=0x%x owner=0x%x",
        backend_active(), rd32(diag_av + AVMGR_CUR_HDMI + 0x14), rd32(diag_av + AVMGR_CUR_HDMI + 0x10),
        rd32(diag_av + AVMGR_CUR_HDMI + 0x1c), rd32(diag_av + AVMGR_CUR_HDMI),
        rd32(diag_av + AVMGR_CUR_HDMI + 4), rd32(diag_av + AVMGR_CUR_HDMI + 8),
        rd32(diag_av + AVMGR_CUR_HDMI + 0xc), rd32(diag_av + AVMGR_CUR_HDMI + 0x18),
        rd32(diag_av + AVMGR_OWNER));
    say("  owner  +0x8340: app_id=0x%x req_count=%u owner=0x%x slots=[0x%x,0x%x,0x%x,0x%x] dirty=%u",
        rd32(diag_av + AVMGR_REQ_APPID), rd32(diag_av + AVMGR_REQ_COUNT), rd32(diag_av + AVMGR_OWNER),
        rd32(diag_av + AVMGR_REQ_SLOT0), rd32(diag_av + AVMGR_REQ_SLOT1),
        rd32(diag_av + AVMGR_REQ_SLOT2), rd32(diag_av + AVMGR_REQ_SLOT3),
        rd32(diag_av + AVMGR_REQ_DIRTY));
}

/* Compact copy of the same state, appended to the STATUS reply. Kept short: the client's
 * reply line holds 383 characters. */
/* v3.12: capabilities of both blocks. Only the offered one decides: the in-use copy is filtered
 * and loses bit 2 while the output is real 1080i. Each value is -1 when it can't be read. */
static int monitor_caps(int *used)
{
    uint8_t cap = 0;
    int offered = -1;
    *used = -1;
    if (!addresses_ok() || target_pid < 0) return -1;
    if (!read_mem(target_pid, AVMGR_VA + AVMGR_MON_ORIG + MON_CAP_392, &cap, 1)) offered = cap;
    if (!read_mem(target_pid, AVMGR_VA + AVMGR_MON_USED + MON_CAP_392, &cap, 1)) *used = cap;
    return offered;
}

static const char *cap_text(int cap, char out[8])
{
    if (cap < 0) return "unreadable";
    snprintf(out, 8, "0x%02x", (unsigned)cap & 0xffu);
    return out;
}

/* 1 when the monitor itself offers 21:9 (AvManager+0x3720 +0x392, bit 2). */
static int monitor_offers_219(void)
{
    uint8_t cap = 0;
    if (!addresses_ok() || target_pid < 0 || read_mem(target_pid, AVMGR_VA + AVMGR_MON_ORIG + MON_CAP_392, &cap, 1))
        return -1;
    return (cap & CAP_UW1440_60) != 0;
}

/* Settings is on 1080i (labeled 3440x1440) and the monitor offers 21:9, so mode 81 is the console's own
 * choice. This also holds when the hook was skipped because 1080i was selected at startup: the daemon
 * then puts mode 81 on screen itself (backend_tick). */
static int backend_menu_ultrawide(void)
{
    if (read_v_mode() != V_MODE_1080I) return 0;
    return monitor_offers_219() == 1;
}

/* v3.14: the jt[1] jump-table hook at 0x4d41b8 is 4-byte atomic, so it is already in place at
 * startup even when Settings is on 1080i (v_mode=1). When the output is still real 1080i (mode 4)
 * and the monitor offers 21:9, ask SceSysAvControl to recompute the system mode (video=NULL, or
 * all-any if our own pid holds ownership). SceSysAvControl runs 0x40bb90 -> 0x42c780 -> jt[1] and
 * switches to mode 81 while leaving owner=0xffffffff (identical to selecting 3440x1440 in Settings),
 * so Settings can freely switch to any other resolution afterwards and back again. */
#define UW_1080I_MODE 4
static int uw_boot_applied;
static int uw_boot_fails;
static long uw_boot_next_ms;
static int uw_boot_startup = 1;
static long uw_hook_next_ms;
static int uw_caps_seen = -2, uw_caps_seen_used = -2;
static int uw_wait_logged = -1;
static int uw_seen_vm = -2, uw_seen_active = -2;
static uint32_t uw_seen_owner = 0xfffffffeu;
static uint32_t uw_foreign_owner_logged = 0xffffffffu;

static void log_monitor_caps(const char *when, const char *what, int offered, int used)
{
    char a[8], b[8];
    say("%s: %s (offered+0x392=%s in_use+0x392=%s)", when, what, cap_text(offered, a), cap_text(used, b));
}

static void log_owner_line(const char *when, int vm, int active, const struct owner_state *os)
{
    if (os->ok)
        say("%s: v_mode=%d active=%d owner=0x%x req_count=%u app_id=0x%x slots=[0x%x,0x%x,0x%x,0x%x] dirty=%u",
            when, vm, active, os->owner, os->req_count, os->app_id,
            os->slots[0], os->slots[1], os->slots[2], os->slots[3], os->dirty);
    else
        say("%s: v_mode=%d active=%d owner=unreadable", when, vm, active);
}

static void backend_tick(void)
{
    /* Only deferred when upgrading live from an older v3.6-v3.12 0x42cac1 hook while v_mode=1. */
    if (menu_skipped && !menu_hook_in_place()) {
        const int vm = read_v_mode();
        if (vm >= 0 && vm != V_MODE_1080I && uw_now() >= uw_hook_next_ms) {
            say("legacy 0x42cac1 hook migration deferred at startup; Settings is now v_mode=%d: migrating to jt[1]", vm);
            (void)apply_patch();
            const int done = menu_hook_in_place();
            if (!done) {
                menu_skipped = 1;       /* try again later: apply_patch clears it before its checks */
                uw_hook_next_ms = uw_now() + 2000;
            } else uw_hook_next_ms = 0;
            say("  1080i menu : %s", done ? "sends 3440x1440 (jt[1])" : "still not migrated");
        }
    }
    if (fw != TESTED_FW || uw_busy()) return;
    {
        int used;
        const int offered = monitor_caps(&used);
        if (offered != uw_caps_seen || used != uw_caps_seen_used) {
            uw_caps_seen = offered;
            uw_caps_seen_used = used;
            log_monitor_caps(uw_boot_startup ? "startup" : "watch", "21:9 check, decision uses offered", offered, used);
        }
    }
    const int vm = read_v_mode();
    const int active = backend_active();
    tell_ui(active);
    const struct owner_state os = read_owner_state();
    const uint32_t owner = os.ok ? os.owner : 0xffffffffu;
    if (vm != uw_seen_vm || active != uw_seen_active || (os.ok && owner != uw_seen_owner)) {
        uw_seen_vm = vm;
        uw_seen_active = active;
        if (os.ok) uw_seen_owner = owner;
        log_owner_line(uw_boot_startup ? "startup state" : "watch state", vm, active, &os);
    }
    if (owner == 0xffffffffu) uw_foreign_owner_logged = 0xffffffffu;
    if (vm != V_MODE_1080I) {
        if (vm >= 0) { uw_boot_applied = 0; uw_boot_fails = 0; uw_boot_next_ms = 0; }
        uw_boot_startup = 0;
        uw_wait_logged = -1;
        return;
    }
    const uint32_t self = (uint32_t)getpid();
    const int self_owned = os.ok && owner == self;
    if (active < 0) {
        if (uw_wait_logged != 1) {
            int used;
            const int offered = monitor_caps(&used);
            log_monitor_caps(uw_boot_startup ? "startup" : "watch", "Settings is on 1080i, output mode unreadable: waiting", offered, used);
            uw_wait_logged = 1;
        }
        uw_boot_startup = 0;
        return;
    }
    if ((active == UW_MODE_MENU_UW || uw_is_ultrawide(active)) && !self_owned) {
        if (active == UW_MODE_MENU_UW) uw_boot_applied = 1;
        uw_boot_startup = 0;
        return;
    }
    if (uw_boot_applied && active != UW_1080I_MODE && !self_owned) return;
    int used;
    const int offered = monitor_caps(&used);
    char a[8], b[8];
    if (offered < 0 || !(offered & CAP_UW1440_60)) {
        if (uw_wait_logged != 2 || uw_boot_startup) {
            if (uw_wait_logged != 2)
                log_monitor_caps(uw_boot_startup ? "startup" : "watch", offered < 0
                    ? "Settings is on 1080i, but the offered monitor capabilities can't be read: leaving the output"
                    : "Settings is on 1080i, but the monitor does not offer 21:9 (offered+0x392 bit 2 clear): leaving 1080i",
                    offered, used);
            uw_wait_logged = 2;
        }
        return;
    }
    if (backend_patch_check() != 1 || !menu_hook_in_place()) {
        if (uw_wait_logged != 3) {
            log_monitor_caps(uw_boot_startup ? "startup" : "watch",
                             "Settings is on 1080i, waiting for patches and jt[1] menu hook", offered, used);
            uw_wait_logged = 3;
        }
        return;
    }
    if (os.ok && owner != 0xffffffffu && !self_owned) {
        if (uw_foreign_owner_logged != owner) {
            const int alive = pid_is_alive((pid_t)owner);
            uw_foreign_owner_logged = owner;
            say("%s: HDMI output is owned by pid=0x%x (%s); req_count=%u slots=[0x%x,0x%x,0x%x,0x%x] -- %s",
                uw_boot_startup ? "startup" : "watch", owner,
                alive == 1 ? "running" : alive == 0 ? "dead/stale" : "status unknown",
                os.req_count, os.slots[0], os.slots[1], os.slots[2], os.slots[3],
                alive == 0 ? "left over from an earlier daemon (e.g. v3.12); reboot PS5 once to clear it"
                           : "leaving output to the active owner");
        }
        uw_boot_startup = 0;
        return;
    }
    uw_wait_logged = -1;
    const long now = uw_now();
    if (now < uw_boot_next_ms) return;
    const char *phase = uw_boot_startup ? "startup" : "watch";
    say("%s: Settings is on 1080i -> recomputing system mode via jt[1] (active=%d, owner=0x%x, offered+0x392=%s in_use+0x392=%s)",
        phase, active, owner, cap_text(offered, a), cap_text(used, b));
    const long begun = uw_now();
    const long deadline = begun + UW_CALL_MS;
    int rc = -1, ok = 0;
    if (uw_connect(deadline)) {
        ok = uw_run(UW_JOB_CHANGE, NULL, NULL, deadline, &rc);
        uw_look();
    }
    const struct owner_state after_os = read_owner_state();
    const int after_active = backend_active();
    const int after_vm = read_v_mode();
    {
        const int after = monitor_caps(&used);
        log_monitor_caps(phase, after_active == UW_MODE_MENU_UW
                         ? "after recompute: output is mode 81" : "after recompute: output is not mode 81",
                         after, used);
    }
    log_owner_line("after recompute", after_vm, after_active, &after_os);
    uw_seen_vm = after_vm;
    uw_seen_active = after_active;
    if (after_os.ok) uw_seen_owner = after_os.owner;
    if (ok && rc == 0 && after_active == UW_MODE_MENU_UW && (!after_os.ok || after_os.owner == 0xffffffffu)) {
        uw_boot_applied = 1;
        uw_boot_fails = 0;
        say("%s: system mode recomputed to 81 in %ld ms (owner=0x%x)", phase, uw_now() - begun,
            after_os.ok ? after_os.owner : 0xffffffffu);
    } else {
        long backoff = 2000L << (uw_boot_fails > 4 ? 4 : uw_boot_fails);
        if (backoff > 30000) backoff = 30000;
        uw_boot_fails++;
        uw_boot_next_ms = uw_now() + backoff;
        say("%s: recompute did not reach mode 81 with owner=0xffffffff (ok=%d rc=0x%x active=%d owner=0x%x); next try in %ld ms",
            phase, ok, (unsigned)rc, after_active, after_os.ok ? after_os.owner : 0xffffffffu, backoff);
    }
    uw_boot_startup = 0;
}

/* v3.7: the label watcher runs on its own thread (uw_label_start). The server tick is backend_tick's (v3.8). */

static void backend_status_extra(char *out, size_t size)
{
    diag_read();
    if (!diag_av_ok) {
        snprintf(out, size, " site=%02x%02x s2=%02x s3=%02x s4=%s s5=%s av=unreadable lbl=%s ui=%s",
                 diag_site_ok ? diag_site[0] : 0, diag_site_ok ? diag_site[1] : 0,
                 diag_site2_ok ? diag_site2 : 0, diag_site3_ok ? diag_site3 : 0,
                 diag_cave_state(), diag_hook_state(),
                 fw == TESTED_FW ? (uwl_label_ok ? "ok lblv=315" : "watch lblv=315") : "off lblv=315", uw_ui_state());
        return;
    }
    snprintf(out, size,
             " site=%02x%02x s2=%02x s3=%02x s4=%s s5=%s vm=%u c1440=%u f=%02x%02x%02x%02x%02x fake=%x off=%02x%02x/%02x/%02x use=%02x%02x/%02x/%02x"
             " hdmi=%x/%x/%x mode=%d own=%x enc=%02x/%02x/%02x/%02x lbl=%s ui=%s",
             diag_site_ok ? diag_site[0] : 0, diag_site_ok ? diag_site[1] : 0,
             diag_site2_ok ? diag_site2 : 0, diag_site3_ok ? diag_site3 : 0,
             diag_cave_state(), diag_hook_state(),
             rd32(diag_av + AVMGR_V_MODE), rd32(diag_av + AVMGR_1440P_CONFIRMED),
             diag_av[AVMGR_FLAGS + 1], diag_av[AVMGR_FLAGS + 3], diag_av[AVMGR_FLAGS + 5],
             diag_av[AVMGR_FLAGS + 8], diag_av[AVMGR_FLAGS + 0x11], rd32(diag_av + 0x4760),
             diag_av[AVMGR_MON_ORIG + 3], diag_av[AVMGR_MON_ORIG + 2],
             diag_av[AVMGR_MON_ORIG + MON_CAP_392], diag_av[AVMGR_MON_ORIG + MON_CAP_3B9],
             diag_av[AVMGR_MON_USED + 3], diag_av[AVMGR_MON_USED + 2],
             diag_av[AVMGR_MON_USED + MON_CAP_392], diag_av[AVMGR_MON_USED + MON_CAP_3B9],
             rd32(diag_av + AVMGR_CUR_HDMI + 0x14), rd32(diag_av + AVMGR_CUR_HDMI + 0x10),
             rd32(diag_av + AVMGR_CUR_HDMI + 0x1c), backend_active(), rd32(diag_av + AVMGR_OWNER),
             diag_av[AVMGR_MON_USED + 0x78], diag_av[AVMGR_MON_USED + 0x358],
             rd16(diag_av + AVMGR_MON_USED + 0x350), rd16(diag_av + AVMGR_MON_USED + 0x354),
             fw == TESTED_FW ? (uwl_label_ok ? "ok lblv=315" : "watch lblv=315") : "off lblv=315", uw_ui_state());
}

/* v3.10/v3.11: if the daemon dies from a fatal signal, leave a line in the log that says where.
 * Async-signal-safe: writes directly to uw_log_fd without snprintf, stdio, or any locks. */
static volatile const char *uw_step = "start";
static volatile int uw_log_fd = -1;
static void uw_write_str(int fd, const char *s)
{
    size_t len = 0;
    while (s && s[len]) len++;
    if (len) { ssize_t w = write(fd, s, len); (void)w; }
}
static void uw_write_int(int fd, int v)
{
    char buf[16];
    int i = (int)sizeof(buf);
    unsigned int u = v < 0 ? (unsigned int)(-(long)v) : (unsigned int)v;
    if (u == 0) buf[--i] = '0';
    while (u > 0) { buf[--i] = (char)('0' + (u % 10)); u /= 10; }
    if (v < 0) buf[--i] = '-';
    ssize_t w = write(fd, buf + i, sizeof(buf) - (size_t)i);
    (void)w;
}
static void uw_crash_marker(int sig)
{
    const int fd = uw_log_fd;
    if (fd >= 0) {
        uw_write_str(fd, "[crash] " TOOL " " VERSION " signal=");
        uw_write_int(fd, sig);
        uw_write_str(fd, " step=");
        uw_write_str(fd, (const char *)uw_step);
        uw_write_str(fd, "\n");
        fsync(fd);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}
static void uw_install_crash_marker(void)
{
    static const int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = uw_crash_marker;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND;
    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) sigaction(sigs[i], &sa, NULL);
}
#define UW_STEP(name) (uw_step = (name))

static void open_log(void)
{
    struct stat status;
    mkdir(LOG_DIR, 0777);
    if (!stat(LOG, &status) && status.st_size > 256 * 1024) rename(LOG, LOG ".old");
    logfile = fopen(LOG, "a");
    uw_log_fd = logfile ? fileno(logfile) : -1;
}

int main(void)
{
    static const struct uw_backend backend = {
        .patch = backend_patch, .patch_check = backend_patch_check, .init = backend_init,
        .change = backend_change, .active = backend_active, .log = backend_log,
        .diag = backend_diag, .status_extra = backend_status_extra,
        .menu_ultrawide = backend_menu_ultrawide,
        .tick = backend_tick, .tick_ms = 500,
    };
    int result, patched;
    char text[256];

    signal(SIGPIPE, SIG_IGN);
    open_log();
    /* v3.11: write an ultra-early line before enabling uw_kmem or touching any kernel call,
     * so even an early failure leaves evidence in uw-patcher.log. */
    if (uw_log_fd >= 0) {
        uw_write_str(uw_log_fd, "[early] " TOOL " " VERSION " entered main()\n");
        fsync(uw_log_fd);
    }
    uw_install_crash_marker();
    UW_STEP("kmem_enable");
    uw_kmem_enable();
    if (!logfile) notify(TOOL ": can't write " LOG);
    UW_STEP("get_fw_version");
    fw = kernel_get_fw_version();
    say("---- " TOOL " " VERSION " starting, pid=%d firmware=0x%08x (crt_kmem_early=%lu)",
        getpid(), fw, uw_kmem_early);

    /* Stop any standalone legacy uw-label-patcher on 127.0.0.1:9441 first. */
    uw_label_stop_legacy();

    /* One at a time. If an older pre-v3.15 daemon (STATUS lacks lblv=315) is running, ask it to quit
     * and take over port 9440 so the integrated label daemon and 1080i hook become active. */
    result = uw_hdmi_ping();
    if (result == UW_HDMI_OK || result == UW_HDMI_E_TIMEOUT) {
        int is_cur = (uw_hdmi_request("STATUS\n", 2000) == UW_HDMI_OK &&
                      strstr(uw_hdmi_last()->line, "lblv=315") != NULL);
        if (!is_cur) {
            say("older uw-patcher on 127.0.0.1:%d: asking it to quit so " VERSION " takes over", UW_PORT);
            (void)uw_hdmi_request("QUIT\n", UW_HDMI_CHANGE_MS);
            for (int i = 0; i < 50 && uw_hdmi_ping() != UW_HDMI_E_UNREACHABLE; i++) usleep(100000);
        } else {
            patched = (backend_patch_check() == 1 && menu_hook_in_place()) || apply_patch();
            say("already running (%s), patch=%d: nothing else to do", result ? "busy" : uw_hdmi_last()->line, patched);
            say("  1080i menu    : %s", menu_hook_in_place() ? "sends 3440x1440" : "NOT patched");
            notify(!patched ? TOOL ": already running, but the patch is not in place" :
                   menu_hook_in_place() ? TOOL ": already running, 1080i->3440x1440 hook on" : TOOL ": already running, 1080i hook off");
            printf(TOOL " " VERSION ": already running, patch=%d\n", patched);
            if (logfile) { fclose(logfile); logfile = NULL; uw_log_fd = -1; }
            uw_kmem_disable();
            return 0;
        }
    }

    /* Whoever sent this payload may wait for its output to end before going on. */
    printf(TOOL " " VERSION ": starting, log in " LOG "\n");
    fflush(stdout);
    if ((result = open("/dev/null", O_RDWR)) >= 0) {
        dup2(result, 0);
        dup2(result, 1);
        dup2(result, 2);
        if (result > 2) close(result);
    }
    syscall(SYS_thr_set_name, -1, "uw-patcher.elf");

    UW_STEP("apply_patch");
    patched = apply_patch();
    uw.ops = &backend;
    UW_STEP("load libSceIpmi/libSceAvSetting");
    load_result = addresses_ok() ? load_libraries() : -1;
    UW_STEP("connect to the AV service");
    if (!load_result) (void)uw_connect(uw_now() + 15000);   /* it may wait 10 s for the boot to end */
    UW_STEP("startup status");
    say(TOOL " " VERSION " status");
    say("  firmware      : 0x%08x%s", fw, fw == TESTED_FW ? "" : addresses_ok() ? " (not tested, same code as 0x13400002)" : " (other code than 0x13400002: no mode can be changed)");
    say("  patch         : %s", patched ? "in place (0x43e003 EB 0C, 0x43fcc8 F7, 0x433c5c 02)" : "NOT in place");
    say("  1080i menu    : %s", menu_hook_in_place() ? "sends 3440x1440 (0x49b384 cave, 0x4d41b8 jt[1])" :
        menu_skipped ? "hook SKIPPED, 1080i is selected: installed automatically when Settings leaves 1080i" : "NOT patched");
    say("  label daemon  : %s (starts after startup diag)", fw == TESTED_FW ? "ready (1080i -> 3440x1440, 1440p untouched)" : "off (fw mismatch)");
    say("  libSceIpmi    : %s (0x%08x)", ipmi_handle >= 0 ? "loaded" : "NOT loaded", (unsigned)ipmi_handle);
    say("  SceAvSetting  : %s (load 0x%08x, sceAvSettingInit 0x%08x)", uw.ipmi ? "connected" : "NOT connected",
        (unsigned)load_result, (unsigned)init_result);
    say("  kernel lock   : %lu calls, %lu waited, %lu crt/early bypassed (v3.11)",
        uw_kmem_calls, uw_kmem_waits, uw_kmem_early);
    UW_STEP("startup diag");
    backend_diag("startup");
    /* v3.11: start the label watcher thread only after apply_patch, load_libraries, uw_connect,
     * and startup status/diag are flushed to disk, so startup runs completely single-threaded. */
    UW_STEP("label watcher start");
    if (fw == TESTED_FW) uw_label_start();
    else say("label: skipped on firmware 0x%08x (NPXS40008 offsets are 0x%08x only)", fw, TESTED_FW);
    UW_STEP("interface watcher start");
    if (fw == TESTED_FW) {
        tell_ui(backend_active());
        uw_ui_start();
        /* a moment for its first pass, for the notification */
        for (int i = 0; i < 20 && !strcmp(uw_ui_state(), "idle") && backend_active() == UW_MODE_MENU_UW; i++) usleep(50000);
    } else say("ui: skipped on firmware 0x%08x (offsets are 0x%08x only)", fw, TESTED_FW);
    UW_STEP("startup notify");

    snprintf(text, sizeof(text), TOOL " " VERSION ": patch=%s ipmi=%s menu1080i=%s lbl=%s ui=%s, 127.0.0.1:%d", patched ? "ok" : "FAILED",
             uw.ipmi ? "ok" : "FAILED", menu_hook_in_place() ? "on" : menu_skipped ? "skipped" : "off",
             fw == TESTED_FW ? (uwl_label_ok ? "ok" : "watch") : "off", uw_ui_state(), UW_PORT);
    if (fw != TESTED_FW && addresses_ok()) {
        const size_t used = strlen(text);
        snprintf(text + used, sizeof(text) - used, ". Firmware %x.%02x is not tested: please report how it goes, " REPORT_URL,
                 fw >> 24, fw >> 16 & 0xff);
    }
    notify(text);
    say("startup: entering the server loop (label watcher thread %s)",
        fw == TESTED_FW ? "running" : "off");
    UW_STEP("server loop");
    result = uw_server(&backend);
    uw_ui_stop();       /* puts the interface back */
    say("ending: %s", result ? "the port is taken" : "asked to quit");
    if (result) notify(TOOL ": port 9440 is taken by another program");
    if (logfile) fclose(logfile);
    _exit(result);      /* the libraries stay loaded: a call given up on may still be in them */
}

#endif
