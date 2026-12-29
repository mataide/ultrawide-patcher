/* uw_ui.h -- the PS5 interface without distortion while the output is 21:9 (v3.15).
 * Included by uw-patcher.c after uw_label.h, whose process search and clock it uses.
 *
 * The console draws its interface at 1920x1080 units and stretches that over the 21:9 picture. While the output is
 * 21:9 this shows 2580 units instead, with the interface in the middle: 2580 = 1080 * 3440 / 1440, so the stretch
 * gives square pixels. Only SceShellUI is changed, in memory: games draw on their own.
 *
 * Every screen places its content on a fixed 1920 wide canvas, so the canvas, the layout and the centre of the camera
 * stay as they are. Only the camera's left and right edges move: the screen then shows x from -330 to 2250.
 * Rounded boxes and drawing follow the camera. The rest needs help:
 * 1. Plain clip boxes (lists, text) are logical coordinates times the density. They need the scale 1920 / 2580 and an
 *    offset of 330 * 1920 / 2580. A viewport has that scale at +0x50 but uses it only when the renderer's bool +0x128
 *    is set. At the clipping functions one byte changes the bool to +0x114, a byte of a pointer that is never null,
 *    so it reads true. Drawing keeps reading the real bool.
 *    Scenes can have their own viewport, so the scale is changed where all of them get it: the constant 1.0 that
 *    updateCache stores for a full-screen viewport. The offset goes into the constant 0 it stores at +0x40, unused
 *    in a full-screen viewport, and one byte in each of two places copies +0x40 instead of +0x38 to the clip offset
 *    +0x48. A tiny change of the safe area scale makes all viewports update. The renderer's offscreen viewport must
 *    keep scale 1 and offset 0, so right after that it is marked as up to date with those.
 * 2. Clip boxes that reach the edge of the canvas must reach the edge of the screen, and backgrounds as wide as the
 *    canvas must cover the screen. Two jumps lead to small routines (uw_ui_cave.S) in the unused end of the code
 *    segment. Each jump is written as one aligned 8 byte value, because the interface may be running that code.
 * Rounded boxes also have a shortcut that cuts them into simple parts. One byte turns it off, which leaves the
 * path small rounded boxes already take. The soft edge fade of lists is turned off, it can't follow.
 *
 * Offsets are from Sce.PlayStation.PUI.dll of firmware 13.40, checked against the bytes in memory before any write. */
#ifndef UW_UI_H
#define UW_UI_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "uw_ui_cave.h"

#define UWI_WIDTH        2580
#define UWI_SIG_INIT     0x9cc36ul    /* UISystem::InitializeTopMost, sets 1920x1080 */
#define UWI_SIG_PLACE    0x9f9f0ul    /* UISystem::PlaceCamera */
#define UWI_SIG_SETVP    0x107b70ul   /* UIRenderer::SetViewport */
#define UWI_SIG_CONVERT  0x111ba0ul   /* UIViewport::ConvertRectangle + 0x20, reads +0x48..+0x54 */
#define UWI_SIG_CACHE    0x1117d7ul   /* UIViewport::updateCache + 0x47, names the safe scale slot */
#define UWI_SIG_RENDER   0x30731dul   /* Texture::RenderToTexture + 0x2d, names the renderer slot */
#define UWI_SIG_MVP      0x111f20ul   /* UIViewport::ConvertMVPMatrix, default viewport takes the other path */
#define UWI_SIG_FADE     0x10d356ul   /* UIRenderer::updateFadeShader + 0x56, names the fade switch slot */
#define UWI_SIG_SETCLIP  0x10ca18ul   /* UIRenderer::SetClipRegion + 0x78 */
#define UWI_SIG_GETCLIP  0x10cc10ul   /* UIRenderer::GetClipRegion + 0xb0 */
#define UWI_SIG_ADJUST   0x10d8e8ul   /* UIRenderer::AdjustClipAreaByBorderRadius + 0x88 */
#define UWI_SIG_ROUND    0x10b210ul   /* UIRenderer::SetupRoundCornerOptimization + 0x40 */
#define UWI_SIG_FULL     0x111870ul   /* UIViewport::updateCache + 0xe0, full-screen scale */
#define UWI_SIG_OFFSAFE  0x111a30ul   /* UIViewport::updateCache, clip offset with safe area scaling */
#define UWI_SIG_OFFSET   0x111a70ul   /* same method, clip offset without it */
#define UWI_SIG_CLIPHOOK 0x10c9e0ul   /* UIRenderer::SetClipRegion + 0x40 */
#define UWI_SIG_DRAWHOOK 0x108f60ul   /* UIRenderer::DrawTextureRectangle + 0x380 */

#define UWI_SLOT_W       0x10965b0ul  /* -> static UISystem.ScreenWidth */
#define UWI_SLOT_H       0x10965b8ul  /* -> static UISystem.ScreenHeight */
#define UWI_SLOT_CAM     0x10996e8ul  /* -> static main Camera object */
#define UWI_SLOT_FADE    0x1098d08ul  /* -> static bool UIDebug.DisableEdgeFade */
#define UWI_SLOT_RENDER  0x1087de8ul  /* -> static UIRenderer object */
#define UWI_SLOT_SCALE   0x1099578ul  /* -> static safe area scale */
#define UWI_SLOT_GLOBAL  0x109bcf0ul  /* -> static global viewport object, normally null */

#define UWI_HOOK_CLIP    0x10ca00ul   /* 8 bytes with the instruction that stores the clip height at +1 */
#define UWI_HOOK_DRAW    0x108f88ul   /* 8 bytes starting with the store of the matrix' first value */
#define UWI_FULL_SCALE   0x11187cul   /* the constant 1.0 stored at viewport +0x30 */
#define UWI_FULL_OFFSET  0x11188aul   /* the constant 0 stored at viewport +0x40 */

