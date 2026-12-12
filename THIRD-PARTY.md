# Third-party code and attribution

wuc24 itself is published without a licence of its own. This file records what
it was built from, who holds the copyright, and under what terms — the full
licence texts are in `licenses/`.

One thing to be aware of before redistributing it: parts of this are derived
from the Dolphin Emulator (GPL-2.0-or-later), and it links statically against
three LGPL-3.0 libraries. Those licences apply to their own code whatever wuc24
declares about itself, and the GPL's terms reach derived work when it is
distributed. Nothing here is a copy of a Dolphin source file — the derivations
are struct layouts and format handling, listed below so the question can be
judged on the specifics rather than guessed at.

---

## Derived from the Dolphin Emulator — GPL-2.0-or-later

<https://github.com/dolphin-emu/dolphin> · Copyright (c) Dolphin Emulator
Project

Dolphin reimplements the Wii's WiiConnect24 stack, which made it the reference
for several on-disk formats that are documented nowhere else. No file here is a
copy of a Dolphin source file, but the following are close enough derivations
that they are treated as such:

| Here | From |
|---|---|
| `aroma/source/wc24.h` — `DLList*`, `WC24File`, `WC24PubkMod` | `Source/Core/Core/IOS/Network/KD/NWC24DL.h`, `WC24File.h` |
| `aroma/source/wc24.h` — `MailListHeader`, `MailListEntry` | `Source/Core/Core/IOS/Network/KD/Mail/MailCommon.h` |
| `aroma/source/wc24.h` — `VffHeader` | `Source/Core/Core/IOS/Network/KD/VFF/VFFUtil.h` |
| `aroma/source/wc24.h` — entry flag meanings (RSA-signed, encrypted) | `NWC24DL.cpp` |
| `aroma/source/vff.cpp` — hand-populated FATFS state, the −480 sector skew | `VFF/VFFUtil.cpp` |
| `aroma/source/wc24dec.cpp` — 320-byte header strip, AES-OFB decrypt | `NetKDRequest.cpp` |
| `aroma/source/msgcfg.cpp` — `nwc24msg.cfg` layout and checksum | `NWC24Config.h/.cpp` |

Two deliberate departures from Dolphin's behaviour, both for safety on real
hardware rather than in an emulator:

- Dolphin deletes a VFF outright when a write into it fails. This does not, and
  never truncates or removes a container: it is a console's only copy.
- Every sector access is bounds-checked here.

`mail::BuildEntry` in `aroma/source/mailmsg.cpp`, which fills in a receive index
entry, follows the rules in an open, unmerged Dolphin pull request that
implements receiving mail: <https://github.com/dolphin-emu/dolphin/pull/12385>
(`Mail/MailParser.cpp`, `Mail/WC24Receive.cpp`, and `KDSaveMail` in
`NetKDRequest.cpp`). That covers the flag bits, the `X-Wii-AppId` and `X-Wii-Cmd`
fields, attachments, and the flag for mail from a download task. It is not a copy.
Setting `tag` from `X-Wii-Tag` is ours, and so is leaving the time at zero, as in
an entry captured off a console.

`tools/dolphin-force-wc24.patch` is a GPL-2.0-or-later test patch for the
Dolphin mail build at PR #12385 commit `64e3a3fb56`. It dispatches a selected
task through Dolphin's existing download worker and mail saver.

