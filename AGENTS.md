# wuc24 standby handoff

## Goal and working rules

- Add true Wii U Eco-mode downloading for vWii WiiConnect24 content. The
  Eco daemon hold extends the wake, and one wake has downloaded all 31 jobs
  to SD. The Aroma import of those files into vWii works. DNS
  lookups during standby work. Downloading only what changed is written,
  and its first wake worked. Skipping works, and retries
  were added after a wake stopped early on one slow connection.
  Keep the live Aroma plugin available.
- The CMOC contest banner fix is integrated into live updates and standby
  imports. The new Aroma build is deployed. Dolphin and host checks passed.
  It works on hardware: the vWii Menu tile showed the live contest. See
  **CMOC banner** below.
- The working tree is on `standby-download` at `34d37a4` (the PR #1 merge).
  The standby work and source move are uncommitted. The deleted `source/`
  paths and untracked `aroma/` are the intended move. Leave other local
  changes intact.
- Put third-party documentation and repository references in
  [THIRD-PARTY.md](THIRD-PARTY.md). The build and probe behavior is documented
  in [standby/README.md](standby/README.md).
- Read `TESTING.md` before touching hardware, if it exists. It is gitignored
  and holds the console's address, what is installed on its SD card, and the
  local scratch paths. Keep those details, and anything else that identifies
  a person, console, or machine, out of this file and other tracked files.
- Prefer SD-only experiments. The user is open to a verified, reversible
  change through the stock Eco-settings API if the NAND write is disclosed
  in the README. Preserve the original settings and verify the specific
  field and units before any such test. The standby worker writes to SD.
  Aroma's live updater and standby importer write channel data to vWii NAND.
- Keep focus on standby. The user explicitly deferred the unrelated Aroma
  config-menu freeze investigation. No changes for that investigation were
  deployed or retained.

## Source and builds

| Component | Location | Role |
| --- | --- | --- |
| Aroma WUPS plugin | `aroma/source/` and root `Makefile` | Live updates, standby imports and queue export, and read-only Eco settings export. |
| Stroopwafel IOSU plugin | `standby/source/main.c`, `standby/source/queue.c`, `standby/build.sh` | Timer-wake detection, network and timing probes, and SD staging. |

The local builder images are `wuc24-builder:latest` and
`devkitpro/devkitarm:latest`. Build in scratch space to avoid collisions
with existing build artifacts in the worktree. Run from the repository root
with `STROOPWAFEL_ROOT` set to a Stroopwafel checkout.

```sh
aroma_build=$(mktemp -d /tmp/wuc24-aroma.XXXXXXXX)
cp -R Makefile aroma standby third_party "$aroma_build/"
docker run --rm --network none --user "$(id -u):$(id -g)" \
  -v "$aroma_build:/project" -w /project wuc24-builder:latest \
  make -j4 GIT_REV="$(git rev-parse --short HEAD)"

standby_build=$(mktemp -d /tmp/wuc24-standby.XXXXXXXX)
cp -R standby/. "$standby_build/"
docker run --rm --network none --user "$(id -u):$(id -g)" \
  -v "$standby_build:/plugin" -v "$STROOPWAFEL_ROOT:/stroopwafel:ro" \
  -e STROOPWAFEL_ROOT=/stroopwafel -e WUC24_PROBE_ECO_WINDOW=1 \
  devkitpro/devkitarm:latest bash /plugin/build.sh
```

The outputs are `$aroma_build/wuc24.wps` and
`$standby_build/90wuc24_standby.ipx`. For the downloader, replace the
window probe switch with `-e WUC24_DOWNLOAD=1 -e WUC24_HOLD_SECONDS=300`.
The stock build and the all-host
build are separate from the timing probe.

## Hardware and deployment

- Deploy over the console's FTP server while Aroma is running. The SD root
  over FTP is `/fs/vol/external01/`. There is no serial log.
- The tests boot through minute's **Patch (sd) and boot IOS (slc)** option.
  **Patch (slc) and boot IOS (slc)** was usable as a recovery path when an
  SD probe failed. The SLC and SD plugin sets can differ.
- Stage plug-in uploads under a non-loadable suffix, read back with `cmp`,
  rename into place, then verify the active file. Park a diagnostic by
  renaming it so its filename no longer ends in `.ipx`. Keep a recoverable
  copy of any replaced file. Limit FTP writes to the SD card.
- For an Eco test, shut down normally, let the orange wake finish, and
  return to Aroma to pull the SD markers. Purple blinks have been observed
  during the wake, including on runs that returned to red. The window
  probe was loaded by Eco after an SD upload without a separate intervening
  full boot. The most recent settings test used a two-hour interval with
  Standby Functions enabled and Quick Start off.

## What the tests established

- An early IOSU probe hard-locked normal boot after “Jumping to IOS.”
  Stroopwafel's MCP-specific `FSA_Open()` paired with `iosClose()` caused
  the problem in the isolated tests. Opening a private `/dev/fsa` handle
  and closing only that handle worked on normal and timer boots. Reuse the
  private-handle pattern in `write_sd_file()`.
- Reading the vWii task list directly in Eco failed. The tested filesystem
  paths returned not found. A raw open of `/dev/slccmpt01` succeeded, but
  its first read returned `DATA_CORRUPTED`. The user chose the Aroma
  export. It is now
  automatic, with **Diagnostics → Rebuild standby download list** to write
  `sd:/wuc24-standby-queue.txt` from the console's `nwc24dl.bin` with
  Aroma's existing job builder, URL overrides, subtask expansion,
  deduplication, and channel settings. The tested pre-CMOC manifest had
  31 jobs across six hosts, including 24 News parts. The next export with
  Check Mii Out enabled also includes its contest banner task.
- Eco networking was usable around nine seconds after IOSU boot. The LAN
  HTTP test succeeded. Forecast `short.bin` (8,120 bytes) and a News part
  (118,294 bytes) matched their PC downloads byte for byte. The single-host
  test saved three News parts per wake and resumed through six parts.
- The all-host diagnostic staged 5 jobs on its first wake and 11 on its
  next. Its verified SD cursor `wuc24-standby-all-cursor.bin` has job
  index 16 and manifest identity `04eeb8ff`. Completed bodies are in
  `wuc24-standby-cache-04eeb8ff-*.bin`. The next incomplete job is News
  part `.14`. The diagnostic advances the cursor after saving a complete
  response. A later run completed all
  31 jobs, as described below.
- In the all-host run, the incomplete request started at 58.682 seconds
  after IOSU boot. It received 39,692 of 94,950 body bytes before receive
  returned `0xfff50018` (`NotSock`) at 59.595 seconds. Its report is
  `sd:/wuc24-standby-fetch-recv-detail.txt`. An earlier LED observation
  was roughly 48 seconds. The LED and IOSU timings have different origins.
- The current `WUC24_PROBE_ECO_WINDOW=1` build saved SD timestamps at
  10.030536 and 55.051215 seconds. A fresh TCP socket opened and closed
  successfully at each sample. There were no SD or TCP markers for 59
  seconds or later. This bounds the last observed progress without
  identifying the shutdown requester or whether a service stopped first.
  Preserve or move old `wuc24-eco-window-*.txt` samples before another run.
- The combined MCP executable-memory capture and RAM syslog trace booted
  with Patch SD but hard-locked during Eco and left no capture. It was
  disabled and removed from the build options. The exact failing operation
  is unknown. Copying 100 persisted system logs with the Aroma log dumper
  yielded normal boot records and no useful timed-wake shutdown event.

## Eco settings and open question

In Aroma, use **wuc24 → Diagnostics → Copy Eco settings to SD** and close
the menu. The exporter writes `sd:/wuc24-eco-settings-original.xml`, replacing
the previous snapshot. The live updater shares its worker. If **Update at
boot** is running, wait for it to finish and check `sd:/wuc24.log` for
“copied Eco settings to SD” before treating the file as a fresh export.

The read worked via a temporary, client-local mount of `/dev/slc01`.
The direct Cafe `/vol/system/config/eco.xml` and
`/vol/storage_slc01/sys/config/eco.xml` attempts returned not found on this
console. The IOSU settings probe also did not find the file during Eco.

Verified fresh exports after the one-hour and two-hour System Settings
interval tests were byte-for-byte identical. Both contained `enable=1`,
`max_on_time=3601`, `default_off_time=15`, and `wd_disable=0`. The user had
noticed that 3601 is close to one hour in seconds. It stayed fixed when the
configurable interval changed. MCP reads it as seconds, and 3601 disables
the timer. It does not cause the roughly 60-second cutoff.

The documented stock API `MCP_ChangeEcoSettings` persists settings to
`eco.xml` on Wii U SLC. The MCP documentation says invoking it during Eco
resets the Eco auto-power-down timer. The retail Cafe setter is documented
as Espresso-only. The watchdog setting has a separate debug-only command.
No settings change is needed for the hold described below. A decisive test
keeps SD and networking usable beyond the previous cutoff and still returns
to red.

## Eco daemon findings

Read from captures of the ACP and MCP code. The first hardware run of the
hold failed, as described at the end of this section.

- The wake has no fixed length. IOS-ACP hosts the Eco daemon (`/dev/emd`),
  which counts its users. The stock Eco title `00050010-10066000` takes a
  reference when it starts and drops it when its work is done. The daemon
  checks the count once a second. At zero it asks MCP for standby with
  ioctl `0x66` and `{4, 0, seconds}`.
- `seconds` is `nn.emd.standby_mode_length` times 60. It is the sleep before
  the next wake.
- `/dev/emd` takes `iosIoctlv(fd, 0, 1, 1, vectors)`. Vector 0 receives the
  result word. Vector 1 holds `{1, 1, 0, command}`. Command 2 acquires a
  reference and 3 releases it. Acquire fails until the daemon is in Eco mode.
- MCP arms its auto-power-down timer only when `max_on_time` is at most 3600
  seconds. The exported value is 3601, so there is no stock limit on a wake.
  Anything that holds a reference must enforce its own limit.
- `WUC24_HOLD_SECONDS` builds a hold into the standby plugin. A separate
  thread releases it when the worker finishes or the limit passes.
- First run, window probe with a 180-second hold: the last open of `/dev/emd`
  returned `0xfffffffa` (no such device) and no reference was ever acquired.
  The console still stayed awake and ignored the power button until it was
  forced off. SD writes and local socket creation worked at every sample
  through 170 seconds. MCP's device table lists `/dev/emd` for Eco boots.
  The next run opened `/dev/emd` once at 20.066 seconds, got a valid handle,
  and returned to red normally. So MCP can open the device, and in the failed
  run startup apparently stalled before ACP registered it. The main suspect is
  the immediate, repeated opens during early MCP startup. That is not proven.
- That run wrote SD samples at 10, 55, 59, and 61 seconds. TCP socket creation
  worked at 59 and failed at 61. There was no 65-second sample. The network
  stops before SD access does.
- The hold now waits until 20 seconds, retries every two seconds, and asks MCP
  for standby directly if the release does not end the wake.
- The revised hold worked on its first run with a 120-second limit. It
  acquired at 20.147 seconds, and SD writes and local TCP socket creation
  succeeded at every sample through 120 seconds. There was no 150-second
  sample. The user timed the wake at about 2m15s, against 1m13s without a
  hold, and the console returned to red.
- The all-host downloader with a 300-second limit then saved all 31 jobs in
  one wake. Every file matched a PC download byte for byte. The worker finished
  at 165.72 seconds, the cursor wrapped to 0, and the console returned to red.
  That build downloaded the whole list again at every timed wake. See
  "Downloading only what changed".
- `standby/tools/iosu_dump/` copies the ACP and MCP code to
  `sd:/wuc24-iosu/` from Aroma using kernel reads. Reading past a segment's
  last mapped page hangs the console, so keep its limits conservative.

## Import into vWii

First hardware run: one wake saved all 31 files, finishing at 190.86 seconds,
and the next Aroma boot imported all six channels. Forecast, News, and Wii
Sports Resort were written and verified. The other three were unchanged, so
nothing was written for them. The used files were deleted and no journal was
left. Opening the channels in vWii has not been confirmed yet.

- `aroma/source/standby.cpp` holds the SD exchange and has a PC test,
  `tools/standby_test.cpp`. `BootJob` in `main.cpp` picks the import when an
  active `*wuc24_standby.ipx` is in `sd:/wiiu/ios_plugins/`, otherwise the live
  update. The import never downloads channels. Mail keeps its cooldown.
- The import reuses `RunPipeline`, so decoding, backup, journal, and
  verification are the same as for a live update.
- Saved files are deleted once used, so any that exist are new. A changed queue
  deletes the files saved for the old one.
- Every saved file now ends in a 12-byte seal. Files from builds before this
  have none and are refused.

## DNS during standby

Works on hardware. Two wakes resolved their hosts this way and completed the
list between them, and the next boot imported the remaining five channels.

Saving was the slow part. In the second wake, with per-file timings, 11 of 12
response files took about 10 seconds each to save, whatever their size, against
0.6 to 3.7 seconds to receive. The first took 1.4. Updating the small cursor file
took about 0.2 seconds, so the number of SD writes is not the cause, as was first
suspected. Creating and filling a new file is. The cause is unknown. Earlier
wakes did the same work at about 5.5 seconds per file in total. The
downloader now keeps one mount for the whole list. On its first run 30 of 31
saves took about 0.1 seconds. One took 8.6, all of it in the write call. The wake
saved all 31 files and the worker finished at 111.98 seconds.

Do not build server addresses into the plugin. The
early all-host builds did, as a shortcut for the wake tests.

- The Aroma plugin saves the network's assigned DNS servers, read through
  `nn::ac`, to `sd:/wuc24-standby-dns.txt`. No documented IOSU call for them was
  found, and unknown ioctls were not tried during Eco.
- `resolve_host()` queries them over a connected UDP socket, reusing the socket
  calls already proven for TCP. `standby/source/dns.c` holds the packet code and
  is covered by `tools/standby_test.cpp`.

## Downloading only what changed

The first wake, with no dates on record, saved all 31 files and their dates. The
import of those files worked. A second wake skipped 21
unchanged files at about 0.3 seconds each, then stopped: one connection passed
the 2-second limit and there was no retry. A lost packet is suspected. The server
took 48 quick connections from a PC without trouble. The limit is now 6 seconds
with three tries per file. The next wake checked all 31 unchanged files and its
worker finished at 31.61 seconds. A wake that finds a few new files, and the same
skipping in an Aroma download at boot, are still to be tested.

- `sd:/wuc24-seen.bin` holds the `Last-Modified` date of each downloaded URL. The
  code is `standby/shared/seen.c`, built into both plugins. Requests send the
  date as `If-Modified-Since`. All 31 URLs answered 304 when checked from a PC.
- Do not assume a schedule. News parts change through the day, about one an hour
  by their dates, so every wake asks about every file.
- An entry means the console has that version or will after the next import.
  Anything that breaks this must forget the entry, or the file never arrives:
  a failed import, a restore, a changed queue, a file missing from its channel.
- An import now applies whichever files are there, and does not need a whole
  channel's worth. The backup is made only when there is something to write.
- **Download everything now** ignores the dates. **Rebuild standby download
  list** clears them.

## Mail entries in the download list

Ten entries have no filename. They deliver mail. `RunChannelMail` in `main.cpp` now
fetches them whenever mail runs, decodes them like channel files, splits them with
`mail::SplitBundle`, and delivers every message in one write of each inbox file.
The experimental delivery ran on hardware. Inbox delivery of channel mail is
currently disabled. The standby queue includes the CMOC contest task for
banner synthesis and omits inbox deliveries.

- Check Mii Out Channel (`HAPE`): `http://miicontest24.wiilink.ca/151/con_task1.bin`.
  Three messages. The first is for the channel (`X-Wii-Cmd: 00080001`) with
  `con_detail1.bin` and a `thumbnail_*.tpl`, probably what its banner uses. The
  others are message board letters, also tagged with the channel's app id.
- Four system announcements under `cfh.wapp.wii.com` and one at
  `mail.wiilink.ca/1/announcement`. The first four are encrypted although their
  list flags say otherwise, so they fail to decode and are skipped.
- Four Nintendo Channel letters return 404, treated as nothing to deliver.
- `mail::BuildEntry` fills in the index entry following Dolphin PR #12385 (see
  THIRD-PARTY.md). On the CMOC message it gives flag `0x0021122d`, app id
  `0x48415041`, group `0x3031`, command `0x00080001`. Regular mail from the mail
  server now uses it too, in place of constants copied from one captured entry.
  The rules give that entry's flag for multipart mail.
