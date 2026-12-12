# wuc24 (WiiUConnect24)
WiiConnect24 client for the vWii, in Wii U mode.

WiiLink still serves WiiConnect24 content to vWii consoles, but collecting it normally requires using a tool every time you boot vWii or waiting on the menu for hours. wuc24 automatically downloads the content from your NWC24 download list to SD card, copies it to NAND & fetches/sends your mailboxes. 

## Requirements
- a Wii U running Aroma
- WiiLink already installed on the vWii
- NotificationModule installed in aroma (should be included by default)

## Installing
Drop `wuc24.wps` in `sd:/wiiu/environments/aroma/plugins`

## Settings
Reachable from aroma Plugin config
- Standby plugin: shows whether the standby plugin is installed and whether files are waiting
- Download updates at boot: on by default - automatically runs the wc24 download at console boot, once the Wii U Menu is ready to use. With the standby plugin installed this becomes "Import standby downloads at boot"
- Include mail: send and recieve your Wii Mail during the boot run. Mail that the download list fetches for channels, such as Check Mii Out Channel contests and announcements, is delivered either way, once per new version.
- On-screen notifications: toasts for progress and results
- Channels: toggles for every individual channel
- Diagnostics: manual and debugging tools
  - Download everything now: starts a live download immediately, including files that have not changed
  - Restore from SD backups: puts back the last backup of every wc24 content container
  - Restore inbox from SD backup: puts back the vWii inbox as it was before mail was last delivered
  - Rebuild standby download list: rewrites that list on the SD card, and makes the next standby download every file again
  - The rest only read from the console, for debugging

## Standby downloads (experimental)
With the [standby plugin](standby/README.md) on the SD card as `wiiu/ios_plugins/90wuc24_standby.ipx`, channels are downloaded while the console sleeps. wuc24 detects it and only imports the finished files at boot, so channels are no longer downloaded while you use the console. Mail still uses the network.

- The list of what to download is made on the first boot with both plugins, so the first import comes after the next standby wake.
- Only files that changed since the last download are fetched, both in standby and at boot. The dates are kept in `wuc24-seen.bin` on the SD card.
- Only files that were saved in full are imported. Imported files are deleted from the SD card.
- If standby has nothing new, the channels are left as they are. Use **Diagnostics → Download everything now** to update them anyway.
- The import writes to vWii NAND with the same backup, journal and verification as a live download. The standby plugin itself only writes to the SD card.
- Only a copy on the SD card is detected, not one installed on SLC.

## Brick Risk
wuc24 only writes to your vWii NAND, never the Wii U storage. The risk is a bricked vWii, which can be restored via homebrew tools from a backup or straight from ninty's download servers.

The Check Mii Out channel setting also controls the dynamic contest banner.
wuc24 builds the banner from the contest details and thumbnail, then updates
`storage.bin` inside the channel's `wc24scr.vff` on vWii NAND. The same flow
works for live downloads and standby imports. It backs up the container to
SD, journals the write, and verifies the result. **Restore from SD backups**
can restore that container.

## What doesn't work
- Mario Kart Wii Competitions: not implemented, may implement in future release
- Wii Shop: discontinued

## Source layout

The Aroma plugin lives in `aroma/source/` and builds with the root Makefile.
The experimental IOSU plugin has its own [standby build and hardware test](standby/README.md).

## Credit
**This project was written primarily with AI. All third party references used are documented in `THIRD-PARTY.md` and licenses are included in `licenses/`**
