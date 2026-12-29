<img src="icons/uw-patcher.svg" width="96" alt="UW Patcher icon">

# ultrawide-patcher

Native ultrawide HDMI output for the PS5. UW Patcher is a payload that lets the console send real 21:9 and 32:9 modes, such as 3440x1440, to a monitor that supports them.

> **Firmware 13.xx, tested on 13.40 only.** See [Firmware support](#firmware-support).

## What it does

- **1080i in PS5 Settings becomes 3440x1440** at 59.94 Hz, if the monitor reports 21:9 support. Otherwise the option still sends 1080i. 1440p and the other options stay as they are.
- **Settings shows the option as "3440x1440".** The new text appears even if the monitor has no 21:9 support.
- **The PS5 interface is no longer stretched in 21:9.** See [The interface in 21:9](#the-interface-in-219).
- **Homebrew can ask for an ultrawide mode** through a small service on the console, and go back to the previous mode afterwards.

All changes are in memory. Restarting the console removes them, so load the patcher again after each restart.

It does not add ultrawide support to games.

### The interface in 21:9

The PS5 draws its interface in 16:9 and stretches it to fill a 21:9 screen. On firmware 13.40, UW Patcher corrects this: text, icons and menus keep their shape, the content sits in the middle and there are no black bars.

It turns on by itself when the output is 21:9 and off when it is not. Game pictures are not changed, and neither are the 32:9 modes.

Known limits:

- The background art of the home screen is about a third too wide.
- Control Center darkens only the middle of the screen, not the sides.
- PlayStation Store, Media Gallery and the on-screen keyboard have not been checked.

### Modes

| Mode | Aspect | 59.94 Hz | 119.88 Hz |
|---|---|---|---|
| 2560x1080 | 21:9 | yes | yes |
| 3440x1440 | 21:9 | yes | no |
| 3840x1080 | 32:9 | yes | yes |

"Yes" means the patch lets the mode through. Only 3440x1440 at 59.94 Hz is confirmed on a console. The monitor must support the mode too.

## Firmware support

| Firmware | |
|---|---|
| 13.40 | Tested |
| Other 13.xx | Not tested. It may refuse to run |
| Anything else | Not supported. It changes nothing |

**On a 13.xx other than 13.40, please [open an issue](https://github.com/mataide/ultrawide-patcher/issues)**, whether it worked or not. Include:

- your firmware version and monitor model
- what the notification said and what happened on screen
- `/data/pc5-uw-patcher/summary.txt` and `/data/uw-patcher/uw-patcher.log`

## Requirements

- A jailbroken PS5 on firmware 13.xx, with a payload loader such as [Payload Manager](https://github.com/itsPLK/ps5-payload-manager)
- An ultrawide monitor connected over HDMI
- **Deep Colour off** in PS5 Settings. The earlier 1440p version needed it, and it has not been checked again with the 1080i option

## Use

1. Load UW Patcher. The notification should say:

   ```
   uw-patcher v3.x: patch=ok ipmi=ok menu1080i=on lbl=ok ui=on, 127.0.0.1:9440
   ```

   `lbl=watch` means the Settings text has not been changed yet: the patcher is still waiting for the Settings app. `lbl=off` is normal on firmware other than 13.40.

   `ui` is the interface: `on` means adjusted, `idle` that the output is not 21:9, `wait` that the patcher is still trying (the log says why), `stopped` that it gave up because the interface restarted twice right after the change. `off` is normal on firmware other than 13.40.

2. In PS5 Settings, choose **3440x1440** (shown as **1080i** if the text was not changed), or start a homebrew that asks for an ultrawide mode.

To undo everything without restarting, load **UW Unpatcher**.

## If something goes wrong

| Problem | What to do |
|---|---|
| Black screen | Restart the console. Changing the HDMI mode carries this risk. |
| `menu1080i=skipped` | An older version is still patched in and 1080i is selected. Choose another resolution, or restart the console and load UW Patcher again. |
| You choose 3440x1440 but get 1080i | The monitor doesn't report 21:9 support. Check its input and HDMI settings, and the cable. |
| A resolution chosen in Settings has no effect after replacing an older version | Restart the console once. |
| The interface is stretched in 3440x1440 | Read the lines starting with `ui:` in the log. If Display Area in Settings is not at its largest, set it to the largest. |
| `firmware 13.xx is not compatible` | Nothing was changed. Please [report it](#firmware-support). |
| `patch=FAILED` | Check that the firmware is 13.xx, then read `/data/pc5-uw-patcher/summary.txt`. |
| `ipmi=FAILED` | The patcher can't reach the console's video service, so homebrew can't change modes. Restart the console and try again. |
| `port 9440 is taken by another program` | Close the other program and load UW Patcher again. |

The service log is `/data/uw-patcher/uw-patcher.log`.

## For homebrew developers

The service listens on `127.0.0.1:9440`, reachable only from the console itself. Send one line per connection and read one line back:

```
> SET 3440 1440 59.94
< OK mode=81 w=3440 h=1440 hz=59.94 rc=0x0 active=81

> RESTORE
< OK mode=47 rc=0x0
```

A mode change takes about 4 seconds, so allow 14 seconds for a reply. Keep presenting frames during the change: the console sends no picture on a new mode when nothing is being drawn. If you get `ERR`, stay in 16:9.

[`uw_hdmi_client.h`](uw_hdmi_client.h) does this for you: one header, C99 or C++, MIT licensed. [UW-DAEMON-PROTOCOL.md](UW-DAEMON-PROTOCOL.md) has every command and error.

### Drawing in 3440x1440

By default the console refuses a 3440x1440 framebuffer, even while it sends 3440x1440 to the monitor: `sceVideoOutRegisterBuffers2` returns `0x80290005` and the log says `Buffer Resolution Error`. UW Patcher doesn't change this. You can, from your own title.

The check is in `libSceVideoOut.sprx`, which is loaded in your process. Its table of sizes already has the ultrawide ones, switched off by one byte of the library's writable data. On firmware 13.40, as offsets from the library's base:

| Offset | What is there |
|---|---|
| `0x120f0` | `sceVideoOutGetResolutionStatus` |
| `0x16630` | `sceVideoOutIsOutputSupported` |
| `0x11dc0` | `sceVideoOutConfigureOutput` |
| `0x26d05` | the text `[VideoOut] Buffer Resolution Error: %dx%d` |
| `0x26fa8` | `uint32_t` table: `3840,1600,12, 3440,1440,12, 2560,1080,12, 3840,1080,13` |
| `0x30084` | the byte: 0 is off, 1 allows 3440x1440, 2560x1080 and 3840x1600 |

1. Get the base from the address of one export, and check that the other two are where the table says. Do this first: reading a wrong address can crash your title.
2. Compare the text and the table of sizes, and check that the byte is 0 or 1. If anything differs, it is another version of the library: write nothing.
3. Write 1 to the byte, after `sceVideoOutOpen` and before you register the framebuffers.
4. Register them at 3440x1440. The row pitch is 3456 pixels.
5. If the console still refuses, register 3840x2160 and stretch your picture over all of it, without black bars. The console squeezes it back to 21:9.

With a 3440x1440 signal, `sceVideoOutGetResolutionStatus` reports 3840x1607, not 3440x1440.


## Build

You need Linux or WSL, a C and C++ compiler with sanitizers, and the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk):

```
SDK=/path/to/ps5-payload-sdk ./build-uw-patcher.sh
```

## License

[GPL-3.0](LICENSE)