- What was delivered is kept in `sd:/wuc24-mail-seen.bin`, by `Last-Modified`
  date, apart from `wuc24-seen.bin`, which a queue change or restore clears.
- First hardware run: four messages delivered and read back. The Wii Menu showed
  both CMOC letters and WiiLink's, and Check Mii Out showed the contest. The Wii
  Menu banner stayed on its blank background. WiiLink's File-Clearer offers
  deleting CMOC's `wc24pubk.mod` for "dynamic banners not appearing". Not tried.
  **Copy Check Mii Out data to SD** copies the channel's data folder, read-only.
- After the run, the inbox header's total message size was 44 below zero, so the
  console subtracts more than `DeliverAll` adds. Not yet fixed.
- **Diagnostics → Restore inbox from SD backup** puts back the inbox saved before
  the latest delivery. A bad entry may make the Wii Menu report damaged memory.

The standby downloader now steps over a file the server or DNS refuses. Before,
one dead link blocked the rest of the list on every wake.

## Aroma exit freeze

A saved system log showed the plugin crashing the console when the user left
the Wii U Menu during a blocking `connect()`. The exit hooks waited out their
timeouts, then teardown killed the process under the running job. Requests now
wait in short slices and stop when asked. `getaddrinfo()` can still block.

The console later hung once around a Wii U Menu exit, after Miiverse, with no
job running. Suspected, not proven: `SaveStandbyDns()` opened `nn::ac` and never
closed it. It now pairs `Initialize` with `Finalize`. The system logs on SLC do
not record a hang that ends in a forced power-off.

