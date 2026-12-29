/* test-uw-ui.c -- uw_ui.h on a PC, against a pretend interface: its known code, its viewports and camera, and
 * the routines of uw_ui_cave.S, which run for real. Built and run by build-uw-patcher.sh. Needs an x86-64 with AVX. */
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>

/* The watcher's clock is the test's, so that restarts and retries need no waiting. */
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
#include "uw_ui.h"

#define BASE   0x80b204000ull
#define HEAP   0x884000000ull
#define W_VA   (HEAP + 0x100)
#define H_VA   (HEAP + 0x104)
#define CAM_ST (HEAP + 0x208)
#define CAM    (HEAP + 0x400)

#define R_ST   (HEAP + 0x210)
#define REND   (HEAP + 0x500)
#define VIEW   (HEAP + 0x800)
#define SCALE  (HEAP + 0x900)
#define GLOBAL (HEAP + 0x910)
#define FADE   (HEAP + 0x919)
#define OFFSCR (HEAP + 0xa00)
#define SCENE  (HEAP + 0xb00)
#define HALF   (HEAP + 0xc00)

#define IMAGE 0x10a0000
static uint8_t *image, heap[0x1000], before[0x1000], image0[IMAGE]; /* image is executable, for the routines */
static int writes, fail_at, checks, failures, redraw;
static void update(uint64_t v);

static uint8_t *at(uint64_t va, size_t len)
{
    if (va >= BASE && va + len <= BASE + IMAGE) return image + (va - BASE);
    if (va >= HEAP && va + len <= HEAP + sizeof(heap)) return heap + (va - HEAP);
    return NULL;
}
static int fr(void *c, uint64_t va, void *buf, size_t len)
{
    (void)c;
    uint8_t *p = at(va, len);
    if (!p) return -1;
    memcpy(buf, p, len);
    return 0;
}
static int is_code(uint64_t va, size_t len)
{
    for (int i = 0; i < UWI_CODE; i++) if (va == BASE + uwi_code[i].off && len == 1) return 1;
    if ((va == BASE + UWI_HOOK_CLIP || va == BASE + UWI_HOOK_DRAW) && len == 8 && !(va & 7)) return 1;
    if (va == BASE + UWI_CAVE && len == sizeof(uwi_cave)) return 1;
    return (va == BASE + UWI_FULL_SCALE || va == BASE + UWI_FULL_OFFSET) && len == 4;
}
static int fw(void *c, uint64_t va, const void *buf, size_t len)
{
    (void)c;
    uint8_t *p = at(va, len);
    if (!p || (va < HEAP && !is_code(va, len)) || ++writes == fail_at) return -1; /* only the listed code bytes */
    memcpy(p, buf, len);
    if (redraw) { update(VIEW); update(SCENE); update(HALF); update(OFFSCR); }
    return 0;
}

static void p32(uint64_t va, uint32_t v) { memcpy(at(va, 4), &v, 4); }
static void pf(uint64_t va, float v) { memcpy(at(va, 4), &v, 4); }
static void p64(uint64_t va, uint64_t v) { memcpy(at(va, 8), &v, 8); }

static float gf(uint64_t va) { float f; memcpy(&f, at(va, 4), 4); return f; }
static uint32_t g32(uint64_t va) { uint32_t v; memcpy(&v, at(va, 4), 4); return v; }

static void viewport(uint64_t v, float width, int detached)
{
    memset(at(v, 0x60), 0, 0x60);
    pf(v + 0x28, width); pf(v + 0x2c, 1080);
    *at(v + 0x18, 1) = 1;
    *at(v + 0x1c, 1) = (uint8_t)detached;
}

/* UIViewport::updateCache without a global viewport and with safe area scaling off, using the constant in the image. */
static void update(uint64_t v)
{
    if (gf(v + 0x58) != gf(SCALE)) { pf(v + 0x58, gf(SCALE)); *at(v + 0x18, 1) = 1; }
    if (!*at(v + 0x18, 1)) return;
    int full = gf(v + 0x20) == 0 && gf(v + 0x24) == 0 && gf(v + 0x28) == 1920 && gf(v + 0x2c) == 1080;
    *at(v + 0x1a, 1) = *at(v + 0x19, 1) = (uint8_t)full;
    pf(v + 0x30, full ? gf(BASE + UWI_FULL_SCALE) : gf(v + 0x28) / 1920);
    pf(v + 0x34, full ? 1 : gf(v + 0x2c) / 1080);
    pf(v + 0x38, gf(v + 0x20)); pf(v + 0x3c, gf(v + 0x24));
    pf(v + 0x40, full ? gf(BASE + UWI_FULL_OFFSET) : 0); pf(v + 0x44, 0);
    pf(v + 0x48, gf(v + image[0x111a8b])); pf(v + 0x4c, gf(v + 0x3c)); /* the displacement byte in the image */
    pf(v + 0x50, gf(v + 0x30)); pf(v + 0x54, gf(v + 0x34));
    *at(v + 0x18, 1) = 0;
}

