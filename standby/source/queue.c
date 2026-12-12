#include "queue.h"

#include <stdbool.h>
#include <string.h>

static int hex_value(unsigned char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

static bool decode_url(const char *field, const char *end, char *out, size_t capacity)
{
    size_t size = 0;
    while (field < end) {
        unsigned char byte = *field++;
        if (byte == '%') {
            if (end - field < 2) return false;
            int high = hex_value((unsigned char)field[0]);
            int low = hex_value((unsigned char)field[1]);
            if (high < 0 || low < 0) return false;
            byte = (unsigned char)(high * 16 + low);
            field += 2;
        }
        if (byte <= ' ' || byte > '~' || size + 1 >= capacity) return false;
        out[size++] = (char)byte;
    }
    if (!size) return false;
    out[size] = '\0';
    return true;
}

static bool matches_host(const char *url, const char *host)
{
    if (strncmp(url, "http://", 7) || strchr(url, '#')) return false;
    url += 7;
    const char *path = strchr(url, '/');
    if (!path || path == url) return false;
    if (*host && (size_t)(path - url) != strlen(host)) return false;
    for (; url < path; ++url) {
        char ch = *url;
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
              ch == '.' || ch == '-')) return false;
        if (*host && ch != *host++) return false;
    }
    return true;
}

int wuc24_queue_select(const char *queue, size_t size, const char *host, size_t index,
                       size_t *matches, char *url, size_t url_capacity)
{
    static const char version[] = "WUC24-STANDBY-1\n";
    if (size < sizeof(version) - 1 || memcmp(queue, version, sizeof(version) - 1)) return -1;
    const char *line = queue + sizeof(version) - 1;
    const char *end = queue + size;
    size_t rows = 0;
    size_t matching = 0;
    bool selected = false;
    while (line < end) {
        const char *newline = memchr(line, '\n', end - line);
        if (!newline) return -1;
        if (newline - line >= 4 && !memcmp(line, "END\t", 4)) {
            unsigned count = 0;
            const char *digit = line + 4;
            if (digit == newline || newline + 1 != end) return -1;
            for (; digit < newline; ++digit) {
                if (*digit < '0' || *digit > '9' || count > 10000) return -1;
                count = count * 10 + (unsigned)(*digit - '0');
            }
            if (count != rows) return -1;
            *matches = matching;
            return selected;
        }

        const char *field = line;
        for (unsigned column = 0; column < 3; ++column) {
            const char *tab = memchr(field, '\t', newline - field);
            if (!tab || tab == field) return -1;
            field = tab + 1;
        }
        if (memchr(field, '\t', newline - field)) return -1;
        char candidate[512];
        if (decode_url(field, newline, candidate, sizeof(candidate)) && matches_host(candidate, host)) {
            if (matching == index) {
                size_t length = strlen(candidate);
                if (length >= url_capacity) return -1;
                memcpy(url, candidate, length + 1);
                selected = true;
            }
            ++matching;
        }

        ++rows;
        line = newline + 1;
    }
    return -1;
}