## Startup hang

On 2026-12-11 a live download at boot (no standby plugin) started with the Menu.
Its first NAND write, 552,960 bytes for Forecast, had not finished a minute later,
and the Menu hung on its startup screen. The Menu then exited and restarted. The
second run found the new files in the container with no journal left, so the write
had completed. It also wrote News (3.8 MB) in seconds. Contention with the Menu's
own startup is suspected, not proven.

- The first `VPADRead` came 184 ms after the Menu started, during its startup
  screen, so it does not mark the end of startup. A boot with a 3-second wait after
  it imported News and Wii Sports Resort cleanly.
- A logging boot timed candidate signals from the Menu's start: screens on and
  first GamePad read 0.874 to 0.887 s, first frame 2.6 s, HOME button menu enabled
  7.3 s. No sound voice or frame stall was seen. Boot to Menu took about 35 s from
  the power button, which includes the time before the Menu process starts.
- `BootJob` now waits for the Menu's `OSEnableHomeButtonMenu(TRUE)`, hooked for the
  Menu process only, plus 2 seconds, with a 30-second limit. It does nothing if
  the Menu exits first. The Menu usually restarts once early in a boot. On its
  first boot HOME came at 7.04 s and the Menu came up normally. That boot had
  nothing to import, so a NAND write after this wait is still untested.
