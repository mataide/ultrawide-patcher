/* Code placed in the unused end of the text segment of Sce.PlayStation.PUI.dll, at image offset 0x843c00.
 * Assembled into uw_ui_cave.h by mk-uw-ui-cave.sh. Only xmm4, xmm5 and xmm7 are used besides the values to change.
 * The console lets this memory be executed but not read. So each constant is part
 * of an instruction that puts it in the free space below the stack pointer, and is used from there. */
.intel_syntax noprefix
.set CAVE, 0x843c00
.set left,       0xc3a50000         /* -330 */
.set right,      0x450ca000         /* 2250 */
.set near_left,  0x3f000000         /* 0.5 */
.set near_right, 0x44eff000         /* 1919.5 */
.set canvas,     0x44f00000         /* 1920 */
.set whole,      0x45214000         /* 2580 */
.set edge,       0x3f3e82fa         /* 1920 / 2580 */
.set slack,      0x3e1eb852         /* 0.155, about 200 canvas units */
.macro const value
    mov     dword ptr [rsp - 8], \value
.endm
.text
.globl start
start:

/* UIRenderer::SetClipRegion: x xmm0, y xmm1, w xmm2, h xmm3, in canvas units.
 * A box that reaches the left or right edge of the 1920 canvas now reaches the edge of the screen. */
clip:
    vaddss  xmm5, xmm0, xmm2            /* right */
    const   near_left
    vmovss  xmm4, [rsp - 8]
    vucomiss xmm4, xmm0
    jb      1f                          /* x > 0.5, or not a number */
    const   left
    vmovss  xmm0, [rsp - 8]
1:  const   near_right
    vucomiss xmm5, [rsp - 8]
    jb      2f
    const   right
    vmovss  xmm5, [rsp - 8]
2:  vsubss  xmm2, xmm5, xmm0
    vmovss  [rbp - 0x60], xmm3          /* the replaced instruction */
    jmp     start - (CAVE - 0x10ca06)
    .balign 16, 0xcc

/* UIRenderer::DrawTextureRectangle, used by plain, glass and gradient boxes: w xmm3, matrix copy at rsp + 0x60.
 * A box exactly as wide as the canvas and starting near its left edge is drawn across the whole screen. */
draw:
    const   canvas
    vucomiss xmm3, [rsp - 8]
    jne     3f
    jp      3f
    cmp     dword ptr [rbx + 0x240], 0  /* drawing to an offscreen image */
    jg      3f
    vmovss  xmm5, [rsp + 0x9c]
    const   edge
    vmulss  xmm7, xmm5, [rsp - 8]
    vaddss  xmm7, xmm7, [rsp + 0x90]    /* distance of the box from canvas x = 0, screen units */
    const   slack
    vmulss  xmm5, xmm5, [rsp - 8]
    vucomiss xmm5, xmm7
    jb      3f
    vaddss  xmm7, xmm7, xmm5
    vxorps  xmm5, xmm5, xmm5
    vucomiss xmm7, xmm5
    jb      3f
    const   left
    vmovss  xmm5, [rsp - 8]
    .irp o, 0x0, 0x4, 0x8, 0xc
    vmulss  xmm7, xmm5, [rsp + 0x60 + \o]
    vaddss  xmm7, xmm7, [rsp + 0x90 + \o]
    vmovss  [rsp + 0x90 + \o], xmm7
    .endr
    const   whole
    vmovss  xmm3, [rsp - 8]
3:  vmulss  xmm0, xmm3, [rsp + 0x60]
    vmovss  [rsp + 0x60], xmm0          /* the replaced instruction */
    jmp     start - (CAVE - 0x108f8e)
    .balign 16, 0xcc
end:
