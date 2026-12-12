// Copies the running IOSU code for IOS-ACP and IOS-MCP to the SD card so the
// Eco management daemon (/dev/emd) and power path can be disassembled.
// It only issues kernel reads and only writes to SD.
#include <coreinit/filesystem.h>
#include <mocha/mocha.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <whb/log.h>
#include <whb/log_console.h>
#include <whb/proc.h>

#define OUT_DIR "fs:/vol/external01/wuc24-iosu"
#define PAGE 0x1000u

// Segment starts come from stroopwafel's salt-patch-src segment map. Reading
// past a segment's last mapped page hangs the console, so every limit is
// conservative. The code segments stop at the page holding the syscall stubs,
// which follow the entry points (0xE00D8290 and 0x05056718). Limits marked
// `referenced` are lowered to the last page the dumped MCP code points into.
static const struct {
    const char *name;
    uint32_t start, end;
    bool referenced;
} segments[] = {
    {"acp-rodata", 0xE0100000, 0xE0121000, false},
    {"acp-data", 0xE0121000, 0xE0123000, false},
    {"acp-text", 0xE0000000, 0xE00D9000, false},
    {"mcp-text", 0x05000000, 0x05057000, false},
    {"mcp-rodata", 0x05060000, 0x05070000, true},
    {"mcp-data", 0x05070000, 0x05074000, true},
};

// Literal-pool references from MCP code into each page of 0x05060000-0x0507FFFF.
static uint16_t references[32];

static uint32_t page[PAGE / 4];

static bool dump(unsigned index)
{
    char path[96];
    snprintf(path, sizeof(path), OUT_DIR "/%s-%08x.bin", segments[index].name,
             (unsigned)segments[index].start);
    FILE *file = fopen(path, "wb");
    if (!file) {
        WHBLogPrintf("cannot create %s", path);
        return false;
    }

    uint32_t end = segments[index].end;
    if (segments[index].referenced) {
        // One matching word could be an instruction pair. Require several.
        while (end > segments[index].start && references[((end - PAGE) >> 12) & 31] < 3) end -= PAGE;
    }

    bool ok = true;
    uint32_t address = segments[index].start;
    while (ok && address < end && WHBProcIsRunning()) {
        for (uint32_t i = 0; ok && i < PAGE / 4; ++i)
            ok = Mocha_IOSUKernelRead32(address + i * 4, &page[i]) == MOCHA_RESULT_SUCCESS;
        ok = ok && fwrite(page, 1, PAGE, file) == PAGE;
        if (ok && segments[index].start == 0x05000000) {
            for (uint32_t i = 0; i < PAGE / 4; ++i)
                if (page[i] >> 17 == 0x05060000 >> 17 && page[i] >= 0x05060000)
                    ++references[(page[i] >> 12) & 31];
        }
        address += PAGE;
        if ((address & 0xFFFF) == 0) {
            WHBLogPrintf("%s %08x", segments[index].name, (unsigned)address);
            WHBLogConsoleDraw();
        }
    }
    ok = ok && address == end;
    ok = fclose(file) == 0 && ok;
    WHBLogPrintf("%s: %s", segments[index].name, ok ? "done" : "FAILED");
    WHBLogConsoleDraw();
    return ok;
}

int main(void)
{
    WHBProcInit();
    WHBLogConsoleInit();
    WHBLogPrint("wuc24 IOSU dump: reads IOSU code, writes to SD only");
    WHBLogConsoleDraw();

    bool ok = false;
    if (Mocha_InitLibrary() == MOCHA_RESULT_SUCCESS) {
        mkdir(OUT_DIR, 0777);
        ok = true;
        for (unsigned i = 0; ok && i < sizeof(segments) / sizeof(segments[0]); ++i) ok = dump(i);
        Mocha_DeInitLibrary();
    } else {
        WHBLogPrint("Mocha is unavailable");
    }
    WHBLogPrint(ok ? "ALL DONE. Press HOME to exit." : "Stopped early. Press HOME to exit.");

    while (WHBProcIsRunning()) WHBLogConsoleDraw();
    WHBLogConsoleFree();
    WHBProcShutdown();
    return 0;
}