static void frame(void) { update(VIEW); update(SCENE); update(HALF); update(OFFSCR); }

static void reset(void)
{
    memset(image, 0, IMAGE);
    memset(heap, 0xab, sizeof(heap));
    for (int i = 0; i < UWI_SIGS; i++) memcpy(image + uwi_sigs[i].at, uwi_sigs[i].bytes, uwi_sigs[i].len);
    p64(BASE + UWI_SLOT_FADE, FADE);
    *at(FADE, 1) = 0;
    p64(BASE + UWI_SLOT_RENDER, R_ST);
    p64(BASE + UWI_SLOT_SCALE, SCALE);
    p64(BASE + UWI_SLOT_GLOBAL, GLOBAL);
    p64(R_ST, REND);
    p64(REND + 0x28, VIEW);
    p64(REND + 0x30, OFFSCR);
    p64(REND + 0x110, 0x884512340ull);
    *at(REND + 0x128, 1) = 0;
    viewport(VIEW, 1920, 0);
    viewport(SCENE, 1920, 0);
    viewport(HALF, 960, 0);
    viewport(OFFSCR, 1920, 1);
    pf(SCALE, 1); p64(GLOBAL, 0);
    p64(BASE + UWI_SLOT_W, W_VA);
    p64(BASE + UWI_SLOT_H, H_VA);
    p64(BASE + UWI_SLOT_CAM, CAM_ST);
    p64(CAM_ST, CAM);
    p32(W_VA, 1920); p32(H_VA, 1080);
    pf(CAM + 0x10, 960); pf(CAM + 0x14, 540);
    pf(CAM + 0x28, 960); pf(CAM + 0x2c, 540); pf(CAM + 0x30, -1000);
    pf(CAM + 0x34, 1080 * 0.005f); pf(CAM + 0x38, -1080 * 0.005f);
    pf(CAM + 0x3c, -1920 * 0.005f); pf(CAM + 0x40, 1920 * 0.005f);
    frame();
    memcpy(before, heap, sizeof(heap));
    memcpy(image0, image, IMAGE);
    writes = 0;
    fail_at = 0;
}

/* A frame after undoing, every viewport draws as before. Then the interface sets the safe area scale, as it does every
 * second, and everything is exactly as before; the unused space may keep the routines. */
static int clean(void)
{
    static const uint64_t whole[] = { VIEW, SCENE, OFFSCR };
    frame();
    for (int i = 0; i < 3; i++)
        if (gf(whole[i] + 0x30) != 1 || gf(whole[i] + 0x50) != 1 || gf(whole[i] + 0x48) != 0 || gf(whole[i] + 0x40) != 0) return 0;
    if (fabsf(gf(SCALE) - 1) > 0.00001f) return 0;
    pf(SCALE, 1);
    frame();
    static const uint8_t zero[sizeof(uwi_cave)];
    uint8_t *c = image + UWI_CAVE;
    return !memcmp(before, heap, sizeof(heap)) && (!memcmp(c, zero, sizeof(zero)) || !memcmp(c, uwi_cave, sizeof(zero))) &&
           !memcmp(image0, image, UWI_CAVE) &&
           !memcmp(image0 + UWI_CAVE + sizeof(zero), c + sizeof(zero), IMAGE - UWI_CAVE - sizeof(zero));
}
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)


/* Runs the patched code itself: enters at the changed instruction and comes back where the original code goes on. */
void run_clip(float box[4], void *entry);
void run_draw(float m[16], float *w, void *renderer, void *entry);
__asm__(".intel_syntax noprefix\n"
        ".globl run_clip\nrun_clip:\n push rbp\n mov rbp, rsp\n sub rsp, 0x80\n push rdi\n push rdi\n"
        " vmovss xmm0, [rdi]\n vmovss xmm1, [rdi+4]\n vmovss xmm2, [rdi+8]\n vmovss xmm3, [rdi+12]\n"
        " lea r11, [rip+1f]\n jmp rsi\n1: pop rdi\n pop rdi\n vmovss xmm3, [rbp-0x60]\n"
        " vmovss [rdi], xmm0\n vmovss [rdi+4], xmm1\n vmovss [rdi+8], xmm2\n vmovss [rdi+12], xmm3\n leave\n ret\n"
        ".globl run_draw\nrun_draw:\n push rbp\n mov rbp, rsp\n push rbx\n push rdi\n push rsi\n push rdi\n sub rsp, 0xc0\n"
        " mov rbx, rdx\n vmovups ymm0, [rdi]\n vmovups [rsp+0x60], ymm0\n vmovups ymm0, [rdi+32]\n vmovups [rsp+0x80], ymm0\n"
        " vmovss xmm3, [rsi]\n vmulss xmm0, xmm3, [rsp+0x60]\n lea r11, [rip+1f]\n jmp rcx\n"
        "1: mov rdi, [rbp-0x10]\n mov rsi, [rbp-0x18]\n vmovss [rsi], xmm3\n"
        " vmovups ymm0, [rsp+0x60]\n vmovups [rdi], ymm0\n vmovups ymm0, [rsp+0x80]\n vmovups [rdi+32], ymm0\n"
        " mov rbx, [rbp-8]\n leave\n ret\n"
        ".att_syntax prefix\n");

