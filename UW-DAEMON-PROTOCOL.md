# uw-patcher daemon protocol (proto=1)

How any homebrew on the console can ask `uw-patcher.elf` v3 for a native ultrawide HDMI mode.

> **Status: not yet run on a console.** The service, the client header and the protocol pass their
> tests on a PC against a pretend console. Section 7 lists what only a console can show, including a
> **black-screen risk**.

## 1. Overview

- The user starts `uw-patcher.elf` once per boot with a payload loader (for example Payload Manager).
- It patches `SceSysAvControl` in memory (UW-PATCHER.md), then stays running and listens on
  **`127.0.0.1:9440`** (TCP, IPv4 loopback only: nothing on the network reaches it).
- A program connects, sends **one line**, reads **one line**, and the connection closes.
- The program needs no patch, no `libSceIpmi` and no special privilege: only a loopback TCP socket.

Why a daemon: `libSceIpmi` failed to load in PC5's title process with `0x80020063` (ESDKVERSION, an SDK
version check). A payload has a process of its own and does not go through that load.

## 2. Transport

| | |
|---|---|
| Address | `127.0.0.1:9440` |
| Encoding | ASCII, one line ending in `\n` (`\r\n` is accepted) |
| Commands per connection | 1; the server closes after its reply |
| Clients | served one at a time; others wait in the listen queue |
| Longest command | 126 characters before the newline, else `bad_command` |
| Command must arrive within | 2 s of the connection being served, else it is closed without a reply |
| Reply | one line, below 512 bytes, beginning with `OK` or `ERR` |
| Access control | none: any process on the console can send any command |

Command names are not case-sensitive. **Ignore reply fields you don't know**: later versions may add some
at the end of a line.

### Timeouts for a client

