# uw-patcher daemon protocol (proto=1)

How any homebrew on the console can ask `uw-patcher.elf` v3 for a native ultrawide HDMI mode.

> A mode change can lose the picture: see the **black-screen risk** in section 7.

## 1. Overview

- The user starts `uw-patcher.elf` once per boot with a payload loader (for example Payload Manager).
- It patches `SceSysAvControl` in memory (UW-PATCHER.md), then stays running and listens on
  **`127.0.0.1:9440`** (TCP, IPv4 loopback only: nothing on the network reaches it).
- A program connects, sends **one line**, reads **one line**, and the connection closes.
- The program needs no patch, no `libSceIpmi` and no special privilege: only a loopback TCP socket.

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

A mode change takes about 4 s, so a 3 s wait on `SET` would give up on calls that work. The daemon answers within about 10 s of starting on the command.

## 3. Commands

### PING
    > PING
    < OK PONG proto=1 patch=1 ipmi=1

`patch`: the three patches a SET needs are in place. `ipmi`: connected to the console's AV service. With `ipmi=0` the
connection is tried again at the next mode change.

### STATUS
    > STATUS
    < OK proto=1 patch=1 ipmi=1 mode=81 prev=47 w=3440 h=1440 hz=59.94

`mode` is the mode the console sends **now**, read from `SceSysAvControl` (-1: it can't be read).
`prev` is the mode RESTORE returns to (-1: none saved). `w`, `h` and `hz` are 0 for a mode the daemon has
no entry for.

More fields follow and may change between versions, so ignore the ones you don't know. `ui` is the PS5
interface in the 21:9 modes: `on` (not stretched), `idle` (the output is not 21:9), `wait`, `stopped` or `off`.
It only affects the system screens, not the picture of a game. Leaving a 21:9 mode or QUIT undoes it.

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

With PS5 Settings on the 1080i option (shown as 3440x1440) and a monitor that offers 21:9, mode 81 is the console's
own choice. If it was the mode before the first SET, RESTORE returns to it; if nothing was saved and it is on
screen, it stays on. The answer is then `OK mode=81`. So `OK` doesn't always mean 16:9: read `mode`.

### QUIT
    > QUIT
    < OK BYE

Restores, answers, and ends the daemon. If the restore failed: `OK BYE restore=failed (ERR ...)`.
The patches **stay** in place; `uw-unpatcher.elf` sends QUIT and then removes it. QUIT is for the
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

For a "no" mode, expect `console_refused` or `not_applied`: the console still clears the flags those six need.
A "yes" mode also needs a monitor that offers it over HDMI. 3440x1440@59.94 is confirmed on a console; for the
other modes the column is what the console's code should do.

## 6. Using it from a homebrew

Copy `uw_hdmi_client.h` (MIT, one header, C99 or C++11) into the project:

```c
#include "uw_hdmi_client.h"

/* VideoOut is open and frames are being flipped. */
if (uw_hdmi_set(3440, 1440, 59.94) == 0) {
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
5. **Changing HDMI is only half**: the program must also register VideoOut buffers of the new size,
   which the console refuses by default: see [Drawing in 3440x1440](README.md#drawing-in-3440x1440).
6. After `UW_HDMI_E_TIMEOUT`, send RESTORE.

A program whose sockets aren't POSIX defines the `UW_HDMI_SOCKET` ... `UW_HDMI_POLL` macros before the
include; PC5's `title/pc5_hdmi.c` does that for sceNet. Any other language only needs a TCP socket.

By hand, from a shell on the console with netcat: `echo STATUS | nc 127.0.0.1 9440`.

## 7. Known limits

- **Black-screen risk.** The picture can be lost when the mode changes while nothing is flipping. The daemon
  stays the owner of the output after a RESTORE, so QUIT carries the same risk. If the picture is lost,
  restart the console: the patch is only in memory.
- **Firmware 13.xx only.** It was made for `0x13400002`. Another 13.xx is tried only if its code is the same;
  otherwise, and on any other firmware, the daemon runs but changes no ultrawide mode (`patch_not_applied`).
- **Rest mode is untested.** The listener is made again if it breaks, but a lost AV-service connection can't be
  made again in the same process: QUIT, then start `uw-patcher.elf` again.
- Whether each payload loader leaves a resident payload running is untested.