static uint8_t renderer[0x400];

/* Screen edges, as logical x of the camera, of a box drawn with width w at world x with a horizontal zoom. */
static void drawn(float x, float zoom, float w, int offscreen, float out[2])
{
    float m[16] = { 0 };
    memcpy(renderer + 0x240, &offscreen, 4);
    /* perspective camera: w = distance 1000, x = ndc * w */
    m[0] = zoom / 1290 * 1000; m[5] = -1000 / 540.0f; m[12] = (x - 960) / 1290 * 1000; m[13] = 1000; m[15] = 1000;
    float m0[16], t = w;
    memcpy(m0, m, sizeof(m));
    run_draw(m, &t, renderer, image + UWI_HOOK_DRAW);
    out[0] = m[12] / m[15] * 1290 + 960;
    out[1] = (m[12] + m[0]) / m[15] * 1290 + 960;      /* the first value is already multiplied by the width */
    CHECK(isnan(w) || fabsf(m[0] - m0[0] * t) < 0.5f);
    for (int i = 1; i < 12; i++) CHECK(m[i] == m0[i]);
    CHECK(m[13] == m0[13] && m[14] == m0[14] && m[15] == m0[15]);
}

static void clip_case(float x, float w, float x2, float w2)
{
    float b[4] = { x, 12, w, 34 };
    run_clip(b, image + UWI_HOOK_CLIP + 1);
    CHECK(fabsf(b[0] - x2) < 0.01f && fabsf(b[2] - w2) < 0.01f && b[1] == 12 && b[3] == 34);
}

static void routines(void)
{
    /* jmp r11 where the original code goes on; both are past the changed instruction */
    static const uint8_t back[3] = { 0x41, 0xff, 0xe3 };
    CHECK(image[UWI_HOOK_CLIP] == 0x07 && image[UWI_HOOK_CLIP + 6] == 0xc5 && image[UWI_HOOK_CLIP + 7] == 0xfa);
    CHECK(image[UWI_HOOK_DRAW + 5] == 0x90 && image[UWI_HOOK_DRAW + 6] == 0xc5 && image[UWI_HOOK_DRAW + 7] == 0xe2);
    memcpy(image + 0x10ca06, back, 3);
    memcpy(image + 0x108f8e, back, 3);

    /* like on the console: the routines can be executed but not read, where this processor supports it */
    CHECK(!mprotect(image + (UWI_CAVE & ~0xffful), 0x1000, PROT_EXEC));

    clip_case(0, 1920, -330, 2580);     /* whole canvas: whole screen */
    clip_case(-50, 2020, -330, 2580);
    clip_case(-400, 2700, -330, 2580);
    clip_case(0, 500, -330, 830);       /* touches one side */
    clip_case(1500, 420, 1500, 750);
    clip_case(96, 1728, 96, 1728);      /* inside: unchanged */
    clip_case(1, 1918, 1, 1918);
    clip_case(960, 0, 960, 0);
    { float b[4] = { -500, 0, 100, 5 }; run_clip(b, image + UWI_HOOK_CLIP + 1); CHECK(b[2] <= 0); } /* outside stays empty */

    float e[2];
    drawn(0, 1, 1920, 0, e);    CHECK(fabsf(e[0] + 330) < 0.1f && fabsf(e[1] - 2250) < 0.1f);
    drawn(150, 1, 1920, 0, e);  CHECK(fabsf(e[0] + 180) < 0.1f && fabsf(e[1] - 2400) < 0.1f);
    drawn(-150, 1, 1920, 0, e); CHECK(fabsf(e[0] + 480) < 0.1f && fabsf(e[1] - 2100) < 0.1f);
    drawn(0, 1, 1920, 1, e);    CHECK(fabsf(e[0]) < 0.1f && fabsf(e[1] - 1920) < 0.1f);      /* offscreen image */
    drawn(0, 1, 1919, 0, e);    CHECK(fabsf(e[0]) < 0.1f && fabsf(e[1] - 1919) < 0.1f);
    drawn(96, 1, 400, 0, e);    CHECK(fabsf(e[0] - 96) < 0.1f && fabsf(e[1] - 496) < 0.1f);
    drawn(1920, 1, 1920, 0, e); CHECK(fabsf(e[0] - 1920) < 0.1f && fabsf(e[1] - 3840) < 0.1f); /* page beside the screen */
    drawn(-1920, 1, 1920, 0, e); CHECK(fabsf(e[0] + 1920) < 0.1f && fabsf(e[1]) < 0.1f);
    drawn(0, 1, NAN, 0, e);     CHECK(isnan(e[1]) && fabsf(e[0]) < 0.1f);
    CHECK(!mprotect(image + (UWI_CAVE & ~0xffful), 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC));
}

