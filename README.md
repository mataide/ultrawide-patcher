<img src="icons/uw-patcher.svg" width="96" alt="UW Patcher icon">

# ultrawide-patcher

Native ultrawide HDMI output for the PS5. UW Patcher is a payload that lets the console send real 21:9 and 32:9 modes, such as 3440x1440, to a monitor that supports them.

> **Firmware 13.40 only** (`0x13400002`). On any other firmware it changes nothing.
>
> **Status:** v3.3 has sent 3440x1440 at 59.94 Hz on a real console. v3.4 passes its tests on a PC but has not been run on a console yet.

## What it does

- **1440p in PS5 Settings becomes 3440x1440** at 59.94 Hz, if the monitor offers that mode.
- **Homebrew can ask for an ultrawide mode** through a small service on the console, and go back to the previous mode afterwards.

All changes are in memory. Restarting the console removes them, so load the patcher again after each restart.

It changes the HDMI signal only. It does not add ultrawide support to games.

### Modes

| Mode | Aspect | 59.94 Hz | 119.88 Hz |
|---|---|---|---|
| 2560x1080 | 21:9 | yes | yes |
| 3440x1440 | 21:9 | yes | no |
| 3840x1080 | 32:9 | yes | yes |

"Yes" means the patch lets the mode through. Only 3440x1440 at 59.94 Hz is confirmed on a console. The monitor must support the mode too.

## Requirements

- A jailbroken PS5 on firmware 13.40, with a payload loader such as [Payload Manager](https://github.com/itsPLK/ps5-payload-manager)
- An ultrawide monitor connected over HDMI
- For the 1440p option: **Deep Colour off**, and 1440p already tested once in PS5 Settings

## Install

### From Payload Manager

1. Open **Settings > Manage Sources > Add Source**.
2. Add this address:

   ```
   https://raw.githubusercontent.com/mataide/ultrawide-patcher/main/payloads.json
   ```

3. Install **UW Patcher** from the payload list. Updates appear there too.

### By hand

Download `uw-patcher_<version>.elf` from [Releases](https://github.com/mataide/ultrawide-patcher/releases) and upload it to Payload Manager. Keep the version in the file name: Payload Manager reads it from there. Files added this way are labelled "Other Source".

## Use

1. In PS5 Settings, set the resolution to 2160p or 1080p.
2. Load UW Patcher. The notification should say:

   ```
   uw-patcher v3.4: patch=ok ipmi=ok menu1440p=on, 127.0.0.1:9440
   ```

3. Choose 1440p in PS5 Settings, or start a homebrew that asks for an ultrawide mode.

To undo everything without restarting, load **UW Unpatcher**.

## If something goes wrong

| Problem | What to do |
|---|---|
| Black screen | Restart the console. Changing the HDMI mode carries this risk. |
| `menu1440p=skipped` | 1440p was already selected. Switch to 2160p or 1080p and load UW Patcher again. |
| `patch=FAILED` | Check that the firmware is 13.40, then read `/data/pc5-uw-patcher/summary.txt`. |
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

## Build

You need Linux or WSL, a C and C++ compiler with sanitizers, and the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk):

```
SDK=/path/to/ps5-payload-sdk ./build-uw-patcher.sh
```

This runs the tests on the PC, then builds both ELFs into `builds/` and writes `payloads.json` and `icons.json`. The icons come from `icons/*.svg`. The version comes from `VERSION` in `uw-patcher.c`.

## Technical details

[UW-PATCHER.md](UW-PATCHER.md) covers the patched addresses, the checks made before writing, and the history of each version.

## License

[GPL-3.0](LICENSE)
