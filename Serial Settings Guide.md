# Meck Serial Settings Guide

Configure Meck on your T-Deck Pro or T-Deck Max over USB serial, with no companion app needed. Plug in a USB-C cable, open a serial terminal, and you can read and change most of the device's settings.

Some settings can only be changed on the device itself, such as RX Boosted Gain, AGC Reset Int, fonts, dark mode and auto lock.

## Getting Started

### What You Need

- T-Deck Pro or T-Deck Max running Meck firmware
- USB-C cable
- A serial terminal application:
  - **Windows:** PuTTY, TeraTerm, or the Arduino IDE Serial Monitor
  - **macOS:** `screen`, CoolTerm, or the Arduino IDE Serial Monitor
  - **Linux:** `screen`, `minicom`, `picocom`, or the Arduino IDE Serial Monitor

### Connection Settings

| Parameter | Value |
|-----------|-------|
| Baud rate | 115200 |
| Data bits | 8 |
| Parity | None |
| Stop bits | 1 |
| Line ending | CR (carriage return) or CR+LF |

### Quick Start (macOS / Linux)

```
screen /dev/ttyACM0 115200
```

On macOS the port is typically `/dev/cu.usbmodem*`. On Linux it is usually `/dev/ttyACM0` or `/dev/ttyUSB0`.

### Quick Start (Arduino IDE)

Open **Tools → Serial Monitor**, set baud to **115200** and line ending to **Carriage Return** or **Both NL & CR**.

Once connected, type `help` and press Enter to confirm everything is working.

---

## Command Reference

All commands follow a simple pattern: `get` to read, `set` to write.

### Viewing Settings

| Command | Description |
|---------|-------------|
| `get all` | Show your settings, preset, clock and channels in one go |
| `get name` | Device name |
| `get freq` | Radio frequency (MHz) |
| `get bw` | Bandwidth (kHz) |
| `get sf` | Spreading factor |
| `get cr` | Coding rate |
| `get tx` | TX power (dBm) |
| `get radio` | All radio params in one line |
| `get utc` | UTC offset (hours) |
| `get notify` | Keyboard flash notification (on/off) |
| `get gps` | GPS status and interval |
| `get pin` | BLE pairing PIN |
| `get path.hash.mode` | Path hash size (0=1-byte, 1=2-byte, 2=3-byte) |
| `get rxdelay` | Rx delay base (0=disabled) |
| `get af` | Airtime factor |
| `get multi.acks` | Redundant ACKs (0 or 1) |
| `get int.thresh` | Interference threshold (0=disabled) |
| `get tx.fail.threshold` | TX fail reset threshold (0=disabled, default 3) |
| `get rx.fail.threshold` | RX stuck reboot threshold (0=disabled, default 3) |
| `get gps.baud` | GPS baud rate (0=compile-time default) |
| `get region` | Default region scope (e.g. `au-nsw`, or `none`) |
| `get channels` | List all channels with index numbers and region scopes |
| `get channel.scope <idx>` | Show region scope for a specific channel |
| `get presets` | List all radio presets with parameters |
| `get contact.mode` | Contact auto-add mode (`auto`, `custom` or `manual`) |
| `get contact.autoadd` | Which node types are added automatically |
| `get contact.maxhops` | Hop limit for auto-added contacts (0=no limit) |
| `get pubkey` | Device public key (hex) |
| `get firmware` | Firmware version string |
| `clock` | Current RTC time (UTC + epoch) |

**4G builds only (T-Deck Pro 4G and all T-Deck Max builds):**

| Command | Description |
|---------|-------------|
| `get modem` | Modem enabled/disabled |
| `get apn` | Current APN |
| `get imei` | Device IMEI |

### Changing Settings

#### Device Name

```
set name MyNode
```

Names cannot contain these characters: `[ ] / \ : , ? *`

#### Radio Parameters (Individual)

Each of these applies immediately — no reboot required.

```
set freq 910.525
set bw 62.5
set sf 7
set cr 5
set tx 22
```

Valid ranges:

| Parameter | Min | Max |
|-----------|-----|-----|
| freq | 400.0 | 928.0 |
| bw | 7.8 | 500.0 |
| sf | 5 | 12 |
| cr | 5 | 8 |
| tx | 1 | Board max (typically 22) |

> **Companion repeat mode:** while repeat mode is on, `set freq`, `set radio` and `set preset` refuse any frequency other than 433.000, 869.495 or 918.000 MHz. Turn repeat mode off in the companion app to use other frequencies.

#### Radio Parameters (All at Once)

Set frequency, bandwidth, spreading factor, and coding rate in a single command. Separate the values with commas:

```
set radio 910.525,62.5,7,5
```

#### Radio Presets

The easiest way to configure your radio. First, list the available presets:

```
get presets
```

This prints a numbered list like:

```
  Available radio presets:
     0  Australia                       915.800 MHz  BW250.0  SF10  CR5  TX22
     1  Australia (Narrow)              916.575 MHz  BW62.5  SF7  CR7  TX22
    ...
    23  USA                             910.525 MHz  BW62.5  SF7  CR5  TX22
    24  USA - Southern California       927.875 MHz  BW62.5  SF7  CR5  TX22
    25  Vietnam (Narrow)                920.250 MHz  BW62.5  SF8  CR5  TX22
    26  Vietnam (Deprecated)            920.250 MHz  BW250.0  SF11  CR5  TX22
```

Apply a preset by name or number:

```
set preset USA
set preset 23
```

Preset names are case-insensitive, so `set preset usa` works too. The preset applies all five radio parameters (freq, bw, sf, cr, tx) and takes effect immediately. Some presets also set the path hash size, and the device prints the new `path.hash.mode` when they do.

As of v1.15.5 the presets use the same names, order and radio settings as MeshCore's own list. The numbers can change between firmware versions, so check `get presets` before using one.

#### UTC Offset

```
set utc 10
```

Range: -12 to +14.

#### Keyboard Notification Flash

Toggle whether the keyboard backlight flashes when a new message arrives:

```
set notify on
set notify off
```

#### BLE PIN

```
set pin 123456
reboot
```

The new PIN takes effect after a restart.

#### Path Hash Mode

Controls the byte size of each repeater's identity stamp in forwarded flood packets. Larger hashes reduce collisions at the cost of fewer maximum hops.

```
set path.hash.mode 1
```

| Mode | Bytes/hop | Max hops | Notes |
|------|-----------|----------|-------|
| 0 | 1 | 64 | Legacy — prone to hash collisions in larger networks |
| 1 | 2 | 32 | Recommended — effectively eliminates collisions |
| 2 | 3 | 21 | Maximum precision, rarely needed |

Nodes with different modes can coexist — the mode only affects packets your node originates. The hash size is encoded in each packet's header, so receiving nodes adapt automatically.

### Mesh Tuning

These settings control how the device participates in the mesh network. They take effect immediately — no reboot required (except `gps.baud`).

#### Rx Delay (rxdelay)

Delays processing of flood packets based on signal quality. Stronger signals are processed first; weaker copies wait longer and are typically discarded as duplicates. Direct messages are always processed immediately.

```
set rxdelay 3
```

Range: 0–20 (0 = disabled, default). Higher values create larger timing differences between strong and weak signals. Values below 1.0 have no practical effect. See the [MeshSydney wiki](https://meshsydney.com/wiki) for detailed tuning profiles.

#### Airtime Factor (af)

Limits how much of the time your device may transmit. A higher number means less transmitting. It does not change the LoRa radio parameters (SF, BW, CR).

```
set af 1.0
```

| af | Most it may transmit |
|----|----------------------|
| 0 | 100% of the time (no limit) |
| 1.0 | 50% (default) |
| 3 | 25% |
| 9 | 10% |

Range: 0–9. For other values, the share is 1 divided by (1 + af).

#### Multiple Acknowledgments (multi.acks)

Sends redundant ACK packets for direct messages. When enabled, two ACKs are sent (a multi-ack first, then the standard ACK), improving delivery confirmation reliability.

```
set multi.acks 1
```

Values: 0 (single ACK) or 1 (redundant ACKs, default).

#### Interference Threshold (int.thresh)

Enables channel activity scanning before transmitting. Not recommended unless your device is in a high RF interference environment — specifically where the noise floor is low but shows significant fluctuations indicating interference. Enabling this adds approximately 4 seconds of receive delay per packet.

```
set int.thresh 14
set int.thresh 0
```

Values: 0 (disabled, default) or 14+ (14 is the typical setting). Values between 1–13 are not functional and will be rejected.

#### TX Fail Reset Threshold (tx.fail.threshold)

Automatically resets the radio hardware after this many consecutive failed transmission attempts. This recovers from "zombie radio" states where the SX1262 stops responding to send commands.

```
set tx.fail.threshold 3
set tx.fail.threshold 0
```

Values: 0 (disabled) or 1–10 (default: 3). After the threshold is reached, the radio is reset and the failed packet is re-queued.

#### RX Stuck Reboot Threshold (rx.fail.threshold)

Automatically reboots the device after this many consecutive RX-stuck recovery failures. An RX-stuck event occurs when the radio is not in receive mode for 8 seconds despite automatic recovery attempts.

```
set rx.fail.threshold 3
set rx.fail.threshold 0
```

Values: 0 (disabled) or 1–10 (default: 3). A full device reboot is a last resort — this should only trigger in rare cases of persistent radio hardware malfunction.

#### GPS Baud Rate (gps.baud)

Override the GPS serial baud rate. The default (0) uses the compile-time value of 38400. **Requires a reboot to take effect** — the GPS serial port is only configured at startup.

```
set gps.baud 9600
set gps.baud 0
```

Valid rates: 0 (default), 4800, 9600, 19200, 38400, 57600, 115200.

### Channel Management

#### List Channels

```
get channels
```

Output:

```
  [0] Public [*]
  [1] #meck-test [au-nsw]
  [2] #local-group [*]
```

Each channel shows its region scope in brackets. `[*]` means the channel uses the device default region (or unscoped if no default is set). A specific name like `[au-nsw]` means that channel has its own region override.

#### Add a Hashtag Channel

```
set channel.add meck-test
```

The `#` prefix is added automatically if you omit it. The channel's encryption key is derived from the name (SHA-256), matching the same method used by the on-device Settings screen and companion apps.

#### Delete a Channel

```
set channel.del 2
```

Channels are referenced by their index number (shown in `get channels`). Channel 0 (public) cannot be deleted. Remaining channels are automatically compacted after deletion.

### Region Scope

Regions limit how far your flood messages propagate through the mesh. When you set a region, outgoing messages are tagged with a transport code that repeaters use to decide whether to forward them. Messages sent without a region reach all repeaters via the default wildcard, same as always.

Meck does not pre-set any region on a fresh flash. Region names are determined by your local mesh community — check with your local group for the names in use. Common patterns follow ISO 3166 country/subdivision codes (e.g. `au` for Australia, `gb-eng` for England, `us-ca` for California), but communities may also use custom names for their area.

Region names must be lowercase alphanumeric characters and hyphens only, max 29 characters.

#### View Default Region

```
get region
```

Output:

```
  > au-nsw
```

Or if no region is set:

```
  > (none — unscoped)
```

#### Set Default Region

```
set region au-nsw
```

This applies to all channels and DMs unless a channel has its own region override.

#### Clear Default Region

```
set region none
```

Returns to unscoped mode — messages reach all repeaters.

#### View Channel Region

```
get channel.scope 2
```

Output:

```
  > #local-group scope: au-syd
```

Or if the channel uses the device default:

```
  > #local-group scope: (device default)
```

#### Set Channel Region

```
set channel.scope 2 au-syd
```

This overrides the device default for that specific channel.

#### Clear Channel Region

```
set channel.scope 2 none
```

Returns the channel to using the device default region.

### Contact Auto-Add

When your device hears another node's advert, these settings decide whether that node is added to your contacts automatically. The mode and node types are the same settings as **Settings → Contacts** on the device.

#### Auto-Add Mode

```
set contact.mode repeater-only
```

| Mode | What gets added |
|------|-----------------|
| `auto` | Every node your device hears |
| `custom` | Only the node types you have turned on (see below). If none are on, this turns all four on |
| `manual` | Nothing. Add nodes yourself from the Last Heard or Discovery screen |
| `repeater-only` | Repeaters only. This is a shortcut for `custom` with just repeaters turned on, so `get contact.mode` then shows `custom` |

#### Node Types

Turn each type on or off:

```
set contact.autoadd chat off
set contact.autoadd repeater on
set contact.autoadd room on
set contact.autoadd sensor off
```

In `auto` mode these four are ignored, because everything is added. `manual` is the same as having all four off, so turning one on moves you to `custom`.

There is one more switch, which applies in every mode. When your contact list is full, `overwrite` replaces the oldest contact that isn't a favourite, instead of discarding the new one:

```
set contact.autoadd overwrite on
```

#### Hop Limit (v1.15.5+)

Only add nodes that are close enough:

```
set contact.maxhops 2
```

| Value | Nodes added |
|-------|-------------|
| 0 | Any distance (default) |
| 1 | Heard directly only |
| 2 | Up to 1 hop away |
| 3 | Up to 2 hops away |

The pattern continues up to 64. The limit works on top of the mode and node types, and it only applies to new contacts:

- Contacts you already have are kept and stay up to date, however far away they are.
- Nodes you add yourself from the Last Heard or Discovery screen are not limited.
- Nodes past the limit still show on the Last Heard screen.

Before v1.15.5 this command was accepted but had no effect.

#### Check the Current Settings

```
get contact.mode
  > custom
get contact.autoadd
  > chat:off rptr:on room:off sensor:off overwrite:off
get contact.maxhops
  > 2
```

### 4G Modem (T-Deck Pro 4G and T-Deck Max)

#### Enable / Disable Modem

```
set modem on
set modem off
```

#### Set APN

```
set apn telstra.internet
```

To clear a custom APN and go back to auto-detection on the next boot, type `set apn` followed by a space, then press Enter. Without the space, the device replies `unknown setting`.

### Clock Sync

Set the device's real-time clock from a Unix timestamp. These are standalone commands (not `get`/`set` prefixed) — matching the same `clock sync` command used on MeshCore repeaters.

#### View Current Time

```
clock
```

Output:

```
  > 2026-03-15 06:02:15 UTC (epoch: 1773554535)
```

If the clock has never been set:

```
  > not set (epoch: 0)
```

#### Sync Clock from Serial

```
clock sync 1773554535
```

The value must be a Unix epoch timestamp in the 2024–2036 range.

**Quick one-liner from your terminal (macOS / Linux / WSL):**

```
echo "clock sync $(date +%s)" > /dev/ttyACM0
```

Or paste directly into the Arduino IDE Serial Monitor:

```
clock sync 1773554535
```

**Tip:** On macOS/Linux, run `date +%s` to get the current epoch. On Windows PowerShell: `[int](Get-Date -UFormat %s)`.

#### Boot-Time Auto-Sync

When the device boots with no valid RTC time and detects a USB serial host is connected, it sends a `MECK_CLOCK_REQ` handshake over serial. If you're using PlatformIO's serial monitor (`pio device monitor`), Meck's `clock_sync` monitor filter answers with your computer's current time.

The filter needs setting up once for each clone of the repo. PlatformIO only finds it in a folder called `monitor`, so copy it there from the repo's top folder:

```
mkdir -p monitor
cp Filter_clock_sync.py monitor/filter_clock_sync.py
```

After that the sync happens by itself and shows in the boot log:

```
MECK_CLOCK_REQ
  (Waiting 3s for clock sync from host...)
  > Clock synced to 1773554535
```

If no USB host is connected (e.g. running on battery), the sync window is skipped entirely with no boot delay.

**Manual fallback:** If you're using a serial terminal that doesn't have the filter (e.g. `screen`, PuTTY), you can paste a `clock sync` command during the 3-second window, or any time after boot. Use the number itself:

```
clock sync 1773554535
```

`$(date +%s)` only works in your computer's own command line, as in the one-liner above. Typed into a serial terminal, the device rejects it as an invalid epoch.

### System Commands

| Command | Description |
|---------|-------------|
| `reboot` | Restart the device |
| `rebuild` | Erase filesystem, re-save identity + prefs + contacts + channels |
| `erase` | Format the filesystem (caution: loses everything) |
| `ls UserData/` | List files on internal filesystem |
| `ls ExtraFS/` | List files on secondary filesystem |
| `cat UserData/<path>` | Dump file contents as hex |
| `rm UserData/<path>` | Delete a file |
| `buzz` | T-Deck Max only: run the vibration motor, to test it. `buzz <1-123>` picks a different effect |
| `help` | Show command summary |

---

## Common Workflows

### First-Time Setup

Plug in your new T-Deck Pro or T-Deck Max and run through these commands to get on the air:

```
set name YourCallsign
set preset Australia
set utc 10
set channel.add local-group
get all
```

### Switching to a Different Radio Preset

Moving from Australia to the US? One command:

```
set preset USA
```

Verify with:

```
get radio
```

### Setting Up Regions

Check with your local mesh community for the region names in use, then set your device default:

```
set region au-nsw
```

If you want a specific channel to use a different region (e.g. a nationwide channel):

```
set channel.scope 1 au
```

Verify everything:

```
get region
get channels
```

### Custom Radio Configuration

If none of the presets match your local group or you need specific parameters, set them directly. You can do it all in one command:

```
set radio 916.575,62.5,8,8
set tx 20
```

Or one parameter at a time if you're only adjusting part of your config:

```
set freq 916.575
set bw 62.5
set sf 8
set cr 8
set tx 20
```

Both approaches apply immediately. Confirm with `get radio` to double-check everything took:

```
get radio
  > freq=916.575 bw=62.5 sf=8 cr=8 tx=20
```

### Troubleshooting Radio Settings

If you're not sure what went wrong, dump everything:

```
get all
```

Compare the radio section against what others in your area are using. If you need to match exact parameters from another node:

```
set radio 916.575,62.5,7,8
set tx 22
```

### Backing Up Your Settings

Use `get all` to capture a snapshot of your configuration. Copy the serial output and save it — you can manually re-enter the settings after a firmware update or device reset if your SD card backup isn't available.

---

## Tips

- **All radio changes apply live.** There is no need to reboot after changing frequency, bandwidth, spreading factor, coding rate, or TX power. The radio reconfigures on the fly.
- **Preset selection by number is faster.** Once you've seen `get presets`, use the index number instead of typing the full name. The numbers can change between firmware versions.
- **Settings are persisted immediately.** Every `set` command writes to flash. If power is lost, your settings are safe.
- **SD card backup is automatic.** If an SD card is inserted, settings are backed up to it each time the device starts, so a change reaches the card at the next restart. On a fresh flash, settings restore automatically from the SD card.
- **The `get all` command is your friend.** When in doubt, dump everything and check.