/* The change itself, without the watcher. */
static void the_change(void)
{
    struct uwi_io io = { fr, fw, NULL };
    struct uwi_field f[UWI_FIELDS];

    reset();
    CHECK(!uwi_prepare(&io, BASE, f));
    CHECK(writes == 0);
    CHECK(!uwi_apply(&io, BASE, f));
    CHECK(g32(W_VA) == 1920 && g32(H_VA) == 1080);
    CHECK(gf(CAM + 0x10) == 960 && gf(CAM + 0x28) == 960);
    CHECK(fabsf(gf(CAM + 0x40) - 12.9f) < 0.001f && gf(CAM + 0x3c) == -gf(CAM + 0x40));
    CHECK(gf(CAM + 0x14) == 540 && gf(CAM + 0x34) == 1080 * 0.005f);
    /* the next frame gives the scale to every full-screen viewport, and only to those */
    frame();
    CHECK(fabsf(gf(VIEW + 0x50) - 0.744186f) < 0.00001f && gf(VIEW + 0x54) == 1);
    CHECK(fabsf(gf(SCENE + 0x50) - 0.744186f) < 0.00001f && gf(SCENE + 0x54) == 1);
    CHECK(fabsf(gf(VIEW + 0x48) - 245.5814f) < 0.001f && fabsf(gf(SCENE + 0x48) - 245.5814f) < 0.001f);
    CHECK(gf(VIEW + 0x4c) == 0 && gf(HALF + 0x48) == 0);
    CHECK(gf(HALF + 0x50) == 0.5f && gf(OFFSCR + 0x50) == 1 && gf(OFFSCR + 0x30) == 1 && gf(OFFSCR + 0x48) == 0);
    CHECK(*at(REND + 0x128, 1) == 0); /* drawing is untouched */
    {
        const float density = 3840 / (float)g32(W_VA);
        CHECK(density == 2);
        /* both paths of updateCache now copy +0x40 to the clip offset: vmovss xmm0, [rcx + 0x40] */
        static const uint8_t load[5] = { 0xc5, 0xfa, 0x10, 0x41, 0x40 };
        CHECK(!memcmp(image + 0x111a3f, load, 5) && !memcmp(image + 0x111a87, load, 5));
        /* every clipping site now reads a renderer byte that is not zero */
        static const uint32_t site[] = { 0x10ca21, 0x10cc20, 0x10d8f4 };
        for (int i = 0; i < 3; i++) {
            uint32_t d;
            memcpy(&d, image + site[i], 4);
            CHECK(d == UWI_FLAG_BYTE && *at(REND + d, 1) != 0);
        }
        /* the short jump keeps its target, the exit that marks the box as having no shortcut */
        CHECK(image[0x10b22b] == 0xeb && image[0x10b22c] == 0x26 && 0x10b22d + 0x26 == 0x10b1d0 + 0x83);
        /* plain box, rounded box and drawing agree on the pixel for any logical x */
        for (float x = -330; x <= 2250; x += 129) {
            float px = ((x - gf(CAM + 0x10)) / 100 / gf(CAM + 0x40) + 1) * 1920;
            float ndc = (x - gf(CAM + 0x10)) / 100 / gf(CAM + 0x40);
            float plain = (gf(SCENE + 0x48) + x * gf(SCENE + 0x50)) * density, round = (ndc + 1) * 960 * density;
            CHECK(fabsf(plain - px) < 0.05f && fabsf(round - px) < 0.05f);
            CHECK(px > -0.05f && px < 3840.05f);
        }
    }
    CHECK(*at(FADE, 1) == 1 && *at(FADE - 1, 1) == 0xab && *at(FADE + 1, 1) == 0xab);
    CHECK(uwi_prepare(&io, BASE, f) != NULL); /* second run is refused while the first is on */
    CHECK(uwi_restore(&io, f, UWI_FIELDS) == 0);
    CHECK(clean() && !memcmp(image + UWI_CAVE, uwi_cave, sizeof(uwi_cave)));
    writes = 0;
    CHECK(!uwi_prepare(&io, BASE, f) && writes == 0); /* and works after it, with the routines still there */
    CHECK(!uwi_apply(&io, BASE, f));
    routines();

    /* the screen viewport must not be the one used for offscreen images */
    reset();
    p64(REND + 0x30, VIEW);
    CHECK(uwi_prepare(&io, BASE, f) != NULL && writes == 0);

    /* reassert: nothing to do, then a reset by the interface, then an unknown value */
    reset();
    uwi_prepare(&io, BASE, f);
    uwi_apply(&io, BASE, f);
    writes = 0;
    CHECK(uwi_reassert(&io, f) == 0 && writes == 0);
    update(VIEW); update(SCENE); update(OFFSCR);
    CHECK(uwi_reassert(&io, f) == 0);
    *at(FADE, 1) = 0; pf(CAM + 0x40, 1920 * 0.005f); pf(CAM + 0x3c, -1920 * 0.005f);
    CHECK(uwi_reassert(&io, f) == (1u | 1u << UWI_CAMERA));
    CHECK(*at(FADE, 1) == 1 && fabsf(gf(CAM + 0x40) - 12.9f) < 0.001f && gf(CAM + 0x3c) == -gf(CAM + 0x40));
    pf(CAM + 0x40, 5);
    CHECK(uwi_reassert(&io, f) == 0 && gf(CAM + 0x40) == 5); /* unknown value */

    pf(CAM + 0x40, UWI_WIDTH * 0.005f);

    /* the interface resets the safe area scale: screens keep the scale, the offscreen one is put right again */
    pf(SCALE, 1);
    update(VIEW); update(SCENE); update(OFFSCR);
    CHECK(fabsf(gf(SCENE + 0x50) - 0.744186f) < 0.00001f);
    CHECK(gf(OFFSCR + 0x50) != 1);
    CHECK(uwi_reassert(&io, f) != 0);
    update(VIEW); update(SCENE); update(OFFSCR);
    CHECK(gf(OFFSCR + 0x50) == 1 && gf(OFFSCR + 0x30) == 1 && fabsf(gf(SCENE + 0x50) - 0.744186f) < 0.00001f);
    CHECK(gf(OFFSCR + 0x48) == 0 && gf(OFFSCR + 0x40) == 0);
    CHECK(uwi_restore(&io, f, UWI_FIELDS) == 0);
    CHECK(clean());

    /* restoring while the interface draws after every write still ends with scale 1 everywhere */
    reset();
    uwi_prepare(&io, BASE, f);
    uwi_apply(&io, BASE, f);
    update(VIEW); update(SCENE); update(HALF); update(OFFSCR);
    redraw = 1;
    CHECK(uwi_restore(&io, f, UWI_FIELDS) == 0);
    redraw = 0;
    CHECK(clean());

    /* applying while the interface draws: right after one more pass of the watch loop */
    reset();
    uwi_prepare(&io, BASE, f);
    redraw = 1;
    int applied = uwi_apply(&io, BASE, f);
    redraw = 0;
    CHECK(!applied);
    uwi_reassert(&io, f);
    frame();
    CHECK(fabsf(gf(SCENE + 0x50) - 0.744186f) < 0.00001f && fabsf(gf(VIEW + 0x50) - 0.744186f) < 0.00001f);
    CHECK(gf(OFFSCR + 0x50) == 1 && gf(OFFSCR + 0x30) == 1 && gf(HALF + 0x50) == 0.5f);

    /* the interface has just set the safe area scale to what it was before the change: undoing still updates all */
    reset();
    uwi_prepare(&io, BASE, f);
    uwi_apply(&io, BASE, f);
    pf(SCALE, 1);
    frame();
    CHECK(uwi_restore(&io, f, UWI_FIELDS) == 0 && clean());

    /* a camera the interface moved in the meantime is its own */
    reset();
    uwi_prepare(&io, BASE, f);
    uwi_apply(&io, BASE, f);
    pf(CAM + 0x40, 5);
    CHECK(uwi_restore(&io, f, UWI_FIELDS) == 0 && gf(CAM + 0x40) == 5);

    /* offscreen viewport that was never used: still ends at scale 1, and is calculated again after the test */
    reset();
    viewport(OFFSCR, 1920, 1);
    CHECK(!uwi_prepare(&io, BASE, f) && !uwi_apply(&io, BASE, f));
    update(OFFSCR);
    CHECK(gf(OFFSCR + 0x50) == 1 && gf(OFFSCR + 0x30) == 1 && gf(OFFSCR + 0x54) == 1);
    CHECK(uwi_restore(&io, f, UWI_FIELDS) == 0 && clean());

    /* offscreen viewport of another size: not touched */
    reset();
    viewport(OFFSCR, 1024, 1);
    update(OFFSCR);
    CHECK(!uwi_prepare(&io, BASE, f) && !uwi_apply(&io, BASE, f));
    update(OFFSCR);
    CHECK(fabsf(gf(OFFSCR + 0x50) - 1024 / 1920.0f) < 0.00001f && uwi_reassert(&io, f) == 0);

    reset();
    uwi_prepare(&io, BASE, f);
    uwi_apply(&io, BASE, f);
    CHECK(uwi_restore(&io, f, UWI_FIELDS) == 0);
    CHECK(clean());

    /* every possible single write failure leaves the memory as it was */
    for (int n = 1; n <= UWI_FIELDS + 2; n++) {
        reset();
        uwi_prepare(&io, BASE, f);
        fail_at = n;
        CHECK(uwi_apply(&io, BASE, f) == -1);
        CHECK(clean());
        fail_at = 0;
        CHECK(!uwi_prepare(&io, BASE, f));
    }

    /* unexpected content: refused, nothing written */
    static const uint64_t bad[] = { BASE + UWI_SIG_INIT, BASE + UWI_SIG_PLACE, BASE + UWI_SLOT_W,
        BASE + UWI_SLOT_H, BASE + UWI_SLOT_CAM, CAM_ST, W_VA, H_VA,
        BASE + UWI_SIG_SETVP, BASE + UWI_SIG_CONVERT, BASE + UWI_SIG_CACHE, BASE + UWI_SIG_RENDER,
        BASE + UWI_SLOT_RENDER, BASE + UWI_SLOT_SCALE, BASE + UWI_SLOT_GLOBAL,
        R_ST, REND + 0x28, VIEW + 0x10, VIEW + 0x14, VIEW + 0x18, VIEW + 0x1c, VIEW + 0x20, VIEW + 0x24,
        VIEW + 0x28, VIEW + 0x2c, VIEW + 0x30, VIEW + 0x34, VIEW + 0x48, VIEW + 0x4c, VIEW + 0x50,
        VIEW + 0x54, VIEW + 0x58, SCALE, GLOBAL,
        REND + 0x114, BASE + UWI_SIG_OFFSAFE, BASE + UWI_SIG_OFFSET, BASE + UWI_SIG_CLIPHOOK,
        BASE + UWI_SIG_DRAWHOOK, BASE + UWI_CAVE, BASE + UWI_CAVE + sizeof(uwi_cave) - 4, BASE + UWI_SIG_SETCLIP, BASE + UWI_SIG_GETCLIP, BASE + UWI_SIG_ADJUST, BASE + UWI_SIG_ROUND, BASE + UWI_SIG_FULL,
        REND + 0x30, OFFSCR + 0x10,
        BASE + UWI_SIG_MVP, BASE + UWI_SIG_FADE, BASE + UWI_SLOT_FADE, FADE,
        CAM + 0x10, CAM + 0x14, CAM + 0x28, CAM + 0x2c,
        CAM + 0x30, CAM + 0x3c, CAM + 0x40 };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        reset();
        p32(bad[i], bad[i] == REND + 0x114 ? 0 : 0xffffffffu); /* NaN as a float, unaligned as a pointer */
        CHECK(uwi_prepare(&io, BASE, f) != NULL);
        CHECK(writes == 0);
    }

}

