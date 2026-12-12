# IOSU standby plugin

The Aroma plugin in `aroma/source/` handles live WiiConnect24 updates. This
separate Stroopwafel target is for SD-only standby downloads. The current
build checks timer wake detection, SD access, and TCP socket creation.
It uses no NAND writes and sends no network requests.

Build with devkitARM and a compatible Stroopwafel checkout:

```sh
STROOPWAFEL_ROOT=/path/to/stroopwafel bash standby/build.sh
```

The output is `standby/90wuc24_standby.ipx`. An early build froze during
boot with Stroopwafel's MCP-specific `FSA_Open()` and `iosClose()` pair. A
hardware test confirmed that opening a dedicated `/dev/fsa` handle can
complete an SD marker write on normal boot. A later timer wake produced
both the SD and TCP markers on the same console.

The following markers identify how far the socket probe got:

| File | Meaning |
|---|---|
| `wuc24-standby-normal.txt` | The normal boot callback wrote to SD. |
| `wuc24-standby-wake.txt` | A timer wake callback wrote to SD. |
| `wuc24-standby-tcp.txt` | The timer wake worker created and closed an IPv4 TCP socket. |

Clear old markers between runs. Socket creation alone does not verify network
association, DNS, a peer connection, or an HTTP download.

For a LAN connection test, build with `WUC24_CONNECT_IPV4` set to the
listener's IPv4 address as eight hexadecimal digits and listen on TCP port
48124. A timer wake waits for a ready interface, then attempts one connection and records
`wuc24-standby-connect.txt`, `wuc24-standby-connect-failed.txt`, or
`wuc24-standby-connect-timeout.txt` on SD. The worker records the timeout
after two seconds and retains the request until IOSU replies or shuts down.
On connection success it requests `/wuc24-standby-probe` using HTTP/1.0 and
expects a fixed response with body `wuc24 standby OK!\n`. The validated body
is saved as `wuc24-standby-http.txt`. This is a transport fixture for the
standby downloader.

With `WUC24_CONNECT_FORECAST=1`, the probe uses port 80 and fetches WiiLink's
public Forecast Channel `short.bin` instead. Set `WUC24_CONNECT_IPV4` to the
current IPv4 address for `fore.wiilink24.com`. The worker stages a complete
HTTP 200 body as `wuc24-standby-forecast-short.bin` on SD.

On hardware, an Eco wake fetched an 8,120-byte Forecast Channel payload
that matched the PC reference byte for byte. The probe uses the stock wake
window. See the section on holding the wake open for a way to extend it.

The Aroma plugin writes `wuc24-standby-queue.txt` to SD using the same channel
settings, subtask expansion, hostname overrides, and deduplication as a live
update. With this plugin active as `90wuc24_standby.ipx`, it does so at boot and
when channel settings change. **Diagnostics → Rebuild standby download list**
does it by hand. The export
reads the vWii task list without writing to NAND. Each tab-separated row has
the source task index, VFF path, destination filename, and request URL.
Percent signs and nonprinting bytes in text fields are percent-escaped.
The version header and `END` count allow the reader to reject truncated
manifests.

Check Mii Out's contest task also appears in the exported queue when the
channel is enabled. The standby worker saves the wrapped response to SD.
Aroma decodes it and applies the contest details and thumbnail to the
channel's banner container when it imports the response.

To test the queue on hardware, build with `WUC24_QUEUE_HOST` and
`WUC24_CONNECT_IPV4` for a host in the export. The worker fetches up to
three matching requests per wake, preserving the path and query. It saves
each complete response under a filename derived from the queue and its
position, then saves the next position to SD. A changed export or host
restarts the cursor. The current diagnostic pins one host and address.
That probe has no DNS lookup.

Each saved response ends in a 12-byte seal: the magic number `0x57554353`, the
body size, and the body's 32-bit FNV-1a hash, all big-endian. The Aroma plugin
refuses a file without a valid seal, imports the others into their channels,
and then deletes them. It ignores builds parked under another
suffix. Do not leave a probe build active under the `90wuc24_standby.ipx` name,
since the Aroma plugin would then stop downloading at boot.