static const uint8_t uwi_sig_init[] = {
    0x48, 0x8b, 0x05, 0x73, 0x99, 0xff, 0x00, 0x48, 0x8b, 0x0d, 0x74, 0x99, 0xff, 0x00, 0x48, 0x8b,
    0x15, 0x2d, 0xc9, 0xff, 0x00, 0x4c, 0x8b, 0x35, 0x36, 0xc9, 0xff, 0x00, 0x48, 0x8b, 0x3d, 0x37,
    0xc9, 0xff, 0x00, 0xc7, 0x00, 0x80, 0x07, 0x00, 0x00, 0xc7, 0x01, 0x38, 0x04, 0x00, 0x00, 0x48
};
static const uint8_t uwi_sig_place[] = {
    0x55, 0x48, 0x89, 0xe5, 0x80, 0x3d, 0xa8, 0xe9, 0xfd, 0x00, 0x00, 0x74, 0x12, 0x48, 0x8b, 0x05,
    0xe4, 0x9c, 0xff, 0x00, 0x48, 0x8b, 0x38, 0x48, 0x8b, 0x07, 0xff, 0x50, 0x68, 0x5d, 0xc3
};

static const uint8_t uwi_sig_setvp[] = {
    0x55, 0x48, 0x89, 0xe5, 0x80, 0x3d, 0x20, 0x76, 0xf7, 0x00, 0x00, 0x49, 0x89, 0xf8, 0x74, 0x49,
    0x48, 0x8b, 0x05, 0x99, 0xff, 0xf7, 0x00, 0x4c, 0x8b, 0x0d, 0xf2, 0x19, 0xf9, 0x00, 0x49, 0x8d,
    0x78, 0x18, 0x49, 0x89, 0x70, 0x18, 0xc1, 0xef, 0x09, 0xc6, 0x04, 0x07, 0x01, 0x41, 0x22, 0x11
};
static const uint8_t uwi_sig_convert[] = {
    0x4c, 0x89, 0xf7, 0xe8, 0xe8, 0xfb, 0xff, 0xff, 0x45, 0x85, 0xe4, 0x74, 0x6f, 0xc4, 0xc1, 0x7a,
    0x10, 0x46, 0x48, 0xc5, 0xfa, 0x10, 0x0b, 0xc4, 0xc1, 0x72, 0x59, 0x4e, 0x50, 0x49, 0x8d, 0x46,
    0x50, 0x49, 0x8d, 0x56, 0x4c, 0x49, 0x8d, 0x4e, 0x54, 0xc5, 0xfa, 0x58, 0xc1, 0xc5, 0xfa, 0x11
};
static const uint8_t uwi_sig_cache[] = {
    0x48, 0x8b, 0x15, 0x9a, 0x7d, 0xf8, 0x00, 0xc5, 0xfa, 0x10, 0x49, 0x58, 0x48, 0x8d, 0x41, 0x58,
    0xc5, 0xfa, 0x10, 0x02, 0xc5, 0xf8, 0x2e, 0xc8, 0x75, 0x02, 0x7b, 0x08, 0xc5, 0xfa, 0x11, 0x00,
    0xc6, 0x41, 0x18, 0x01, 0x80, 0x79, 0x18, 0x00, 0x0f, 0x84, 0x99, 0x02, 0x00, 0x00
};
static const uint8_t uwi_sig_render[] = {
    0x48, 0x8b, 0x05, 0xc4, 0x0a, 0xd8, 0x00
};
static const uint8_t uwi_sig_mvp[] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x50, 0x41, 0x89, 0xd7, 0x48, 0x89, 0xf3,
    0x49, 0x89, 0xfe, 0xe8, 0x58, 0xf8, 0xff, 0xff, 0x41, 0x80, 0x7e, 0x19, 0x00, 0x74, 0x5d, 0x45,
    0x85, 0xff, 0x0f, 0x84, 0x2d, 0x01, 0x00, 0x00, 0xc4, 0xc1, 0x7a, 0x10, 0x46, 0x58, 0xc5, 0xfa
};
static const uint8_t uwi_sig_fade[] = {
    0x48, 0x8b, 0x05, 0xab, 0xb9, 0xf8, 0x00, 0x80, 0x38, 0x00, 0x75, 0xc0, 0x44, 0x8b, 0xbb, 0x00,
    0x02, 0x00, 0x00, 0x41, 0x8b, 0x46, 0x6c, 0x45, 0x85, 0xff, 0x74, 0xb7, 0x44, 0x39, 0xf8, 0x74,
    0xb2, 0x49, 0x83, 0x7e, 0x18, 0x00, 0x74, 0x29, 0x41, 0x8b, 0x76, 0x54, 0x48, 0x8d, 0x93, 0x08
};
static const uint8_t uwi_sig_setclip[] = {
    0x6d, 0x00, 0x48, 0x8b, 0x7b, 0x20, 0x0f, 0xb6, 0x93, 0x28, 0x01, 0x00, 0x00, 0x48, 0x8d, 0x75,
    0xd0, 0xb9, 0x01, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x07, 0xc5, 0xfa, 0x10, 0x45, 0xac, 0xc5, 0xfa,
    0x10, 0x4d, 0xa8, 0xc5, 0xfa, 0x10, 0x55, 0xa4, 0xc5, 0xfa, 0x11, 0x45, 0xd0, 0xc5, 0xfa, 0x11
};
static const uint8_t uwi_sig_getclip[] = {
    0xfa, 0x11, 0x55, 0xd8, 0xc5, 0xfa, 0x11, 0x5d, 0xdc, 0x48, 0x8b, 0x7b, 0x20, 0x0f, 0xb6, 0x93,
    0x28, 0x01, 0x00, 0x00, 0x48, 0x8b, 0x07, 0xe8, 0x54, 0x50, 0x00, 0x00, 0xc5, 0xfa, 0x10, 0x05,
    0x08, 0x38, 0xc5, 0x00, 0xc5, 0xfa, 0x58, 0x4d, 0xd0, 0xc5, 0xfa, 0x2c, 0xc1, 0x41, 0x89, 0x06
};
static const uint8_t uwi_sig_adjust[] = {
    0xf8, 0x11, 0x44, 0x24, 0x40, 0x48, 0x8b, 0x7b, 0x20, 0x0f, 0xb6, 0x93, 0x28, 0x01, 0x00, 0x00,
    0x48, 0x8b, 0x07, 0xe8, 0x80, 0x43, 0x00, 0x00, 0xc4, 0xc1, 0x7a, 0x10, 0x06, 0xc5, 0xfa, 0x10,
    0x54, 0x24, 0x40, 0xc5, 0xf8, 0x2e, 0xc2, 0x77, 0x1c, 0xc5, 0xf9, 0x7e, 0xc0, 0xc5, 0xf8, 0x28
};
static const uint8_t uwi_sig_round[] = {
    0x45, 0xac, 0x00, 0x00, 0x00, 0x00, 0xc7, 0x45, 0xa8, 0x00, 0x00, 0x00, 0x00, 0xc5, 0xd8, 0x57,
    0xe4, 0xc4, 0xc1, 0x78, 0x2e, 0xa4, 0x24, 0x2c, 0x02, 0x00, 0x00, 0x73, 0x26, 0xc4, 0xc1, 0x7a,
    0x10, 0xac, 0x24, 0x38, 0x02, 0x00, 0x00, 0xc4, 0xc1, 0x7a, 0x10, 0xa4, 0x24, 0x2c, 0x02, 0x00
};
static const uint8_t uwi_sig_full[] = {
    0x79, 0x1a, 0x00, 0x0f, 0x84, 0x13, 0x01, 0x00, 0x00, 0xc7, 0x41, 0x30, 0x00, 0x00, 0x80, 0x3f,
    0xc7, 0x41, 0x34, 0x00, 0x00, 0x80, 0x3f, 0xc7, 0x41, 0x40, 0x00, 0x00, 0x00, 0x00, 0xc5, 0xf8,
    0x57, 0xc0, 0xc5, 0xfa, 0x11, 0x41, 0x44, 0x48, 0x83, 0x79, 0x10, 0x00, 0x0f, 0x84, 0x56, 0x01
};