/* ---- what an earlier run left ---- */
static void leftovers(void)
{
    struct uwi_io io = { fr, fw, NULL };
    struct uwi_field f[UWI_FIELDS];

    reset();
    CHECK(uwi_recover(&io, BASE) == 0 && writes == 0);          /* nothing there, nothing written */
    /* killed after any of its writes */
    for (int n = 1; n <= UWI_FIELDS; n++) {
        reset();
        uwi_prepare(&io, BASE, f);
        fw(NULL, BASE + UWI_CAVE, uwi_cave, sizeof(uwi_cave));
        for (int i = 0; i < n; i++) uwi_put(&io, &f[i], f[i].new_bits);
        frame();
        CHECK(uwi_recover(&io, BASE) == 1 && clean());
        CHECK(!uwi_prepare(&io, BASE, f));
        CHECK(uwi_recover(&io, BASE) == 0);
    }
    /* someone else's bytes: nothing written */
    static const uint64_t other[] = { BASE + 0x10ca21, BASE + 0x111a8b, BASE + UWI_HOOK_CLIP, BASE + UWI_HOOK_DRAW,
        BASE + UWI_FULL_SCALE, BASE + UWI_FULL_OFFSET, FADE, BASE + UWI_SIG_INIT, BASE + UWI_SIG_PLACE };
    for (size_t i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
        reset();
        uwi_prepare(&io, BASE, f);
        uwi_apply(&io, BASE, f);
        *at(other[i], 1) = 0x77;
        writes = 0;
        CHECK(uwi_recover(&io, BASE) == -1 && writes == 0);
    }
}

