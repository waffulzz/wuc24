// The packet handling follows aroma/source/dns.cpp, without its C++ containers.
#include "dns.h"

#include <string.h>

unsigned wuc24_dns_servers(const char *text, size_t size, uint32_t servers[2])
{
    static const char header[] = "WUC24-DNS-1\n";
    static const char footer[] = "END\n";
    const size_t start = sizeof(header) - 1;
    if (size != start + 18 + sizeof(footer) - 1 || memcmp(text, header, start) ||
        memcmp(text + start + 18, footer, sizeof(footer) - 1)) return 0;

    unsigned count = 0;
    for (unsigned line = 0; line < 2; ++line) {
        const char *field = text + start + line * 9;
        uint32_t address = 0;
        for (unsigned i = 0; i < 8; ++i) {
            const char ch = field[i];
            if (ch >= '0' && ch <= '9') address = address << 4 | (uint32_t)(ch - '0');
            else if (ch >= 'a' && ch <= 'f') address = address << 4 | (uint32_t)(ch - 'a' + 10);
            else return 0;
        }
        if (field[8] != '\n') return 0;
        if (address) servers[count++] = address;
    }
    return count;
}

size_t wuc24_dns_query(const char *host, uint16_t id, uint8_t out[WUC24_DNS_PACKET])
{
    const size_t length = strlen(host);
    if (!length || length > 253) return 0;

    memset(out, 0, 12);
    out[0] = (uint8_t)(id >> 8);
    out[1] = (uint8_t)id;
    out[2] = 1;  // recursion desired
    out[5] = 1;  // one question

    // Each label is preceded by its length.
    size_t label = 12;
    size_t at = 13;
    for (const char *p = host;; ++p) {
        if (*p && *p != '.') {
            out[at++] = (uint8_t)*p;
            continue;
        }
        const size_t size = at - label - 1;
        if (!size || size > 63) return 0;
        out[label] = (uint8_t)size;
        label = at++;
        if (!*p) break;
    }
    out[label] = 0;
    static const uint8_t question[4] = {0, 1, 0, 1};  // A, IN
    memcpy(out + at, question, sizeof(question));
    return at + sizeof(question);
}

// Returns the offset after a name, or 0 if it runs off the end.
static size_t skip_name(const uint8_t *reply, size_t size, size_t at)
{
    while (at < size) {
        const uint8_t length = reply[at];
        if (!length) return at + 1;
        if ((length & 0xc0) == 0xc0) return at + 2 <= size ? at + 2 : 0;
        if (length & 0xc0) return 0;
        at += 1u + length;
    }
    return 0;
}

uint32_t wuc24_dns_answer(const uint8_t *reply, size_t size, uint16_t id)
{
    if (size < 12 || (reply[0] << 8 | reply[1]) != id) return 0;
    if (!(reply[2] & 0x80) || (reply[3] & 0x0f)) return 0;  // not a reply, or an error

    const unsigned questions = (unsigned)(reply[4] << 8 | reply[5]);
    const unsigned answers = (unsigned)(reply[6] << 8 | reply[7]);
    size_t at = 12;
    for (unsigned i = 0; i < questions; ++i) {
        at = skip_name(reply, size, at);
        if (!at || size - at < 4) return 0;
        at += 4;
    }
    for (unsigned i = 0; i < answers; ++i) {
        at = skip_name(reply, size, at);
        if (!at || size - at < 10) return 0;
        const unsigned type = (unsigned)(reply[at] << 8 | reply[at + 1]);
        const size_t length = (size_t)(reply[at + 8] << 8 | reply[at + 9]);
        at += 10;
        if (size - at < length) return 0;
        // Names that are aliases list the alias first, so keep looking.
        if (type == 1 && length == 4)
            return (uint32_t)reply[at] << 24 | (uint32_t)reply[at + 1] << 16 |
                   (uint32_t)reply[at + 2] << 8 | reply[at + 3];
        at += length;
    }
    return 0;
}
