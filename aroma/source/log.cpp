#include "log.h"

#include <cstdarg>
#include <cstdio>

#include <coreinit/debug.h>
#include <whb/sdcard.h>

namespace {
char g_sdMountPath[256] = {};
char g_logPath[512]     = {};
}  // namespace

const char *GetSdMountPath() {
    return g_sdMountPath[0] ? g_sdMountPath : nullptr;
}

void LogInit(bool new_session) {
    if (!WHBMountSdCard()) {
        OSReport("[wuc24] WHBMountSdCard failed -- SD logfile unavailable\n");
        return;
    }

    char *mount = WHBGetSdCardMountPath();
    std::snprintf(g_sdMountPath, sizeof(g_sdMountPath), "%s", mount);
    std::snprintf(g_logPath, sizeof(g_logPath), "%s/wuc24.log", mount);

    if (!new_session) return;

    // Each application start begins a fresh log. Keep the last ten as wuc24.log.1
    // (newest) to .10, so a freeze or a black screen that forces a restart still
    // leaves the log of the session it happened in. A boot alone uses two: the
    // Menu restarts once early on. An empty log is not kept.
    long size = 0;
    if (FILE *old = std::fopen(g_logPath, "rb")) {
        if (std::fseek(old, 0, SEEK_END) == 0) size = std::ftell(old);
        std::fclose(old);
    }
    for (int i = 10; size > 0 && i > 0; --i) {
        char from[520], to[520];
        if (i == 1) {
            std::snprintf(from, sizeof(from), "%s", g_logPath);
        } else {
            std::snprintf(from, sizeof(from), "%s.%d", g_logPath, i - 1);
        }
        std::snprintf(to, sizeof(to), "%s.%d", g_logPath, i);
        std::remove(to);
        std::rename(from, to);
    }
    FILE *f = std::fopen(g_logPath, "w");
    if (f) {
        std::fclose(f);
        OSReport("[wuc24] logging to %s\n", g_logPath);
    } else {
        OSReport("[wuc24] failed to open %s for writing\n", g_logPath);
        g_logPath[0] = '\0';
    }
}

void LogDeinit() {
    WHBUnmountSdCard();
}

void LogPrintf(const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    OSReport("%s\n", buf);

    if (g_logPath[0] == '\0') return;

    // Open-append-close per line: costs a little SD latency but guarantees
    // nothing is lost if the plugin crashes mid-run.
    FILE *f = std::fopen(g_logPath, "a");
    if (f) {
        std::fprintf(f, "%s\n", buf);
        std::fclose(f);
    }
}