/* ---- the watcher ---- */
#define PID 88
static int shell_pid = PID, pui_there = 1;
const off_t KERNEL_OFFSET_PROC_P_VMSPACE = 0x200;
unsigned long KERNEL_OFFSET_VMSPACE_P_ROOT = 0x1d0;

intptr_t kernel_get_proc(pid_t pid) { return pid == shell_pid ? 0x10000 : 0; }
int kernel_copyout(intptr_t from, void *to, size_t len)
{
    unsigned long value = 0;
    char name[256] = "";
    switch (from) {
    case 0x103e8: value = 0x50000; break;                       /* proc -> list head -> libkernel -> PUI */
    case 0x50000: value = 0x51000; break;
    case 0x51000: value = pui_there ? 0x52000 : 0; break;
    case 0x51008: value = 0x60000; break;
    case 0x52000: value = 0; break;
    case 0x52008: value = 0x61000; break;
    case 0x52030: value = BASE; break;
    case 0x60000: strcpy(name, "/system/common/lib/libkernel.sprx"); break;
    case 0x61000: strcpy(name, "/system_ex/common_ex/lib/Sce.PlayStation.PUI.dll.sprx"); break;
    default: return -1;
    }
    if (from >= 0x60000) memcpy(to, name, len);
    else memcpy(to, &value, len);
    return 0;
}
int mdbg_copyout(pid_t pid, intptr_t from, void *to, size_t len) { return pid == shell_pid ? fr(NULL, (uint64_t)from, to, len) : -1; }
/* As on the console: mdbg may not write SceShellUI, the fallback does. */
int mdbg_copyin(pid_t pid, const void *from, intptr_t to, size_t len)
{
    (void)pid; (void)from; (void)to; (void)len;
    errno = EPERM;
    return -1;
}
int kernel_proc_copyin(pid_t pid, const void *from, intptr_t to, size_t len) { return pid == shell_pid ? fw(NULL, (uint64_t)to, from, len) : -1; }
int kernel_copyin(const void *from, intptr_t to, size_t len) { (void)from; (void)to; (void)len; return -1; }
int kernel_proc_copyout(pid_t pid, intptr_t from, void *to, size_t len) { (void)pid; (void)from; (void)to; (void)len; return -1; }
int kernel_get_vmem_protection(pid_t pid, intptr_t va, size_t len) { (void)pid; (void)va; (void)len; return 4; }
int kernel_mprotect(pid_t pid, intptr_t va, size_t len, int prot) { (void)pid; (void)va; (void)len; (void)prot; return -1; }
intptr_t kernel_dynlib_dlsym(pid_t pid, uint32_t handle, const char *name) { (void)pid; (void)handle; (void)name; return 0; }
int sysctl(const int *name, unsigned count, void *out, size_t *size, const void *in, size_t in_size)
{
    const struct kinfo_proc one = { sizeof(one), shell_pid, "SceShellUI" };
    (void)name; (void)count; (void)in; (void)in_size;
    if (!out) { *size = 8 * sizeof(one); return 0; }
    *size = shell_pid >= 0 ? sizeof(one) : 0;
    memcpy(out, &one, *size);
    return 0;
}