static const uint8_t uwi_sig_offsafe[] = {
    0x50, 0xc5, 0xfa, 0x10, 0x41, 0x34, 0xc5, 0xfa, 0x59, 0x00, 0xc5, 0xfa, 0x11, 0x41, 0x54, 0xc5,
    0xfa, 0x10, 0x41, 0x38, 0xc5, 0xfa, 0x59, 0x00, 0xc5, 0xf2, 0x5c, 0x10, 0xc5, 0xea, 0x59, 0x15,
    0x74, 0xea, 0xc4, 0x00, 0xc5, 0xfa, 0x58, 0xc2, 0xc5, 0xfa, 0x11, 0x41, 0x48, 0xc5, 0xfa, 0x10,
    0x41, 0x3c, 0xc5, 0xfa, 0x59, 0x00, 0xc5, 0xf2, 0x5c, 0x08, 0xc5, 0xf2, 0x59, 0x0d, 0x06, 0xe9
};
static const uint8_t uwi_sig_offset[] = {
    0xc4, 0x00, 0xc5, 0xfa, 0x58, 0xc1, 0xeb, 0x1e, 0xc5, 0xfa, 0x11, 0x41, 0x50, 0xc5, 0xfa, 0x10,
    0x41, 0x34, 0xc5, 0xfa, 0x11, 0x41, 0x54, 0xc5, 0xfa, 0x10, 0x41, 0x38, 0xc5, 0xfa, 0x11, 0x41,
    0x48, 0xc5, 0xfa, 0x10, 0x41, 0x3c, 0xc5, 0xfa, 0x11, 0x41, 0x4c, 0xc6, 0x02, 0x00, 0x5d, 0xc3
};
static const uint8_t uwi_sig_cliphook[] = {
    0x01, 0x00, 0x00, 0x48, 0x8b, 0x4b, 0x10, 0x48, 0x8b, 0x11, 0x8b, 0x49, 0x20, 0x83, 0xf9, 0x02,
    0x0f, 0x84, 0x1f, 0x01, 0x00, 0x00, 0x48, 0x8b, 0x7b, 0x40, 0x48, 0x8d, 0x75, 0xb0, 0x48, 0x8b,
    0x07, 0xc5, 0xfa, 0x11, 0x5d, 0xa0, 0xc5, 0xfa, 0x11, 0x55, 0xa4, 0xc5, 0xfa, 0x11, 0x4d, 0xa8
};
static const uint8_t uwi_sig_drawhook[] = {
    0xc1, 0xc5, 0xfa, 0x58, 0xc2, 0xc5, 0xfa, 0x58, 0x84, 0x24, 0x9c, 0x00, 0x00, 0x00, 0xc5, 0xfa,
    0x11, 0x84, 0x24, 0x9c, 0x00, 0x00, 0x00, 0xc5, 0xe2, 0x59, 0x44, 0x24, 0x60, 0x48, 0x8d, 0x54,
    0x24, 0x60, 0x48, 0x89, 0xdf, 0x4c, 0x89, 0xf6, 0xc5, 0xfa, 0x11, 0x44, 0x24, 0x60, 0xc5, 0xe2,
    0x59, 0x44, 0x24, 0x64, 0xc5, 0xfa, 0x11, 0x44, 0x24, 0x64, 0xc5, 0xe2, 0x59, 0x44, 0x24, 0x68
};