| Command | Suggested wait |
|---|---|
| connect | 500 ms (a missing daemon normally refuses at once) |
| `PING`, `STATUS`, `MODES` | 3 s (longer if another client's mode change is under way) |
| `SET`, `SET_MODE`, `RESTORE`, `QUIT` | **14 s** |

A mode change took about 4.3 s in earlier console probes, so a 3 s wait on `SET` would give up on calls
that work. The daemon answers within about 10 s of starting on the command.

## 3. Commands

### PING
    > PING
    < OK PONG proto=1 patch=1 ipmi=1

`patch`: the 2 bytes are in place. `ipmi`: connected to the console's AV service. With `ipmi=0` the
connection is tried again at the next mode change.

### STATUS
    > STATUS
    < OK proto=1 patch=1 ipmi=1 mode=81 prev=47 w=3440 h=1440 hz=59.94

`mode` is the mode the console sends **now**, read from `SceSysAvControl` (-1: it can't be read).
`prev` is the mode RESTORE returns to (-1: none saved). `w`, `h` and `hz` are 0 for a mode the daemon has
no entry for.

### MODES
    > MODES
    < OK 80:2560x1080@59.94 83:2560x1080@119.88 81:3440x1440@59.94 84:3440x1440@119.88 82:5120x2160@59.94 85:5120x2160@119.88 86:3840x1080@59.94 89:3840x1080@119.88 87:5120x1440@59.94 90:5120x1440@119.88 88:7680x2160@59.94

The modes the daemon knows how to ask for. **It is not a list of what works here**: see section 5.

### SET w h hz / SET_MODE id
    > SET 3440 1440 59.94
    < OK mode=81 w=3440 h=1440 hz=59.94 rc=0x0 active=81

    > SET_MODE 81
    < OK mode=81 w=3440 h=1440 hz=59.94 rc=0x0 active=81

- `hz` is `59.94` or `119.88`; `60` and `120` mean the same two.
- Takes the 11 modes above and 1920x1080@59.94 (id 8).
- The mode in use before the first ultrawide SET is saved for RESTORE.
- For an ultrawide mode the patch is checked first, and applied again if it is missing.
- After the console accepts, the daemon reads the mode really being sent. `OK` means it is the one asked
  for, or that it could not be read (`active=-1`).

### RESTORE
    > RESTORE
    < OK mode=47 rc=0x0

Returns to the saved mode, or to 1920x1080@59.94 if none was saved or it doesn't come back. If the output is
not ultrawide, nothing is asked of the console and the answer is `OK` with the current mode.

### QUIT
    > QUIT
    < OK BYE

Restores, answers, and ends the daemon. If the restore failed: `OK BYE restore=failed (ERR ...)`.
The 2-byte patch **stays** in place; `uw-unpatcher.elf` sends QUIT and then removes it. QUIT is for the
user's tools: other programs may be using the daemon, so a game should send RESTORE.

## 4. Errors

    ERR rc=0x<code> reason=<reason> [active=<id>]

`rc` is the console's code. **`rc=0xffffffff` means there is no code from the console**: it was not
asked, or it had not answered in time.

| reason | meaning | what to do |
|---|---|---|
| `unsupported_mode` | not one of the modes in section 3 | ask for another |
| `bad_command` | unknown command, wrong arguments or line too long | fix the client |
| `patch_not_applied` | the patch is missing and couldn't be applied (another firmware, for example) | stay 16:9 |
| `ipmi_not_ready` | the daemon can't connect to the AV service | stay 16:9; restart the daemon |
| `console_refused` | the console returned the error in `rc` | try a lower rate, then 16:9 |
| `not_applied` | the console answered 0 but sends another mode (`active`); an ultrawide request is withdrawn | the same |
| `timeout` | no answer in time; an ultrawide change that ends late is undone | stay 16:9, send RESTORE |
| `busy` | an earlier call has still not come back | try again later |

## 5. Modes

| id | mode | aspect | patch lets the capability through? |
|---|---|---|---|
| 80 | 2560x1080@59.94 | 21:9 | yes |
| 83 | 2560x1080@119.88 | 21:9 | yes |
| 81 | 3440x1440@59.94 | 21:9 | yes |
| 84 | 3440x1440@119.88 | 21:9 | **no** |
| 82 | 5120x2160@59.94 | 21:9 | **no** |
| 85 | 5120x2160@119.88 | 21:9 | **no** |
| 86 | 3840x1080@59.94 | 32:9 | yes |
| 89 | 3840x1080@119.88 | 32:9 | yes |
| 87 | 5120x1440@59.94 | 32:9 | **no** |
| 90 | 5120x1440@119.88 | 32:9 | **no** |
| 88 | 7680x2160@59.94 | 32:9 | **no** |

The last column comes from the disassembly, not a console run. The patch keeps the ultrawide flags, but the
code it jumps to still masks them (`+0x392 &= 0x87`, `+0x3b9 &= 0xe3`), which clears those six. Expect
`console_refused` or `not_applied` for them. A "yes" mode also needs a monitor that offers it over HDMI.

The request codes of all 11 were checked by running the console's own encoder in an emulator on a PC.

## 6. Using it from a homebrew

Copy `uw_hdmi_client.h` (MIT, one header, C99 or C++11) into the project:

```c
#include "uw_hdmi_client.h"

/* VideoOut is open and frames are being flipped. */
if (uw_hdmi_set(3440, 1440, 119.88) == 0 || uw_hdmi_set(3440, 1440, 59.94) == 0) {
    /* draw at 3440x1440 */
    run();
    uw_hdmi_restore();
} else {
    printf("staying 16:9: %s\n", uw_hdmi_last()->line);   /* empty if uw-patcher isn't running */
    run();
}
```

Rules for a well-behaved client:

1. **Open VideoOut first and keep flipping** through the change. The daemon draws nothing.
2. **Treat a missing daemon as normal**: `UW_HDMI_E_UNREACHABLE` means carry on in 16:9.
3. **Send RESTORE when leaving**, on error paths too. The daemon does not notice a client that crashes: the
   output then stays ultrawide until someone sends RESTORE or QUIT.
4. **Call from a thread that may block**, and from one thread at a time.
5. **Changing HDMI is only half**: the program must also register VideoOut buffers of the new size. PC5 does
   it in its Vulkan driver (RADV patch 0020).
6. After `UW_HDMI_E_TIMEOUT`, send RESTORE.

A program whose sockets aren't POSIX defines the `UW_HDMI_SOCKET` ... `UW_HDMI_POLL` macros before the
include; PC5's `title/pc5_hdmi.c` does that for sceNet. Any other language only needs a TCP socket.

By hand, from a shell on the console with netcat: `echo STATUS | nc 127.0.0.1 9440`.

## 7. Known limits

- **Black-screen risk.** hdmi-probe12 and hdmi-probe13 changed the mode from a payload and the picture was
  lost; probe13 needed a console restart. FINDINGS-ALL.md puts it down to the payload being the
  AvManager owner with nothing flipping. The daemon differs in staying alive while the game flips, and the
  monitor's own EDID is now in place, but **whether that is enough is untested**. The daemon also stays the
  owner after a RESTORE, so QUIT carries the same doubt. If the picture is lost, restart the console: the
  patch is only in memory.
- **Firmware `0x13400002` only.** On another, the daemon runs but changes no mode.
- **Rest mode is untested.** The listener is made again if it breaks, but a lost AV-service connection can't be
  made again in the same process: QUIT, then start `uw-patcher.elf` again.
- Whether each payload loader leaves a resident payload running is untested.

## v3.1 - read-only diagnostics around every SET

v3.1 does not change the patch, the mode requests, or the replies of PING, SET, SET_MODE and RESTORE.
It only reads SceSysAvControl and writes /data/uw-patcher/uw-patcher.log.

It logs a diag block at startup, on every STATUS, and before and after every SET / SET_MODE,
including a SET that fails with 0x802a000b. A SET refused because the service is busy is logged as
"SET refused: busy".

Each block has:

- the live 2 bytes at 0x43e003;
- flags[1], flags[3], flags[5], flags[8], flags[0x11] (AvManager+0x36e0);
- the fake-monitor flag +0x4760;
- both monitor copies, offered +0x3720 and in use +0x3b20: product, +0x392, +0x3b9, +0x393, +0x394;
- the encoding and colour/depth bytes that the checks after the aspect-3 checker 0x433c00 read
  (0x433290 -> 0x434620, 0x4347f0 -> 0x434ce0): +0x6c, +0x6d, +0x74..+0x78, +0x358,
  +0x350, +0x352, +0x354, +0x378, and +0x94, which 0x432af0 tests after negotiation;
- the active HDMI descriptor +0x4db8 (encoding, range, colour, depth, refresh, resolution, content, aspect),
  the active mode, and the owner +0x8348.

STATUS keeps its v3 fields and adds, at the end of the same line:

    site=eb0c f=<flags 1,3,5,8,0x11> fake=<+0x4760> off=<product>/<+0x392>/<+0x3b9> use=<product>/<+0x392>/<+0x3b9> hdmi=<res>/<ref>/<asp> mode=<n> own=<owner> enc=<in use +0x78>/<+0x358>/<+0x350>/<+0x354>

pc5_uw_hdmi_client.h looks keys up by name and ignores the rest. The longest such line is about 204
characters, under the client's 383-character reply line. Startup still changes no mode.

## v3.2 - three sites

v3.2 keeps the v3.1 diagnostics and adds two one-byte sites beside 0x43e003:

| address | original | patched |
|---|---|---|
| 0x43e003 | 75 06 | EB 0C |
| 0x43fcc8 | F3 | F7 |
| 0x433c5c | 00 | 02 |

0x43fcc8 is the immediate of 0x43fcc2, and byte ptr [rsi+0x392], 0xf3, in the tail filter. 0xf7 keeps bit 0x04 and still clears bit 0x08.
0x433c5c is the first immediate byte of 0x433c59, or rcx, 0x40000, in the aspect-3 checker. 02 makes it or rcx, 0x40002, which sets mask bit 1 for res=0x11 only.

Preflight checks firmware 0x13400002, SceSysAvControl.elf, and the surrounding bytes of all three sites before writing anything. A site that is already in the target state is left alone, so a partial patch is completed rather than rejected. After writing, all three sites are read back.

uw-unpatcher.elf restores 75 06, F3 and 00.

The diag blocks and STATUS now also show 0x43fcc8 and 0x433c5c (STATUS keys s2 and s3). The protocol itself is unchanged. See UW-PATCHER-v3.2-PLAN.md.