[WiiBrew's CHANS reference](https://wiibrew.org/wiki/CHANS_reference) and
[Parse-Channel-Script](https://github.com/Parlane/Parse-Channel-Script) were
used to inspect the CMOC receive script and verify the offsets used by
`tools/cmoc_banner.py`. The parser is an external tool.

The [WiiLink Check Mii Out contest detail format](https://github.com/WiiLink24/MiiContestChannel/blob/main/contest/contest_detail.go)
and [contest mail generator](https://github.com/WiiLink24/MiiContestChannel/blob/main/contest/contest_mail.go)
were used to verify the record size, tags, localized filenames, and optional
thumbnail before writing a contest banner.

Other findings that are **not** from Dolphin, because merged Dolphin does not
implement receiving mail, are documented in the source where they are used: the
`packed_*` encoding, the structure of a received message, and the 32-byte
padding of stored messages. Those were derived from data captured off a
console.

## FatFs — 1-clause BSD-style

<http://elm-chan.org/fsw/ff/> · Copyright (C) ChaN

Vendored verbatim in `third_party/fatfs/`, licence text at
`third_party/fatfs/LICENSE.txt`, per-file copyright headers intact. Only
`ffconf.h` is configured; the sources are unmodified. The disk layer that backs
it (`aroma/source/vff.cpp`) is ours.

## WiiLink — MIT

- <https://github.com/WiiLink24/kaitais> · Copyright (c) 2023 WiiLink
- <https://github.com/WiiLink24/Mail-Server> · Copyright (c) 2023 WiiLink

Used as documentation rather than as source. The kaitai definitions confirmed
mail list layouts already derived from Dolphin, and supplied the meaning of the
`mail_flag` field. Mail-Server established the mail protocol: the CGI
endpoints, their parameters, and their response shapes. Protocol and format
facts are not copyrightable, and no code was taken, but the debt is real and
this project would have been guesswork without them.

## WiiLink WSR-Patcher — no licence stated

<https://github.com/WiiLink24/WSR-Patcher>

Carries no licence file, so no code was taken from it. What is used is a single
fact: that Wii Sports Resort's Check Mii Out data is served from
`miicontest24.wiilink.ca`, the host its own README describes it as patching in.
`kHostOverrides` in `aroma/source/main.cpp` applies that substitution at download
time.

## Linked libraries — LGPL-3.0

- [WiiUPluginSystem](https://github.com/wiiu-env/WiiUPluginSystem)
- [libmocha](https://github.com/wiiu-env/libmocha)
- [libnotifications](https://github.com/wiiu-env/libnotifications)

Statically linked. LGPL-3.0 section 4 allows this provided the recipient can
relink the work against a modified version of the library; complete
corresponding source for this project is available, and the build is
reproducible with the pinned toolchain in `Dockerfile`, which satisfies that.

## wut

<https://github.com/devkitPro/wut>

The Wii U toolchain headers and runtime, used through the devkitPro
distribution.

## Wii U standby research

| Reference | Used for |
|---|---|
| [Nintendo Standby Functions overview](https://en-americas-support.nintendo.com/app/answers/detail/a_id/1336/p/603) and [configuration guide](https://en-americas-support.nintendo.com/app/answers/detail/a_id/1495/~/how-to-configure-the-standby-functions) | Stock standby behavior, the power LED, and the scheduled wake interval. |
| [WiiUBrew Boot1](https://wiiubrew.org/wiki/Boot1), [SMC](https://wiiubrew.org/wiki/Hardware/SMC), and [IOSU power management](https://wiiubrew.org/wiki//dev/pm) | Background research on the SMC timer wake and IOSU power states. |
| [minute](https://github.com/StroopwafelCFW/minute_minute) | Eco-mode boot handling, timer wake detection, and the SD plugin autoboot selection. |
| [Stroopwafel](https://github.com/StroopwafelCFW/stroopwafel) | IOSU plugin entry points, SD filesystem interfaces, and the socket service request layout in `wafel_core/source/socket.c`. `standby/build.sh` builds with the upstream plugin example from an external checkout. |
| [minute plugin loader](https://github.com/StroopwafelCFW/minute_minute/blob/35e45d428029a363eec7c51909961c5434d8fdf6/source/ancast.c#L728) and [crash display](https://github.com/StroopwafelCFW/minute_minute/blob/35e45d428029a363eec7c51909961c5434d8fdf6/source/main.c#L1452) | Compared the RAM reserved for the two probe binaries and identified the menu entry for reading the crash buffer. |
| [Stroopwafel dynamic linker](https://github.com/StroopwafelCFW/stroopwafel/blob/f25549da89ebe967bc9e452434ca77f4884b66ff/wafel_core/source/dynamic.c) | Checked the relocation types and import resolution when investigating the socket probe's boot freeze. |
| [Stroopwafel FSA wrapper](https://github.com/StroopwafelCFW/stroopwafel/blob/f25549da89ebe967bc9e452434ca77f4884b66ff/wafel_core/source/services/fsa.c#L8) and [WiiUBrew `/dev/fsa`](https://www.wiiubrew.org/wiki//dev/fsa) | Identified the MCP-specific open function and the IOSU filesystem device used to open a dedicated handle. |
| [WiiUBrew `/dev/socket`](https://wiiubrew.org/wiki//dev/socket) | Cross-checked the socket creation request and looked up the connection and transmit interfaces for the next standby test. |
| [WiiUBrew IOSU syscalls](https://wiiubrew.org/wiki/IOSU_syscalls) and [decaf IOS IPC definitions](https://github.com/decaf-emu/decaf-emu/blob/e6c528a20a41c34e0f9eb91dd3da40f119db2dee/src/libdecaf/src/ios/ios_ipc.h#L177) | Used as references for the asynchronous ioctl prototype and to cross-check the reply result offset. |
| [Stroopwafel interface status](https://github.com/StroopwafelCFW/stroopwafel/blob/f25549da89ebe967bc9e452434ca77f4884b66ff/wafel_core/source/services/net_ifmgr_ncl.c#L47), [wupserver startup](https://github.com/StroopwafelCFW/stroopwafel/blob/f25549da89ebe967bc9e452434ca77f4884b66ff/wafel_plugin_wupserver/source/wupserver.c#L436), and [decaf socket errors](https://github.com/decaf-emu/decaf-emu/blob/e6c528a20a41c34e0f9eb91dd3da40f119db2dee/src/libdecaf/src/ios/net/ios_net_enum.h#L75) | Cross-checked the interface readiness query and decoded the network-unreachable result from the console. |
| [Stroopwafel IOSU send and receive](https://github.com/StroopwafelCFW/stroopwafel/blob/f25549da89ebe967bc9e452434ca77f4884b66ff/wafel_core/source/socket.c#L157) and [wut socket flags](https://github.com/devkitPro/wut/blob/master/include/sys/socket.h) | Verified the socket I/O vector layout and the nonblocking flag for the HTTP fixture. |
| [WiiLink Forecast Channel](https://wiilink.ca/en-GB/services/forecast/) and [WiiBrew Forecast Channel data notes](https://wiibrew.org/wiki/Forecast_Channel) | Identified the public forecast service and selected `short.bin` as the first live standby fetch. |
| [Nintendo Wii U operations manual](https://www.nintendo.com/eu/media/downloads/support_1/wii_u_3/WiiU_OperationsManual_EN.pdf#page=15) and [WiiUBrew MCP functions](https://wiiubrew.org/wiki//dev/mcp) | Checked stock standby completion behavior and the documented Eco auto-power-down timer and watchdog. |
| [WiiUBrew CAFE-IOS devices](https://wiiubrew.org/wiki/CAFE-IOS) and [decaf MCP volume map](https://github.com/decaf-emu/decaf-emu/blob/e6c528a20a41c34e0f9eb91dd3da40f119db2dee/src/libdecaf/src/ios/mcp/ios_mcp_mcp_device.cpp#L48) | Cross-checked the vWii storage device and volume name for the read-only probe. |
| [Stroopwafel raw FSA operations](https://github.com/StroopwafelCFW/stroopwafel/blob/f25549da89ebe967bc9e452434ca77f4884b66ff/wafel_core/source/services/fsa.c#L494) | Used the raw open, read, and close wrappers to test partition access in Eco without a filesystem mount. |
| [wut MCP Eco settings](https://github.com/devkitPro/wut/blob/master/include/coreinit/mcp.h) | Identified the stock maximum-on-time setting and confirmed the setter persists it to SLC. The diagnostic only reads the settings file. |
| [WiiUBrew System Menu](https://wiiubrew.org/wiki/System_Menu) and [FTPiiU volume mapping](https://github.com/wiiu-env/ftpiiu_plugin/blob/main/source/wiiu/platform.cpp#L145) | Looked up the system configuration alias and verified the SLC device and volume names for the Aroma export. |
| [WiiUCrashLogDumper v0.1](https://github.com/wiiu-env/WiiUCrashLogDumper/releases/tag/v0.1) | External Aroma app used to copy existing system logs to SD during wake-window testing. |
| [WiiUBrew IOSU resource managers](https://wiiubrew.org/wiki/IOSU) and [GaryOderNichts's Eco daemon notes](https://gist.github.com/GaryOderNichts/357df4dcf4ba69962b10c91c6f1d7240) | Checked the Eco daemon's relationship to network initialization while investigating the wake cutoff. |
| [MochaPayload MCP symbols](https://github.com/wiiu-env/MochaPayload/blob/383a334fc3e304d403dd69b994baaee3752c01dc/source/ios_mcp/imports.ld#L70) and [MochaPayload syslog layout](https://github.com/wiiu-env/MochaPayload/blob/383a334fc3e304d403dd69b994baaee3752c01dc/source/ios_mcp/source/syslogserver.h#L22) | Provided the buffer address and layout for a retired Eco timing trace. |
| [WiiUBrew CAFE-IOS memory map](https://wiiubrew.org/wiki/CAFE-IOS) | Cross-checked the IOS-MCP address range for a retired capture probe. |

The standby target uses Stroopwafel headers and builds against the example
startup and linker files in the external checkout. Those upstream files are
used at build time and stay in their original repository.