static const struct { uint32_t at, len; const uint8_t *bytes; } uwi_sigs[] = {
#define UWI_SIG(at, bytes) { at, sizeof(bytes), bytes }
    UWI_SIG(UWI_SIG_INIT, uwi_sig_init),         UWI_SIG(UWI_SIG_PLACE, uwi_sig_place),
    UWI_SIG(UWI_SIG_SETVP, uwi_sig_setvp),       UWI_SIG(UWI_SIG_CONVERT, uwi_sig_convert),
    UWI_SIG(UWI_SIG_CACHE, uwi_sig_cache),       UWI_SIG(UWI_SIG_RENDER, uwi_sig_render),
    UWI_SIG(UWI_SIG_MVP, uwi_sig_mvp),           UWI_SIG(UWI_SIG_FADE, uwi_sig_fade),
    UWI_SIG(UWI_SIG_SETCLIP, uwi_sig_setclip),   UWI_SIG(UWI_SIG_GETCLIP, uwi_sig_getclip),
    UWI_SIG(UWI_SIG_ADJUST, uwi_sig_adjust),     UWI_SIG(UWI_SIG_ROUND, uwi_sig_round),
    UWI_SIG(UWI_SIG_FULL, uwi_sig_full),         UWI_SIG(UWI_SIG_OFFSAFE, uwi_sig_offsafe),
    UWI_SIG(UWI_SIG_OFFSET, uwi_sig_offset),     UWI_SIG(UWI_SIG_CLIPHOOK, uwi_sig_cliphook),
    UWI_SIG(UWI_SIG_DRAWHOOK, uwi_sig_drawhook),
#undef UWI_SIG
};
#define UWI_SIGS (int)(sizeof(uwi_sigs) / sizeof(uwi_sigs[0]))

#define UWI_FLAG_BYTE 0x114u  /* renderer +0x110 is a list made in the constructor; byte 4 of its address is 8 */
static const struct { const char *name; uint32_t off; uint8_t from, to; } uwi_code[] = {
    { "clip set", 0x10ca21, 0x28, 0x14 },
    { "clip get", 0x10cc20, 0x28, 0x14 },
    { "clip rounded", 0x10d8f4, 0x28, 0x14 },
    { "round shortcut off", 0x10b22b, 0x73, 0xeb },
    { "clip offset safe", 0x111a43, 0x38, 0x40 },
    { "clip offset", 0x111a8b, 0x38, 0x40 },
};
#define UWI_CODE (int)(sizeof(uwi_code) / sizeof(uwi_code[0]))

/* fade, code bytes, 2 jumps, full-screen scale and offset, safe area scale, 10 offscreen viewport fields, camera.
 * They are written in this order. */
#define UWI_HOOKS     (1 + UWI_CODE)
#define UWI_FULL      (UWI_HOOKS + 2)
#define UWI_SAFE      (UWI_FULL + 2)
#define UWI_OFFSCREEN (UWI_SAFE + 1)
#define UWI_KEEP      10
#define UWI_CAMERA    (UWI_OFFSCREEN + UWI_KEEP)
#define UWI_FIELDS    (UWI_CAMERA + 1)
_Static_assert(sizeof(uwi_cave) <= 0x844000 - UWI_CAVE, "cave size");
_Static_assert(!(UWI_HOOK_CLIP & 7) && !(UWI_HOOK_DRAW & 7), "each jump is one aligned write");

struct uwi_io {
    int (*read)(void *ctx, uint64_t va, void *buf, size_t len);
    int (*write)(void *ctx, uint64_t va, const void *buf, size_t len);
    void *ctx;
};

struct uwi_field {
    const char *name;
    uint64_t va;
    uint64_t old_bits, new_bits;
    uint8_t size;    /* 4, 1 for a bool or a code byte, 8 for a jump */
    uint8_t pin;     /* reassert whatever value it has */
    uint8_t mirror;  /* also write the negated float at va - 4 (camera left edge) */
};

