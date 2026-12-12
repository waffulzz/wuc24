#include "seen.h"

#include <string.h>

#define SEEN_MAGIC 0x5755434eu  // "WUCN"
#define SEEN_VERSION 1u

static uint32_t hash(const void *data, size_t size)
{
    const uint8_t *bytes = data;
    uint32_t value = 2166136261u;
    for (size_t i = 0; i < size; ++i) value = (value ^ bytes[i]) * 16777619u;
    return value;
}

static uint32_t checksum(const wuc24_seen *seen)
{
    return hash(seen->entry, sizeof(seen->entry)) ^ seen->count;
}

void wuc24_seen_clear(wuc24_seen *seen)
{
    memset(seen, 0, sizeof(*seen));
    seen->magic = SEEN_MAGIC;
    seen->version = SEEN_VERSION;
    seen->check = checksum(seen);
}

// The date goes into a request header, so it must not be able to add lines.
static bool date_ok(const char *date)
{
    size_t size = 0;
    for (; size < WUC24_DATE_SIZE && date[size]; ++size)
        if (date[size] < ' ' || date[size] > '~') return false;
    return size == WUC24_DATE_SIZE - 1 && !memcmp(date + size - 4, " GMT", 4);
}

bool wuc24_seen_valid(const wuc24_seen *seen, size_t size)
{
    if (size != sizeof(*seen) || seen->magic != SEEN_MAGIC || seen->version != SEEN_VERSION ||
        seen->count > WUC24_SEEN_MAX || seen->check != checksum(seen)) return false;
    for (uint32_t i = 0; i < seen->count; ++i)
        if (!date_ok(seen->entry[i].date)) return false;
    return true;
}

static uint32_t find(const wuc24_seen *seen, const char *url)
{
    const uint32_t key = hash(url, strlen(url));
    uint32_t i = 0;
    while (i < seen->count && seen->entry[i].url != key) ++i;
    return i;
}

const char *wuc24_seen_get(const wuc24_seen *seen, const char *url)
{
    const uint32_t i = find(seen, url);
    return i < seen->count ? seen->entry[i].date : NULL;
}

void wuc24_seen_set(wuc24_seen *seen, const char *url, const char *date)
{
    uint32_t i = find(seen, url);
    if (!date || !date_ok(date)) {
        if (i == seen->count) return;
        seen->entry[i] = seen->entry[--seen->count];
        memset(&seen->entry[seen->count], 0, sizeof(seen->entry[0]));
    } else {
        if (i == WUC24_SEEN_MAX) i = 0;  // full, so one URL is fetched again
        if (i == seen->count) ++seen->count;
        seen->entry[i].url = hash(url, strlen(url));
        memcpy(seen->entry[i].date, date, WUC24_DATE_SIZE);
    }
    seen->check = checksum(seen);
}

void wuc24_last_modified(const char *header, size_t size, char date[WUC24_DATE_SIZE])
{
    static const char name[] = "\r\nlast-modified:";
    const size_t length = sizeof(name) - 1;
    date[0] = '\0';
    for (size_t at = 0; at + length <= size; ++at) {
        size_t i = 0;
        for (; i < length; ++i) {
            char ch = header[at + i];
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            if (ch != name[i]) break;
        }
        if (i < length) continue;
        at += length;
        while (at < size && header[at] == ' ') ++at;
        if (size - at < WUC24_DATE_SIZE || header[at + WUC24_DATE_SIZE - 1] != '\r') return;
        memcpy(date, header + at, WUC24_DATE_SIZE - 1);
        date[WUC24_DATE_SIZE - 1] = '\0';
        if (!date_ok(date)) date[0] = '\0';
        return;
    }
}