static void start_over(void)
{
    reset();
    memset(&uwi, 0, sizeof(uwi));
    uwi.pid = -1;
    shell_pid = PID;
    pui_there = 1;
    fake_ms = 1000000;
    logged[0] = 0;
    uw_ui_wide(0);
}
static void pass(int steps) { while (steps--) { uwi_step(); frame(); fake_ms += UWI_POLL_MS; } }
static int is(const char *state) { return !strcmp(uw_ui_state(), state); }
static int adjusted(void) { return fabsf(gf(CAM + 0x40) - 12.9f) < 0.001f && image[0x10ca21] == 0x14; }
static int times(const char *text)
{
    int n = 0;
    for (const char *p = logged; (p = strstr(p, text)); p++) n++;
    return n;
}
/* The interface ends and a new one starts with the original memory. */
static void restart(int pid) { reset(); shell_pid = pid; }

static void follows_the_output(void)
{
    start_over();
    pass(5);
    CHECK(is("idle") && writes == 0 && !logged[0]);             /* 16:9: nothing is written */
    uw_ui_wide(1);
    pass(1);
    CHECK(is("on") && adjusted() && times("adjusted to 21:9") == 1);
    for (int i = 0; i < 200; i++) { if (i % 2) pf(SCALE, 1); pass(1); }
    CHECK(is("on") && adjusted() && times("\n") == 1);          /* put back quietly */
    CHECK(gf(OFFSCR + 0x50) == 1 && fabsf(gf(SCENE + 0x50) - 0.744186f) < 0.00001f);
    uw_ui_wide(0);
    pass(1);
    CHECK(is("idle") && clean() && times("0 field(s) failed") == 1);
    writes = 0;
    pass(20);
    CHECK(writes == 0);
    uw_ui_wide(1);
    pass(1);
    CHECK(is("on") && adjusted());
}

