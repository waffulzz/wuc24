// What has already been downloaded, so that only changed files are fetched.
//
// Both plugins read and write sd:/wuc24-seen.bin, and both build this code. For
// each URL it keeps the Last-Modified date the server gave. Sending that back as
// If-Modified-Since gets a short "304 Not Modified" when nothing has changed.
#ifndef WUC24_SEEN_H
#define WUC24_SEEN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WUC24_SEEN_FILE "wuc24-seen.bin"
#define WUC24_SEEN_MAX 64
#define WUC24_DATE_SIZE 30  // "Fri, 11 Dec 2026 16:02:57 GMT" and its terminator

// Both processors are big-endian, so this is written as it is.
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t check;
    struct {
        uint32_t url;
        char date[32];
    } entry[WUC24_SEEN_MAX];
} wuc24_seen;

void wuc24_seen_clear(wuc24_seen *seen);
// Whether `size` bytes read from SD are a complete, undamaged file.
bool wuc24_seen_valid(const wuc24_seen *seen, size_t size);
// The stored date, or NULL if the URL has not been seen.
const char *wuc24_seen_get(const wuc24_seen *seen, const char *url);
// Stores a date. NULL or an empty date forgets the URL.
void wuc24_seen_set(wuc24_seen *seen, const char *url, const char *date);

// Copies the Last-Modified value out of a response header. `date` is left empty
// if there is none, or it is not in the usual form.
void wuc24_last_modified(const char *header, size_t size, char date[WUC24_DATE_SIZE]);

#ifdef __cplusplus
}
#endif

#endif
