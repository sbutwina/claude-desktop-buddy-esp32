# Hardware Buddy BLE Protocol

This is the wire protocol the Claude desktop apps speak over Bluetooth LE.
You don't need anything from this repository to implement it. Any device
that can advertise the Nordic UART Service and parse newline-delimited JSON
will work: Arduino, ESP32, nRF52, a Raspberry Pi with a BLE dongle.

## Enabling the bridge

The BLE bridge is off by default. In Claude for macOS or Windows:

1. **Help → Troubleshooting → Enable Developer Mode** — adds a **Developer**
   menu to the menu bar.
2. **Developer → Open Hardware Buddy…** — opens the pairing window.
3. Click **Connect** and pick your device from the scan list. The OS will
   prompt for Bluetooth permission on first use.

Once paired the bridge auto-reconnects in the background; you only need the
window open for initial pairing, the stats panel, or the folder drop target.

## Transport

**BLE Nordic UART Service** (the de-facto serial-over-BLE standard):

|                               | UUID                                   |
| ----------------------------- | -------------------------------------- |
| Service                       | `6e400001-b5a3-f393-e0a9-e50e24dcca9e` |
| RX (desktop → device, write)  | `6e400002-b5a3-f393-e0a9-e50e24dcca9e` |
| TX (device → desktop, notify) | `6e400003-b5a3-f393-e0a9-e50e24dcca9e` |

Advertise a name starting with `Claude` over the Nordic UART Service so the
device picker can filter to you. Appending a few bytes of your BT MAC keeps
multiple devices distinguishable in the picker.

Everything on the wire is UTF-8 JSON—one object per line, terminated with
`\n`. The desktop reassembles multi-packet lines on its end (notifications
fragment at the MTU boundary, just send the bytes). Your device needs to do
the same: accumulate bytes until you see `\n`, then parse.

## Heartbeat snapshot

The desktop apps send a heartbeat snapshot whenever something changes, plus
a keepalive every 10 seconds:

```json
{
  "total": 3,
  "running": 1,
  "waiting": 1,
  "msg": "approve: Bash",
  "entries": ["10:42 git push", "10:41 yarn test", "10:39 reading file..."],
  "tokens": 184502,
  "tokens_today": 31200,
  "prompt": {
    "id": "req_abc123",
    "tool": "Bash",
    "hint": "rm -rf /tmp/foo"
  }
}
```

| Field          | Meaning                                                                           |
| -------------- | --------------------------------------------------------------------------------- |
| `total`        | Count of all sessions                                                             |
| `running`      | Sessions actively generating                                                      |
| `waiting`      | Sessions blocked on a permission prompt                                           |
| `msg`          | One-line summary suitable for a small display                                     |
| `entries`      | Recent transcript lines, newest first (capped to a few)                           |
| `tokens`       | Cumulative output tokens since the desktop app started                            |
| `tokens_today` | Output tokens since local midnight (persisted, survives restart)                  |
| `prompt`       | Only present when a permission decision is needed. The `id` is what you echo back |

A few useful derived signals: `running > 0` means at least one session is
actively generating, `waiting > 0` means a permission prompt is blocking,
and `total == 0` means nothing is open. `tokens_today` resets at local
midnight if you want a daily counter.

If you don't receive a snapshot for ~30 seconds, treat the connection as
dead.

## Turn events

Each completed turn also fires a one-shot event containing the raw SDK
content array—text blocks, tool calls, and any other content from the
message. Events that serialize larger than 4KB are dropped (measured in
UTF-8 bytes, not character count).

```json
{
  "evt": "turn",
  "role": "assistant",
  "content": [{ "type": "text", "text": "..." }]
}
```

## Permission decisions

When `prompt` is present, your device can return a response. Send one of:

```json
{"cmd":"permission","id":"req_abc123","decision":"once"}
{"cmd":"permission","id":"req_abc123","decision":"deny"}
```

The `id` must match `prompt.id` exactly. The desktop forwards this to the
session manager: `"once"` approves the tool call, `"deny"` rejects it.

## One-shot on connect

Time sync (epoch seconds + timezone offset in seconds):

```json
{ "time": [1775731234, -25200] }
```

Owner name (the user's first name from their account):

```json
{ "cmd": "owner", "name": "Felix" }
```

## Commands and acks

Any command the desktop sends with a `cmd` field expects a matching ack:

```json
{ "ack": "<same as cmd>", "ok": true, "n": 0 }
```

Set `ok:false` and optionally `error:"..."` if you couldn't do it. `n` is a
generic counter (e.g. bytes written for chunk acks, otherwise 0).

| Command                          | Payload                  | Ack you send back            |
| -------------------------------- | ------------------------ | ---------------------------- |
| `{"cmd":"status"}`               | —                        | see Status response below    |
| `{"cmd":"name","name":"Clawd"}`  | sets device display name | `{"ack":"name","ok":true}`   |
| `{"cmd":"owner","name":"Felix"}` | sets owner name          | `{"ack":"owner","ok":true}`  |
| `{"cmd":"unpair"}`               | erase stored BLE bonds   | `{"ack":"unpair","ok":true}` |

**Status response.** The desktop polls this every couple of seconds to
populate the Hardware Buddy window's stats panel:

```json
{
  "ack": "status",
  "ok": true,
  "data": {
    "name": "Clawd",
    "sec": true,
    "bat": { "pct": 87, "mV": 4012, "mA": -120, "usb": true },
    "sys": { "up": 8412, "heap": 84200 },
    "stats": { "appr": 42, "deny": 3, "vel": 8, "nap": 12, "lvl": 5 }
  }
}
```

You can omit fields you don't have. `bat.mA` negative means charging.

## USB panel commands (`panel_*`, USB-only reply)

Used by the browser Web Serial control panel. Same newline-terminated JSON
stream as USB mode; replies are written to the USB serial port ONLY, never over
BLE. These commands do not count as a bridge heartbeat, so polling never makes
the device report "connected". There is no auth: physical USB access is the
trust boundary.

| Command | Payload | Effect | Reply |
|---|---|---|---|
| `panel_state` | `g` (last `g` seen), `b` (last `b.n` seen), `mute`: bool, all optional. Without `g` the reply also carries `pets` | snapshot of device state | `{"ack":"panel_state","ok":true,"data":{...}}` |
| `panel_btn` | `btn`: `"pwr"`\|`"key"`\|`"boot"`, `hold`: bool | one virtual button press (tap, or hold past the long-press threshold); `ok:false` on a bad `btn`, if a press is still in flight, for `pwr` with `hold:true` (a PWR hold powers the device off; refused remotely), or for `key`/`boot` while a prompt is pending (those answer the prompt on the device; remotely use `panel_decide`, which checks the prompt id) | `{"ack":"panel_btn","ok":<bool>}` |
| `panel_set` | `idx` 0..9 (settings row), optional `val` | without `val`: same as selecting that settings row (cycles). With `val`: sets the row to that value (table below), with the row's usual side effects and one flash write, none if unchanged; `ok:false` (nothing written) for the reset/back rows, out of range, or a wrong-typed `val` | `{"ack":"panel_set","ok":<bool>}` |
| `panel_backup` | none | all persisted stats + settings + names + species | `{"ack":"panel_backup","ok":true,"data":{...}}` |
| `panel_restore` | `data`: a backup object | validates every field first; any failure = `ok:false` and nothing written. Otherwise writes stats/settings/names/species, applies volume/rotation/species live | `{"ack":"panel_restore","ok":<bool>}` |
| `panel_cue` | `i` 0..7, and either `t`: `[[freqHz,durMs],...]` (1..3 tones) or `reset`:true | sets cue `i` (or restores its compiled-in default) and saves the whole cue table as one NVS blob write; `ok:false` (nothing written) for a bad `i`, 0 or >3 tones, or a tone outside 100..6000 Hz / 10..1000 ms | `{"ack":"panel_cue","ok":<bool>}` |
| `panel_decide` | `id`, `decision`: `"once"`\|`"deny"` | answers the pending prompt only if `id` equals the current prompt id and it is unanswered | `{"ack":"panel_decide","ok":<bool>}` |
| `panel_reset` | `item`: `"char"`\|`"factory"` | delete character / factory reset, then restart (no on-device confirm; the page confirms) | `{"ack":"panel_reset","ok":<bool>}` sent before the restart |

`panel_set` `val` domains:

| idx | row | `val` |
|---|---|---|
| 0 | brightness | 0..4 (live only; brightness is not persisted) |
| 1 | volume | 0, 20, 40, 60, 80, 100 (plays the feedback beep) |
| 2, 3, 4, 5, 8 | sound, bluetooth, led, transcript, uptime | `true`/`false` (JSON bool only) |
| 6 | clock rotation | 0 auto, 1 portrait, 2 landscape |
| 7 | pet | species index `0..pets.length-1`, or `-1` = installed GIF (only if one is installed) |
| 9 | rotation | 0, 180, 270 (degrees) |

Sound cues: the eight cues are `approve`, `deny`, `menu / nav`, `needs attention`,
`busy started`, `session finished`, `celebrate`, `low battery` (index 0..7 in that order).
Each plays its tones back to back through the normal beep path (sound/nap gating, mute and
`b.q` all apply). Limits come from the 16 kHz codec: 8 kHz would be a silent sine, so
frequency tops out at 6000 Hz. Other beeps (volume feedback, reset, select, long-press,
power-off, pet tap, passkey, un-mute) are fixed. A full `panel_state` (request without `g`)
adds `"cues":[{"n":"approve","t":[[2400,60]],"def":true},...]` in that order; `def` is true when
the cue equals its default. Delta polls omit it.

`mute:true` on `panel_state` silences the device speaker for 5 s from that
request (the page repeats it each poll; it lapses on its own). Beeps are still
queued in `b.q` for the browser; `mute:false` cancels at once. `b.mute` reports
the current state.

`panel_backup` `data` (`v` = 1; `rot` in degrees; `species` = index or -1 for GIF;
brightness and `lastSessionSeconds` are not included). The full restore command
is under 1000 bytes in the worst case (all eight cues at three maximal tones), inside the
1023-byte USB line buffer. `cues` is optional on restore (older backups): absent leaves the
cues untouched; present must be 8 valid cues or the whole restore is rejected:

```json
{"v":1,"stats":{"nap":999,"appr":42,"deny":7,"vel":[11,0,0,0,0,0,0,88],"vidx":3,"vcnt":8,"lvl":2,"tok":123456},
 "cfg":{"sound":false,"bt":true,"led":true,"hud":true,"clockRot":1,"uptime":true,"rot":270,"vol":20},
 "pet":"Zed","own":"Ann","species":5,
 "cues":[[[2400,60]],[[600,60]],[[1800,30]],[[1200,80]],[[1000,40]],[[400,95],[480,35]],[[2000,100]],[[1500,70]]]}
```

Restore limits: `appr`/`deny`/`vel[i]` 0..65535, `vidx` 0..7, `vcnt` 0..8, `lvl` 0..255,
`nap`/`tok` uint32, `vol` 0..100, `clockRot` 0..2, `rot` 0/180/270, `pet` at most 23
and `own` at most 31 bytes, `species` valid (`-1` only with a GIF installed).

An unrecognised `panel_*` command is answered `{"ack":"panel_unknown","ok":false}`.

`panel_state` `data` (strings are JSON-escaped; `p` is absent when no prompt is
pending; `lines` is absent when `g` equals the request `g`):

```json
{"st":{"a":"busy","b":"busy","dots":["run","wait"]},
 "s":{"tot":3,"run":1,"wait":1,"done":false,"tok":31200,"age":2,"conn":true,"via":"bt","msg":"..."},
 "p":{"id":"req_abc","tool":"Bash","hint":"rm -rf /tmp/foo","w":12,"sent":false},
 "g":47,"lines":["newest","..."],
 "pet":{"lv":3,"tok":184502,"appr":18,"deny":2,"nap":3600,"mood":3,"fed":7,"en":4,"vel":[0,0,0,0,0,0,0,0]},
 "dev":{"pct":82,"mV":4050,"mA":-120,"usb":true,"chg":false,"heap":178432,"hmin":151200,"psram":7000000,
        "up":12345,"br":4,"tC":31,"ble":"enc","bt":"Claude-1A2B","mac":"AA:BB:CC:DD:EE:FF",
        "pet":"Buddy","own":"Scott","spec":"capybara","gif":true},
 "cfg":{"brightness":4,"volume":60,"sound":true,"bluetooth":true,"led":true,"transcript":true,
        "clock_rot":0,"pet":1,"uptime":true,"rotation":180},
 "pets":["capybara","duck","..."],
 "ui":{"mode":0,"pg":0,"menu":0,"set":0,"rst":0,"sel":0,"off":0,"nap":0,"pk":0},
 "b":{"n":12,"mute":false,"q":[[400,95],[480,35]]},
 "x":{"a":0,"d":0,"t":0}}
```

`cfg.pet` is the species index (-1 = GIF); `pets` (species names in index order) is sent only when the request has no `g`. `s.tot` is 16-bit. `b.n` is a running beep counter and `b.q` the (up to 8) beeps newer than the
request `b`; a muted device queues none. `ui.mode` is 0 home, 1 pet, 2 info.

## Folder push

The Hardware Buddy window has a drop target. Dropping a folder there streams
its flat contents to your device. The transport is content-agnostic: GIFs,
config blobs, firmware images, whatever you want under 1.8MB total.

```
desktop:  {"cmd":"char_begin","name":"bufo","total":184320}
device:   {"ack":"char_begin","ok":true}

desktop:  {"cmd":"file","path":"manifest.json","size":412}
device:   {"ack":"file","ok":true}
desktop:  {"cmd":"chunk","d":"<base64>"}
device:   {"ack":"chunk","ok":true,"n":<bytes_written_so_far>}
          ...repeat chunk until file is done...
desktop:  {"cmd":"file_end"}
device:   {"ack":"file_end","ok":true,"n":<final_size>}

          ...repeat file/chunk/file_end for each file...

desktop:  {"cmd":"char_end"}
device:   {"ack":"char_end","ok":true}
```

The desktop sends every regular file in the folder (no recursion, dotfiles
skipped), base64-encodes each chunk, and waits for each ack before sending
the next. You decode and append; the protocol is sequential so you don't
need to buffer whole files.

`char_begin.name` is whatever the folder is called, unless the folder
contains a `manifest.json` with a `"name"` field, in which case that wins.

If your device doesn't want pushed files, don't ack `char_begin`. The
desktop times out after a few seconds and tells the user it failed.

## Security and pairing

The desktop app connects whether or not your device requests link
encryption, but transcript snippets and tool-call hints flow over this
link, so an unencrypted device is sniffable by anyone in radio range
with a cheap nRF dongle. You should require **LE Secure Connections
bonding**: mark your NUS characteristics (and the TX CCCD) as
encrypted-only and advertise DisplayOnly IO capability. The first GATT
access then triggers OS pairing — the desktop prompts the user for the
6-digit passkey your device displays — and the link is AES-CCM-encrypted
from then on. Reconnects reuse the stored LTK without re-prompting.

The desktop app supports both encrypted and unencrypted devices. Two
protocol hooks tie into pairing:

- Include `"sec": true` in your status ack's `data` once the link is
  encrypted (or `false`/omit it if you don't bond).
- Handle `{"cmd":"unpair"}` by erasing your stored bonds. The desktop
  sends this when the user clicks **Forget**, so the next pairing shows
  a fresh passkey. Ack it like any other command.

If you accept the folder-push protocol, validate `file.path` before
writing — the desktop sends whatever filenames are in the dropped
folder, so reject `..` and absolute paths unless your filesystem holds
nothing you'd mind overwritten.

## Availability

The BLE API is only available when the desktop apps are in developer mode
(**Help → Troubleshooting → Enable Developer Mode**). It's intended for
makers and developers and isn't an officially supported product feature.