Build with `WUC24_DOWNLOAD=1` for the all-channel downloader. It goes
through the whole list once per wake, up to 64 jobs, and stops starting new ones
15 seconds before the hold ends. Files the server reports as unchanged are
skipped, using the dates in `wuc24-seen.bin`. Both plugins share that file
through `standby/shared/seen.c`. Server addresses are never built in. On every wake it looks each
host up over UDP with the network's own DNS servers, which the Aroma plugin
saves to `wuc24-standby-dns.txt` at boot. Without that file it downloads nothing
and writes `wuc24-standby-dns-unavailable.txt`. A lookup that fails after three
tries per server leaves `wuc24-standby-dns-failed.txt` and ends the downloads for
that wake. A separate SD cursor keeps the all-channel test independent of the
single-host probe. It steps over a file
the server refuses. A file that fails for any other reason gets three tries,
then the wake stops and the next one resumes there.

`wuc24-standby-timing.txt` has one line per file, in hexadecimal milliseconds
since boot: the index, the start, the last byte received, then the end of the
SD open, write, close, and flush.

## Wake extension investigation

In the all-channel test, a transfer lost its socket 59.595 seconds after
IOSU boot. This is consistent with Eco teardown. It does not identify the
timer or the component that initiated teardown.

The `WUC24_PROBE_ECO_SETTINGS=1` build tries to copy `eco.xml` from an
existing SLC mount to SD. The file was unavailable through both tested
volume aliases during Eco. A later MCP memory capture build booted normally
and hard-locked during Eco without leaving a capture. That build was retired.

From Aroma, open **wuc24 → Diagnostics → Copy Eco settings to SD** and close
the menu to copy the stock configuration to `sd:/wuc24-eco-settings-original.xml`.
The diagnostic successfully copied the settings file through a temporary
client-local SLC mount. With the System Settings standby interval set to one
hour, the file reported `enable=1`, `max_on_time=3601`, `default_off_time=15`,
and `wd_disable=0`. A fresh export after the two-hour interval test was
byte-for-byte identical to the one-hour export. The XML provides no units,
and the measured socket loss around 60 seconds does not establish which
setting or service ended the wake. The stock MCP setter persists its changes
to SLC, and the current plugin does not invoke it.

The Aroma log dumper can copy the system logs already on SLC to
`sd:/wiiu/crash_logs/` for comparison with the downloader's SD markers.
See the log dumper entry in [THIRD-PARTY.md](../THIRD-PARTY.md).

Build with `WUC24_PROBE_ECO_WINDOW=1` to sample Eco at 10, 55, 59, 61, 65,
and 75 seconds after IOSU boot. The worker saves an SD timestamp before
trying to open and close a fresh TCP socket. It records the socket result
separately. Remove earlier `wuc24-eco-window-*-sd.txt` and `*-tcp.txt`
samples before comparing runs. The probe sends no requests and leaves NAND
and power settings alone.

The first run completed both the SD write and TCP socket check at the
10- and 55-second samples. It left no samples for 59 seconds or later.

## Holding the wake open

The stock Eco daemon counts its users and requests standby when the count
reaches zero. Build with `WUC24_HOLD_SECONDS` set between 90 and 1800 to take
one reference during a timer wake. This works with the window probe and the
downloaders. A separate thread releases the reference when the worker is done
or the limit passes, counted from IOSU boot. It keeps the wake for at least
60 seconds. The count is in RAM and nothing is written to NAND.

**This option is experimental.** On its first hardware run the plugin could
not open the daemon's device and never took a reference, and the console
stayed awake and ignored the power button until it was forced off. That version
tried the device repeatedly from the start of MCP startup. A later run opened
it once at 20 seconds and returned to standby normally. The hold now waits
until 20 seconds before its first attempt. If the console is still awake 30
seconds after the release, or the release fails, it asks MCP for standby
directly. With a 120-second limit, the revised version acquired its reference
at 20.1 seconds, passed the SD and local TCP socket checks through 120
seconds, and returned to standby. The all-channel diagnostic with a 300-second
limit then saved all 31 queued files in one wake, each matching a PC download
byte for byte. It finished 166 seconds after IOSU boot and returned to standby.

When the worker ends, hold builds write `wuc24-standby-finished.txt` with the
finish time and the time the reference was acquired.

The stock settings seen so far put no limit on a wake. If both the release and
the direct standby request fail, the console stays awake until it is powered
off by hand.

With both `WUC24_PROBE_ECO_WINDOW=1` and a hold, samples run to 170 seconds.
Each also writes `wuc24-eco-window-*-hold.txt` with the results of the open
and the last daemon request, and the time the reference was acquired. A zero
time means it was never acquired.

`WUC24_PROBE_EMD_OPEN=1` with `WUC24_PROBE_ECO_WINDOW=1` opens and closes the
Eco daemon's device once, 20 seconds after IOSU boot, without taking a
reference. It writes `wuc24-emd-open-start.txt` before the attempt and
`wuc24-emd-open-result.txt` after it.