- A job cut off by the exit left its notification on screen. `ON_APPLICATION_ENDS`
  now takes it down, and the next start clears the dead job's state.
- One boot with a fixed 60-second delay: the Menu came up normally. It had nothing to import, so a write after the delay is untested.

## Diagnostics actions

Started from the config menu, any action left "saving configs" on screen for good,
even after the action had finished. Opening and closing the menu alone did not.
Starting the job from `ConfigMenuClosedCallback` with a one-second delay still
froze it. The config menu appears to run inside the application's input loop, so
the action is now queued and started by a `VPADRead` hook on the application's
next GamePad read, then one second later. The exact collision is not known. One
action ran this way without the freeze.
- Fixed: after any second job in one Menu session (every Diagnostics action, as
  the boot job runs first, and the standby list refresh after a channel change),
  shutting down hung and launching vWii stayed black. The log ended at the Menu's
  foreground release, before the exit request. `autorun::Start()` freed the
  previous job's finished thread without joining it, then created the next
  thread, likely in the same memory, corrupting the thread list. It now joins a
  finished thread first, and forgets one from a previous application without
  joining. Afterwards Copy Eco settings then power off was clean, and a vWii
  launch right after Download everything now opened. The
  settings menu alone and a settings change without a job never hung.
- Every action except **Download everything now**, which shows its own progress,
  keeps a notification up while it runs and ends it with "finished".