static void follows_the_process(void)
{
    start_over();
    uw_ui_wide(1);
    pass(130);                                                  /* over a minute: not blamed on the change */
    restart(PID + 1);
    pass(5);
    CHECK(is("wait") && writes == 0 && !adjusted());            /* it gets time to load */
    pass(10);
    CHECK(is("on") && adjusted() && times("restarted") == 1);
    shell_pid = -1;                                             /* the list can't be read for a moment */
    pass(2);
    shell_pid = PID + 1;
    pass(1);
    CHECK(is("on") && adjusted() && times("restarted") == 1);

    /* not loaded yet */
    start_over();
    uw_ui_wide(1);
    pui_there = 0;
    pass(20);
    CHECK(is("wait") && writes == 0 && times("not loaded") == 1);
    pui_there = 1;
    pass(30);
    CHECK(is("on") && adjusted());

    /* another screen size while it starts */
    start_over();
    uw_ui_wide(1);
    p32(W_VA, 0);
    pass(20);
    CHECK(is("wait") && writes == 0 && times("not 1920x1080") == 1);
    p32(W_VA, 1920);
    pass(60);
    CHECK(is("on") && adjusted());
}

static void gives_up_when_the_interface_crashes(void)
{
    start_over();
    uw_ui_wide(1);
    pass(10);
    restart(PID + 1);
    pass(20);
    CHECK(is("on"));
    restart(PID + 2);
    pass(400);
    CHECK(is("stopped") && writes == 0 && !adjusted() && times("leaving it alone") == 1);
    restart(PID + 3);
    pass(400);
    CHECK(is("stopped") && writes == 0);
}

static void retries_a_failed_write(void)
{
    start_over();
    uw_ui_wide(1);
    fail_at = 7;
    pass(1);
    CHECK(is("wait") && clean() && times("a write failed and was undone") == 1);
    pass(5);
    CHECK(is("on") && adjusted());
}

static void follows_the_display_area(void)
{
    start_over();
    uw_ui_wide(1);
    pass(3);
    pf(SCALE, 0.9f);
    pass(1);
    CHECK(!adjusted() && image[0x10ca21] == 0x28 && fabsf(gf(SCALE) - 0.9f) < 0.00001f && is("wait"));
    writes = 0;
    pass(300);
    CHECK(writes == 0 && times("display area set in Settings") == 1);
    pf(SCALE, 1);
    pass(70);
    CHECK(is("on") && adjusted());
}

static void undoes_an_earlier_run(void)
{
    struct uwi_io io = { fr, fw, NULL };
    struct uwi_field f[UWI_FIELDS];
    for (int wide = 0; wide < 2; wide++) {
        start_over();
        uwi_prepare(&io, BASE, f);
        uwi_apply(&io, BASE, f);
        frame();
        uw_ui_wide(wide);
        pass(1);
        CHECK(times("an earlier run left") == 1 && clean());
        pass(5);
        CHECK(is(wide ? "on" : "idle") && adjusted() == wide);
    }
    /* uw-unpatcher */
    logged[0] = 0;
    CHECK(uw_ui_unpatch() == 1 && clean() && times("back to normal") == 1);
    writes = 0;
    CHECK(uw_ui_unpatch() == 1 && writes == 0 && times("nothing to undo") == 1);
    *at(BASE + 0x10ca21, 1) = 0x77;
    CHECK(uw_ui_unpatch() == 0 && writes == 0);
    shell_pid = -1;
    CHECK(uw_ui_unpatch() == 0);
}

/* The thread the console runs, ended the way QUIT ends it. */
static void the_thread(void)
{
    start_over();
    uw_ui_stop();                                               /* not started: nothing to do */
    CHECK(is("idle") || is("on") || is("wait"));
    uw_ui_wide(1);
    uw_ui_start();
    for (int i = 0; i < 500 && !is("on"); i++) usleep(10000);
    CHECK(is("on"));
    uw_ui_stop();
    CHECK(is("off") && clean() && times("ending, interface back to normal: 0") == 1);
}

int main(void)
{
    image = mmap(NULL, IMAGE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (image == MAP_FAILED) return 2;
    (void)uw_label_stop_legacy;             /* tested in test-uw-label.c */
    the_change();
    leftovers();
    follows_the_output();
    follows_the_process();
    gives_up_when_the_interface_crashes();
    retries_a_failed_write();
    follows_the_display_area();
    undoes_an_earlier_run();
    the_thread();
    printf("test-uw-ui: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