static uint32_t uwi_bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float uwi_float(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static int uwi_near(uint32_t bits, float want) { return __builtin_fabsf(uwi_float(bits) - want) < 0.01f; }

static int uwi_read_ptr(const struct uwi_io *io, uint64_t va, uint64_t *out)
{
    if (io->read(io->ctx, va, out, 8)) return -1;
    return *out < 0x10000 || (*out & 3) ? -1 : 0;
}

static void uwi_set(struct uwi_field *f, const char *name, uint64_t va, int size, uint64_t old_bits, uint64_t new_bits)
{
    *f = (struct uwi_field){ .name = name, .va = va, .old_bits = old_bits, .new_bits = new_bits, .size = (uint8_t)size };
}

/* The first `count` known pieces of code are as in the dump. */
static int uwi_same(const struct uwi_io *io, uint64_t base, int count)
{
    uint8_t code[64];
    for (int i = 0; i < count; i++) {
        _Static_assert(sizeof(uwi_sig_offsafe) <= sizeof(code), "signature size");
        if (uwi_sigs[i].len > sizeof(code) || io->read(io->ctx, base + uwi_sigs[i].at, code, uwi_sigs[i].len) ||
            memcmp(code, uwi_sigs[i].bytes, uwi_sigs[i].len))
            return 0;
    }
    return 1;
}

/* Replaces the `len` byte instruction at `at` bytes into the 8 byte value `code` with a jump. */
static uint64_t uwi_jump(uint64_t code, uint64_t site, unsigned at, unsigned len, uint64_t target)
{
    uint8_t b[8];
    int32_t rel = (int32_t)(int64_t)(target - (site + at + 5));
    memcpy(b, &code, 8);
    b[at] = 0xe9;
    memcpy(b + at + 1, &rel, 4);
    for (unsigned i = 5; i < len; i++) b[at + i] = 0x90;
    memcpy(&code, b, 8);
    return code;
}

/* The routines' space: 1 when unused, 2 when an earlier run left them there, else 0. */
static int uwi_cave_state(const struct uwi_io *io, uint64_t base)
{
    uint8_t now[sizeof(uwi_cave)];
    if (io->read(io->ctx, base + UWI_CAVE, now, sizeof(now))) return 0;
    if (!memcmp(now, uwi_cave, sizeof(now))) return 2;
    for (size_t i = 0; i < sizeof(now); i++) if (now[i]) return 0;
    return 1;
}

/* The fields that are the same in every run: all but the offscreen viewport, which is left empty. */
static void uwi_fixed_fields(struct uwi_field f[UWI_FIELDS], uint64_t base, uint64_t fade, uint64_t scale, uint64_t cam)
{
    const uint32_t one = 0x3f800000u;
    uint64_t clip, draw;
    memset(f, 0, sizeof(*f) * UWI_FIELDS);
    uwi_set(&f[0], "edge fade off", fade, 1, 0, 1);
    for (int i = 0; i < UWI_CODE; i++)
        uwi_set(&f[1 + i], uwi_code[i].name, base + uwi_code[i].off, 1, uwi_code[i].from, uwi_code[i].to);
    memcpy(&clip, uwi_sig_cliphook + (UWI_HOOK_CLIP - UWI_SIG_CLIPHOOK), 8);
    memcpy(&draw, uwi_sig_drawhook + (UWI_HOOK_DRAW - UWI_SIG_DRAWHOOK), 8);
    uwi_set(&f[UWI_HOOKS], "jump clip", base + UWI_HOOK_CLIP, 8, clip,
            uwi_jump(clip, UWI_HOOK_CLIP, 1, 5, UWI_CAVE_CLIP));
    uwi_set(&f[UWI_HOOKS + 1], "jump background", base + UWI_HOOK_DRAW, 8, draw,
            uwi_jump(draw, UWI_HOOK_DRAW, 0, 6, UWI_CAVE_DRAW));
    uwi_set(&f[UWI_FULL], "full-screen scale", base + UWI_FULL_SCALE, 4, one, uwi_bits(1920.0f / UWI_WIDTH));
    uwi_set(&f[UWI_FULL + 1], "full-screen offset", base + UWI_FULL_OFFSET, 4, 0,
            uwi_bits((UWI_WIDTH - 1920) * 0.5f * 1920.0f / UWI_WIDTH));
    uwi_set(&f[UWI_SAFE], "safe area scale", scale, 4, one, one + 1);
    uwi_set(&f[UWI_CAMERA], "camera right", cam + 0x40, 4, uwi_bits(1920 * 0.005f), uwi_bits(UWI_WIDTH * 0.005f));
    f[UWI_CAMERA].mirror = 1;
}

/* Where the values are: the edge fade switch, the safe area scale and the camera. */
static int uwi_find_values(const struct uwi_io *io, uint64_t base, uint64_t *fade, uint64_t *scale, uint64_t *cam)
{
    uint64_t cam_static;
    return uwi_read_ptr(io, base + UWI_SLOT_CAM, &cam_static) || uwi_read_ptr(io, cam_static, cam) ||
           uwi_read_ptr(io, base + UWI_SLOT_SCALE, scale) ||
           io->read(io->ctx, base + UWI_SLOT_FADE, fade, 8) || *fade < 0x10000 ? -1 : 0;    /* a bool may be unaligned */
}

/* Reads and checks everything. Writes nothing. Returns NULL on success, else the reason. */
static const char *uwi_prepare(const struct uwi_io *io, uint64_t base, struct uwi_field f[UWI_FIELDS])
{
    if (!uwi_same(io, base, UWI_SIGS)) return "the interface's code differs from firmware 13.40";
    if (!uwi_cave_state(io, base)) return "the space for the routines is in use";

    uint64_t w_va, h_va, cam, fade_va, scale_va, render_static, render, view, offscreen, global_va, global;
    if (uwi_read_ptr(io, base + UWI_SLOT_W, &w_va) || uwi_read_ptr(io, base + UWI_SLOT_H, &h_va) ||
        uwi_find_values(io, base, &fade_va, &scale_va, &cam) ||
        uwi_read_ptr(io, base + UWI_SLOT_RENDER, &render_static) || uwi_read_ptr(io, render_static, &render) ||
        uwi_read_ptr(io, render + 0x28, &view) || uwi_read_ptr(io, render + 0x30, &offscreen) ||
        uwi_read_ptr(io, base + UWI_SLOT_GLOBAL, &global_va))
        return "could not read the interface's pointers";

    uint32_t width, height, c[13], w[24], o[24], safe;  /* camera +0x10.., screen and offscreen viewport */
    uint8_t fade, always;
    if (io->read(io->ctx, w_va, &width, 4) || io->read(io->ctx, h_va, &height, 4) ||
        io->read(io->ctx, cam + 0x10, c, sizeof(c)) || io->read(io->ctx, view, w, sizeof(w)) ||
        io->read(io->ctx, offscreen, o, sizeof(o)) || io->read(io->ctx, scale_va, &safe, 4) ||
        io->read(io->ctx, fade_va, &fade, 1) || io->read(io->ctx, render + UWI_FLAG_BYTE, &always, 1) ||
        io->read(io->ctx, global_va, &global, 8))
        return "could not read the interface's values";
    if (width != 1920 || height != 1080) return "the interface is not 1920x1080";

    /* Camera: +0x10 position x/y, +0x28 target x/y/z, +0x3c left, +0x40 right. */
    if (!uwi_near(c[0], 960) || !uwi_near(c[1], 540) || !uwi_near(c[6], 960) || !uwi_near(c[7], 540) ||
        !uwi_near(c[8], -1000) || !uwi_near(c[11], -9.6f) || !uwi_near(c[12], 9.6f))
        return "the camera is not the expected one";

    /* Viewport: +0x10 global viewport, +0x18 dirty, +0x19 default, +0x1a full screen, +0x1c detached,
     * +0x20 x/y/w/h, +0x30 drawing scale, +0x48 clip offset x/y, +0x50 clip scale x/y, +0x58 safe scale */
    if (global || w[4] || w[5]) return "a global viewport is in use";
    if ((w[6] & 0xffffffu) != 0x010100u || (w[7] & 0xffu)) return "the viewport is not in the expected state";
    if (!uwi_near(w[8], 0) || !uwi_near(w[9], 0) || !uwi_near(w[10], 1920) || !uwi_near(w[11], 1080))
        return "the viewport is not 1920x1080";
    if (!uwi_near(w[12], 1) || !uwi_near(w[13], 1) || !uwi_near(w[18], 0) || !uwi_near(w[19], 0) ||
        !uwi_near(w[20], 1) || !uwi_near(w[21], 1))
        return "the viewport's scale is not 1";
    if (!uwi_near(w[22], 1) || w[22] != safe) return "the display area set in Settings is not the full screen";
    if (view == offscreen) return "screen and offscreen share a viewport";
    if (!(o[7] & 0xffu) || o[4] || o[5]) return "the offscreen viewport is not the expected one";
    if (fade) return "the edge fade is already off";
    if (!always) return "the renderer's list is not where it should be";

    uwi_fixed_fields(f, base, fade_va, scale_va, cam);
    f[UWI_CAMERA].old_bits = c[12];
    f[UWI_SAFE].old_bits = safe;
    f[UWI_SAFE].new_bits = ++safe;

    /* Leave the offscreen viewport as updateCache would, with scale 1, offset 0 and the new safe area scale, so
     * that it is not calculated again. It may never have been used yet. With another size the constant does not
     * reach it, and nothing is changed. */
    const uint32_t one = 0x3f800000u;
    int full = uwi_near(o[8], 0) && uwi_near(o[9], 0) && uwi_near(o[10], 1920) && uwi_near(o[11], 1080);
    const struct { const char *name; uint8_t off, size; uint32_t to; } keep[UWI_KEEP] = {
        { "offscreen safe", 0x58, 4, safe },     { "offscreen dirty", 0x18, 1, 0 },
        { "offscreen default", 0x19, 1, 1 },     { "offscreen full", 0x1a, 1, 1 },
        { "offscreen scale x", 0x30, 4, one },   { "offscreen scale y", 0x34, 4, one },
        { "offscreen clip x", 0x50, 4, one },    { "offscreen clip y", 0x54, 4, one },
        { "offscreen offset", 0x40, 4, 0 },      { "offscreen clip off", 0x48, 4, 0 } };
    for (int i = 0; i < UWI_KEEP && full; i++) {
        uint32_t old = 0;
        memcpy(&old, (const uint8_t *)o + keep[i].off, keep[i].size);
        uwi_set(&f[UWI_OFFSCREEN + i], keep[i].name, offscreen + keep[i].off, keep[i].size, old, keep[i].to);
        f[UWI_OFFSCREEN + i].pin = 1;
    }
    return NULL;
}

/* Writes one field and reads it back. A field with size 0 is not in use. */
static int uwi_put(const struct uwi_io *io, const struct uwi_field *f, uint64_t bits)
{
    uint64_t back = 0;
    if (!f->size) return 0;
    if (io->write(io->ctx, f->va, &bits, f->size) || io->read(io->ctx, f->va, &back, f->size) || back != bits) return -1;
    if (f->mirror) {
        uint32_t left = uwi_bits(-uwi_float((uint32_t)bits)), seen = 0;
        if (io->write(io->ctx, f->va - 4, &left, 4) || io->read(io->ctx, f->va - 4, &seen, 4) || seen != left)
            return -1;
    }
    return 0;
}

/* Undoes the first `count` fields. Returns how many could not be put back (0 = fully restored).
 * The jumps and what makes the clip scale and offset go first. Then the safe area scale gets a value it did not have,
 * a millionth away, so that every viewport updates and gets 1 and 0, the offscreen one too. The interface sets the
 * exact value again about once a second. The routines stay in their unused space, because one could still be running. */
static int uwi_restore(const struct uwi_io *io, const struct uwi_field f[UWI_FIELDS], int count)
{
    int bad = 0;
    for (int i = UWI_HOOKS - 2; i < UWI_SAFE; i++)
        if (i < count && uwi_put(io, &f[i], f[i].old_bits)) bad++;
    if (count > UWI_FULL) {
        const struct uwi_field *s = &f[UWI_SAFE];
        uint32_t bits;
        if (io->read(io->ctx, s->va, &bits, 4)) bad++;
        else {
            do bits++; while (bits == s->old_bits || bits == s->new_bits);
            if (io->write(io->ctx, s->va, &bits, 4)) bad++;
        }
    }
    for (int i = UWI_HOOKS - 3; i >= 0; i--)
        if (i < count && uwi_put(io, &f[i], f[i].old_bits)) bad++;
    if (count > UWI_CAMERA) {
        uint64_t now = 0;
        const struct uwi_field *c = &f[UWI_CAMERA];
        if (io->read(io->ctx, c->va, &now, 4)) bad++;
        else if ((now == c->new_bits || now == c->old_bits) && uwi_put(io, c, c->old_bits)) bad++;
    }
    return bad;
}

/* All or nothing: on a failed write the fields already touched are put back. */
static int uwi_apply(const struct uwi_io *io, uint64_t base, const struct uwi_field f[UWI_FIELDS])
{
    int cave = uwi_cave_state(io, base);
    if (!cave || (cave == 1 && io->write(io->ctx, base + UWI_CAVE, uwi_cave, sizeof(uwi_cave))) ||
        uwi_cave_state(io, base) != 2)
        return -1;
    for (int i = 0; i < UWI_FIELDS; i++)
        if (uwi_put(io, &f[i], f[i].new_bits)) {
            uwi_restore(io, f, i + 1);
            return -1;
        }
    return 0;
}

/* Puts the new value back in fields the interface itself reset to exactly the old value, and in pinned fields.
 * Any other value is left alone. Returns a bit mask of the fields rewritten. */
static uint32_t uwi_reassert(const struct uwi_io *io, const struct uwi_field f[UWI_FIELDS])
{
    uint32_t mask = 0;
    for (int i = 0; i < UWI_FIELDS; i++) {
        uint64_t now = 0;
        if (!f[i].size || io->read(io->ctx, f[i].va, &now, f[i].size) || now == f[i].new_bits ||
            (now != f[i].old_bits && !f[i].pin))
            continue;
        if (!uwi_put(io, &f[i], f[i].new_bits)) mask |= 1u << i;
    }
    return mask;
}

/* Undoes what an earlier run left when it ended without undoing it. Returns 1 when something was put back,
 * 0 when there was nothing, -1 when the interface isn't the known one or a write failed. */
static int uwi_recover(const struct uwi_io *io, uint64_t base)
{
    struct uwi_field f[UWI_FIELDS];
    uint64_t fade, scale, cam;
    int left = 0;
    if (!uwi_same(io, base, 2) || uwi_find_values(io, base, &fade, &scale, &cam)) return -1;
    uwi_fixed_fields(f, base, fade, scale, cam);
    for (int i = 0; i < UWI_FIELDS; i++) {
        uint64_t now = 0;
        if (i == UWI_SAFE || !f[i].size) continue;      /* that one follows from the others */
        if (io->read(io->ctx, f[i].va, &now, f[i].size)) return -1;
        if (now == f[i].new_bits) left = 1;
        else if (now != f[i].old_bits && i != UWI_CAMERA) return -1;    /* not ours: don't touch */
    }
    if (!left) return 0;
    return uwi_restore(io, f, UWI_FIELDS) ? -1 : 1;
}

/* ---- the console side ---- */

/* The PUI library in the kernel's list of the process's modules. 0: not loaded (yet). */
static uint64_t uwi_find_pui(pid_t pid)
{
    unsigned long at = 0;
    const intptr_t proc = kernel_get_proc(pid);
    if (!proc || kernel_copyout(proc + 0x3e8, &at, sizeof(at))) return 0;
    for (int i = 0; i < 1024 && at; i++) {
        unsigned long next = 0, path_va = 0, mapbase = 0;
        char path[256] = { 0 };
        if (kernel_copyout((intptr_t)at, &next, sizeof(next)) || !next) break;
        at = next;
        if (kernel_copyout((intptr_t)(at + 8), &path_va, sizeof(path_va)) || !path_va ||
            kernel_copyout((intptr_t)path_va, path, sizeof(path) - 1))
            continue;
        if (!strstr(path, "Sce.PlayStation.PUI.dll")) continue;
        /* next, path, unknown[2], refcount (padded), handle, mapbase */
        return kernel_copyout((intptr_t)(at + 48), &mapbase, sizeof(mapbase)) ? 0 : mapbase;
    }
    return 0;
}

static int uwi_mem_read(void *ctx, uint64_t va, void *buf, size_t len)
{
    return mdbg_copyout(*(const pid_t *)ctx, (intptr_t)va, buf, len);
}

/* mdbg_copyin returns EPERM on SceShellUI, see uwl_write_ladder. */
static int uwi_mem_write(void *ctx, uint64_t va, const void *buf, size_t len)
{
    const pid_t pid = *(const pid_t *)ctx;
    if (!mdbg_copyin(pid, buf, (intptr_t)va, len)) return 0;
    return kernel_proc_copyin(pid, buf, (intptr_t)va, len) ? -1 : 0;
}

#define UWI_POLL_MS     500
#define UWI_SETTLE_MS   5000    /* a restarted interface gets this long to load */
#define UWI_CRASH_MS    60000   /* a restart this soon after a change counts against it */
#define UWI_CRASHES     2       /* so many of those, and it is left alone */
#define UWI_RETRY_MS    2000
#define UWI_RETRY_MAX   30000

enum { UWI_OFF, UWI_IDLE, UWI_WAIT, UWI_ON, UWI_GAVE_UP };
static int uwi_state = UWI_OFF;     /* atomic: read by the server thread for STATUS */
static int uwi_wide;                /* atomic: the output is 21:9, from the server thread */
static int uwi_stop;                /* atomic */
static pthread_t uwi_thread;
static int uwi_started;

static struct {                     /* the watcher thread's own */
    pid_t pid;
    uint64_t base;
    int on, checked, touched, crashes;  /* touched: this process was written to, at touched_ms */
    long touched_ms, next_ms, retry_ms;
    unsigned long resets;
    const char *why;                /* the last reason logged */
    struct uwi_field f[UWI_FIELDS];
} uwi = { .pid = -1 };

__attribute__((unused)) static const char *uw_ui_state(void)
{
    static const char *const names[] = { "off", "idle", "wait", "on", "stopped" };
    return names[__atomic_load_n(&uwi_state, __ATOMIC_RELAXED)];
}
static void uwi_say_state(int state) { __atomic_store_n(&uwi_state, state, __ATOMIC_RELAXED); }

/* Tells the watcher whether the output is 21:9 now. */
static void __attribute__((unused)) uw_ui_wide(int wide) { __atomic_store_n(&uwi_wide, wide, __ATOMIC_RELAXED); }

static void uwi_undo(const struct uwi_io *io, const char *why)
{
    const int bad = uwi_restore(io, uwi.f, UWI_FIELDS);
    uwi.on = 0;
    uwi.checked = !bad;             /* what is left is looked for again */
    uwi.why = NULL;
    say("ui: %s, interface back to normal: %d field(s) failed, reset by the interface %lu times", why, bad, uwi.resets);
}

/* Not possible now: say why once, and try again later and later. */
static void uwi_later(const char *why, long now)
{
    if (!uwi.why || strcmp(uwi.why, why)) say("ui: not adjusted: %s", why);
    uwi.why = why;
    uwi.retry_ms = !uwi.retry_ms ? UWI_RETRY_MS : uwi.retry_ms * 2 > UWI_RETRY_MAX ? UWI_RETRY_MAX : uwi.retry_ms * 2;
    uwi.next_ms = now + uwi.retry_ms;
}

static void uwi_step(void)
{
    const long now = uwl_mono_ms();
    const int wide = __atomic_load_n(&uwi_wide, __ATOMIC_RELAXED);
    const pid_t pid = uwl_find_shellui();
    const struct uwi_io io = { uwi_mem_read, uwi_mem_write, &uwi.pid };

    if (pid < 0) {                  /* restarting, or the list could not be read: decided at the next step */
        if (!uwi.on) uwi_say_state(wide ? UWI_WAIT : UWI_IDLE);
        return;
    }
    if (pid != uwi.pid) {           /* a new process has the original interface */
        const int first = uwi.pid < 0;
        if (uwi.touched) {
            if (now - uwi.touched_ms < UWI_CRASH_MS) uwi.crashes++;
            say("ui: SceShellUI restarted (pid %d -> %d) %ld s after the change%s", uwi.pid, pid,
                (now - uwi.touched_ms) / 1000, uwi.crashes >= UWI_CRASHES ? ": leaving it alone from now on" : "");
        }
        uwi.pid = pid;
        uwi.base = 0;
        uwi.on = uwi.touched = 0;
        uwi.checked = !first;
        uwi.why = NULL;
        uwi.retry_ms = 0;
        uwi.next_ms = first ? now : now + UWI_SETTLE_MS;
    }

    if (uwi.on) {
        const struct uwi_field *s = &uwi.f[UWI_SAFE];
        uint32_t safe;
        if (!wide) uwi_undo(&io, "the output is no longer 21:9");
        else if (!uwi_mem_read(&uwi.pid, s->va, &safe, 4) && !uwi_near(safe, uwi_float((uint32_t)s->old_bits))) {
            uwi_undo(&io, "the display area changed");
            uwi.next_ms = now + UWI_RETRY_MS;
        } else if (uwi_reassert(&io, uwi.f)) uwi.resets++;
        uwi_say_state(uwi.on ? UWI_ON : wide ? UWI_WAIT : UWI_IDLE);
        return;
    }

    if (uwi.crashes >= UWI_CRASHES) { uwi_say_state(UWI_GAVE_UP); return; }
    uwi_say_state(wide ? UWI_WAIT : UWI_IDLE);
    if ((!wide && uwi.checked) || now < uwi.next_ms) return;
    if (!uwi.base && !(uwi.base = uwi_find_pui(pid))) {
        if (wide) uwi_later("the interface has not loaded its library", now);
        return;
    }
    if (!uwi.checked) {             /* an earlier uw-patcher may have ended without undoing it */
        const int left = uwi_recover(&io, uwi.base);
        uwi.checked = 1;
        if (left > 0) {
            say("ui: undid the change an earlier run left");
            uwi.next_ms = now + 1000;       /* the interface needs a frame to follow */
            return;
        }
    }
    if (!wide) return;
    const char *why = uwi_prepare(&io, uwi.base, uwi.f);
    if (!why) {
        uwi.touched = 1;
        uwi.touched_ms = now;
        if (uwi_apply(&io, uwi.base, uwi.f)) why = "a write failed and was undone";
    }
    if (why) { uwi_later(why, now); return; }
    uwi.on = 1;
    uwi.retry_ms = 0;
    uwi.resets = 0;
    uwi.why = NULL;
    uwi_say_state(UWI_ON);
    say("ui: interface adjusted to 21:9 (SceShellUI pid=%d, PUI at 0x%llx)", pid, (unsigned long long)uwi.base);
}

/* On its own thread: the server thread can wait seconds for a mode change. */
static void *uwi_watch(void *unused)
{
    (void)unused;
    while (!__atomic_load_n(&uwi_stop, __ATOMIC_RELAXED)) {
        uwi_step();
        for (int ms = 0; ms < UWI_POLL_MS && !__atomic_load_n(&uwi_stop, __ATOMIC_RELAXED); ms += 50) uwl_sleep_us(50000);
    }
    if (uwi.on && uwl_find_shellui() == uwi.pid) {
        const struct uwi_io io = { uwi_mem_read, uwi_mem_write, &uwi.pid };
        uwi_undo(&io, "ending");
    }
    return NULL;
}

static void __attribute__((unused)) uw_ui_start(void)
{
    pthread_attr_t attr;
    if (uwi_started) return;
    uwi_say_state(UWI_IDLE);
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    const int rc = pthread_create(&uwi_thread, &attr, uwi_watch, NULL);
    pthread_attr_destroy(&attr);
    if (rc) { uwi_say_state(UWI_OFF); say("ui: can't start the thread: %d", rc); return; }
    uwi_started = 1;
}

/* Ends the thread, which puts the interface back first. */
static void __attribute__((unused)) uw_ui_stop(void)
{
    if (!uwi_started) return;
    __atomic_store_n(&uwi_stop, 1, __ATOMIC_RELAXED);
    pthread_join(uwi_thread, NULL);
    uwi_started = 0;
    uwi_say_state(UWI_OFF);
}

/* For uw-unpatcher: undoes a change left by a uw-patcher that was not there to undo it. 0: could not. */
static int __attribute__((unused)) uw_ui_unpatch(void)
{
    pid_t pid = uwl_find_shellui();
    const struct uwi_io io = { uwi_mem_read, uwi_mem_write, &pid };
    const uint64_t base = pid < 0 ? 0 : uwi_find_pui(pid);
    if (!base) { say("ui unpatch: SceShellUI or its library not found"); return 0; }
    const int left = uwi_recover(&io, base);
    say("ui unpatch: %s", left > 0 ? "interface back to normal" : !left ? "nothing to undo" : "FAILED, restart the console");
    return left >= 0;
}

#endif