- With that hook in every process (`WUPS_MUST_REPLACE`), launching vWii stayed on a
  black screen. With wuc24 parked, vWii opened. The hook is now for the Wii U Menu
  process only, like the HOME button hook. vWii opened with that build.

## CMOC banner

- CMOC has no `wc24dl.vff`. Its data folder holds `wc24scr.vff` with `onrecv.kwb`,
  a receive script, and `storage.bin`. After the first delivery `storage.bin`
  held `thumbnail_170` at 0x20, behind a header of version 1, size 0x4800 and its
  CRC-32. So the script ran on the delivered message, and stored only the image.
- The script's strings name `getNumAttached` and `readAttached`, and nothing that
  reads a body. A build filed a first part that is not text as an attachment too,
  making `con_detail1.bin` attachment 0 and the thumbnail 1, with the body still
  pointing at the first part. Delivered alone, that entry left the vWii Menu on a
  black screen at start. **Restore inbox from SD backup** recovered it. The change
  was reverted. Do not repeat it. A next attempt needs a captured entry from a
  console that received CMOC mail itself.
- That build also had the `VPADRead` hook in every process, which on its own
  kept vWii from launching, so the entry may not have been the cause. A later
  black screen came after starting a re-delivery and launching vWii, with the
  inbox untouched and no new backup, so the job was likely still downloading.
  Channel mail is now off (`kChannelMailEnabled`) and the re-delivery option is
  gone.
- Dolphin built from PR #12385 (see THIRD-PARTY.md), with the Wii Menu from its
  online update and WiiLink's patched CMOC, reproduced the banner stuck on its
  background using the console's `wc24scr.vff`. With `storage.bin` empty, its
  banner animated, and so did the console's file with only `storage.bin` zeroed.
  Diagnostics to swap in that zeroed copy were removed unused once the import
  below worked.
- How to run the Dolphin build headless, drive the Wii Remote pointer and keep
  its emulated NAND is in TESTING.md.
- The goal is the dynamic contest banner. To force native delivery in Dolphin,
  apply [tools/dolphin-force-wc24.patch](tools/dolphin-force-wc24.patch) to the
  Dolphin mail build and launch it with `WUC24_DOLPHIN_FORCE_FILE` set to a
  host-side trigger path. In that mode the download worker reads a task index
  from the trigger file and runs the normal download and mail-save code
  immediately. Publish the trigger with an atomic rename. Task 8 delivered
  three messages before its scheduled time. The channel message
  has `con_detail1.bin` as the body and one thumbnail attachment. The two Wii
  Message Board letters were consumed on the next Wii Menu boot. The contest
  message remained in the inbox and `storage.bin` stayed unchanged.
- Disassembling CMOC's `onrecv.kwb` confirmed that command `00080001` writes
  attachment 0 as contest details at `0x20` and attachment 1 as the image
  at `0x220`. With only one attachment it writes that payload as the details,
  which matches the broken thumbnail-only storage from the console.
  [tools/cmoc_banner.py](tools/cmoc_banner.py) rebuilds the expected storage
  from the saved contest message. Its `--replace-vff` option replaces the
  uniquely identified contiguous storage region in a copy of the original
  VFF. This restored the contest thumbnail and scrolling text on Dolphin's
  Wii Menu tile.
- Aroma applies the same format through the normal live and standby import
  pipeline. Check Mii Out's numbered contest mail task maps to
  `wc24scr.vff/storage.bin`. It preserves the inbox and the receive script,
  supports contests with and without images, and uses the existing channel
  backup, journal, and readback. The standby IPX transports the original
  response and needed no binary changes.
- First hardware run (2026-12-12): **Download everything now** wrote contest
  172 into `wc24scr.vff` and verified it, after a reboot the vWii Menu tile
  showed the dynamic banner. The download had first failed with
  `wc24pubk.mod` not found, because the key had been deleted with WiiLink's
  File-Clearer. Opening Check Mii Out once recreated it.
- For the hardware check, boot the new Aroma build and confirm that the
  standby manifest includes the CMOC `storage.bin` destination. If the boot
  job is on cooldown, check again after the next scheduled refresh. Let an
  Eco wake finish, then boot Aroma to import. Check the log for a verified
  write or an unchanged container, then boot vWii and look at the Wii Menu
  tile.
- The CMOC key file verifies WiiLink's signature on `con_task1.bin`, so
  File-Clearer's key deletion does not apply here.
