// mailmsg.cpp — building the stored form of a WC24 message.
//
// Kept free of NAND and VFF dependencies so it can be exercised on a host
// against the field offsets a real console produced (tools/mail_test.cpp).
#include "mail.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace mail {

namespace {

// Appends `text` to `out` and reports where it landed.
void Append(std::string &out, const std::string &text, uint32_t *offset = nullptr,
            uint32_t *length = nullptr) {
    if (offset) *offset = static_cast<uint32_t>(out.size());
    out += text;
    if (length) *length = static_cast<uint32_t>(text.size());
}

// Minimal base64, for X-Wii-AltName (a UTF-16BE display name).
std::string Base64(const std::string &in) {
    static const char *kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t      i = 0;
    while (i + 2 < in.size()) {
        const uint32_t v = (static_cast<uint8_t>(in[i]) << 16) |
                           (static_cast<uint8_t>(in[i + 1]) << 8) |
                           static_cast<uint8_t>(in[i + 2]);
        out += kTable[(v >> 18) & 63];
        out += kTable[(v >> 12) & 63];
        out += kTable[(v >> 6) & 63];
        out += kTable[v & 63];
        i += 3;
    }
    if (i < in.size()) {
        uint32_t v = static_cast<uint8_t>(in[i]) << 16;
        if (i + 1 < in.size()) v |= static_cast<uint8_t>(in[i + 1]) << 8;
        out += kTable[(v >> 18) & 63];
        out += kTable[(v >> 12) & 63];
        out += (i + 1 < in.size()) ? kTable[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

}  // namespace

// Renders "minutes since 1900" -- the unit the index entry stores -- as the
// RFC822 date the message board shows. Plain civil-calendar arithmetic, since
// there is no timezone handling to get wrong: everything is UTC.
std::string FormatDate(uint32_t minutes_since_1900) {
    static const char *kMonth[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

    uint32_t days    = minutes_since_1900 / (24 * 60);
    uint32_t minutes = minutes_since_1900 % (24 * 60);

    int year = 1900;
    for (;;) {
        const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
        const uint32_t in_year = leap ? 366 : 365;
        if (days < in_year) break;
        days -= in_year;
        year++;
    }

    const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    int month_days[12] = {31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int month = 0;
    while (month < 12 && days >= static_cast<uint32_t>(month_days[month])) {
        days -= month_days[month];
        month++;
    }

    char buf[64];
    std::snprintf(buf, sizeof(buf), "%02u %s %d %02u:%02u:00 -0000", days + 1, kMonth[month],
                  year, minutes / 60, minutes % 60);
    return buf;
}

namespace {

// ASCII to UTF-16BE, which is how the Wii carries display names.
std::string ToUtf16Be(const std::string &in) {
    std::string out;
    out.reserve(in.size() * 2);
    for (char c : in) {
        out += '\0';
        out += c;
    }
    return out;
}

}  // namespace

namespace {

// Span of a header's value, from just after "Name: " to the end of the line.
bool FindHeaderValue(const std::string &text, size_t search_from, size_t search_to,
                     const char *name, uint32_t *offset, uint32_t *length) {
    const std::string needle = std::string(name) + ": ";
    size_t at = text.find(needle, search_from);
    if (at == std::string::npos || at >= search_to) return false;

    // Must start a line, or "To: " would match inside "Reply-To: ".
    if (at != 0 && text.compare(at - 2, 2, "\r\n") != 0) {
        at = text.find("\r\n" + needle, search_from);
        if (at == std::string::npos || at >= search_to) return false;
        at += 2;
    }

    const size_t value = at + needle.size();
    size_t       eol   = text.find("\r\n", value);
    if (eol == std::string::npos) eol = text.size();

    *offset = static_cast<uint32_t>(value);
    *length = static_cast<uint32_t>(eol - value);
    return true;
}

}  // namespace

bool SplitBundle(const std::string &text, std::string &preamble,
                 std::vector<std::string> &messages) {
    preamble.clear();
    messages.clear();

    const size_t first_eol = text.find("\r\n");
    if (first_eol == std::string::npos || first_eol <= 2 || text.compare(0, 2, "--") != 0) {
        return false;
    }
    const std::string delim = text.substr(0, first_eol);

    std::vector<std::string> parts;
    size_t                   pos = 0;
    while (pos < text.size()) {
        const size_t start = text.find(delim, pos);
        if (start == std::string::npos) break;
        const size_t after = start + delim.size();
        if (text.compare(after, 2, "--") == 0) break;  // closing delimiter

        const size_t next = text.find(delim, after);
        const size_t end  = (next == std::string::npos) ? text.size() : next;
        parts.push_back(text.substr(after, end - after));
        pos = end;
    }
    if (parts.empty()) return false;
    preamble = parts[0];

    for (size_t i = 1; i < parts.size(); i++) {
        const size_t blank = parts[i].find("\r\n\r\n");
        if (blank == std::string::npos) continue;

        std::string message = parts[i].substr(blank + 4);
        // Trim the CRLF that belongs to the following delimiter.
        while (message.size() > 2 && message.compare(message.size() - 2, 2, "\r\n") == 0 &&
               message[message.size() - 3] == '\n') {
            message.resize(message.size() - 2);
        }
        if (!message.empty()) messages.push_back(std::move(message));
    }
    return true;
}

bool AnalyseMessage(const std::string &text, FieldSpans &spans) {
    spans = FieldSpans{};

    // The outer headers end at the first blank line; the MIME body starts
    // there, which is what the entry's header_length points at.
    const size_t header_end = text.find("\r\n\r\n");
    if (header_end == std::string::npos) return false;
    const size_t mime_start = header_end + 4;
    spans.mime_offset       = static_cast<uint32_t>(mime_start);

    FindHeaderValue(text, 0, mime_start, "From", &spans.from_offset, &spans.from_length);
    FindHeaderValue(text, 0, mime_start, "To", &spans.to_offset, &spans.to_length);
    FindHeaderValue(text, 0, mime_start, "Subject", &spans.subject_offset, &spans.subject_length);

    // Pull the boundary out of the outer Content-Type.
    std::string boundary;
    const size_t b = text.find("boundary=", 0);
    if (b != std::string::npos && b < mime_start) {
        size_t start = b + 9;
        char   term  = '\r';
        if (start < text.size() && text[start] == '"') {
            term = '"';
            start++;
        }
        size_t end = text.find(term, start);
        if (end == std::string::npos) end = text.size();
        boundary = text.substr(start, end - start);
    }
    if (boundary.empty()) {
        // Not multipart: the body is simply everything after the headers.
        spans.body_offset = static_cast<uint32_t>(mime_start);
        spans.body_length = static_cast<uint32_t>(text.size() - mime_start);
        return true;
    }

    // Prefer the part marked as the message-board body; fall back to the first.
    const std::string delim = "--" + boundary;
    size_t part = text.find("Content-Description: wiimail", mime_start);
    if (part != std::string::npos) {
        part = text.rfind(delim, part);
    } else {
        part = text.find(delim, mime_start);
    }
    if (part == std::string::npos) return false;

    const size_t part_headers_end = text.find("\r\n\r\n", part);
    if (part_headers_end == std::string::npos) return false;

    // charset within this part's Content-Type, value only.
    const size_t cs = text.find("charset=", part);
    if (cs != std::string::npos && cs < part_headers_end) {
        const size_t start = cs + 8;
        size_t       end   = start;
        while (end < text.size() && text[end] != '\r' && text[end] != ';' && text[end] != ' ') {
            end++;
        }
        spans.charset_offset = static_cast<uint32_t>(start);
        spans.charset_length = static_cast<uint32_t>(end - start);
    }

    spans.body_offset = static_cast<uint32_t>(part_headers_end + 4);

    // The body runs right up to where the next boundary begins -- the blank
    // lines and the final CRLF before it are counted in. A real entry measures
    // a 38-character line as 46 bytes for exactly this reason.
    size_t next = text.find(delim, spans.body_offset);
    if (next == std::string::npos) next = text.size();
    spans.body_length = static_cast<uint32_t>(next - spans.body_offset);
    return true;
}

std::string BuildMessage(const Message &msg, uint32_t id, uint64_t friend_code,
                         uint32_t minutes_since_1900, FieldSpans &spans) {
    (void)id;
    (void)friend_code;
    (void)minutes_since_1900;

    std::string out;
    spans = FieldSpans{};

    // Modelled byte-for-byte on a message the console actually received and
    // accepted. Three things about that were not guessable:
    //
    //   * there is NO Date: header -- the entry's minutes_since_1900 is 0 too
    //   * the body is not a flat text/plain part; it is multipart/mixed
    //   * the text part carries "Content-Description: wiimail", which is what
    //     marks it as the message-board body
    //
    // A boundary only has to be unique within the message.
    char boundary[64];
    std::snprintf(boundary, sizeof(boundary), "wuc24%08X/%u", minutes_since_1900, id);

    Append(out, "From: ");
    Append(out, msg.from, &spans.from_offset, &spans.from_length);
    Append(out, "\r\n");

    Append(out, "To: ");
    Append(out, msg.to, &spans.to_offset, &spans.to_length);
    Append(out, "\r\n");

    Append(out, "Subject: ");
    Append(out, msg.subject, &spans.subject_offset, &spans.subject_length);
    Append(out, "\r\n");

    Append(out, "MIME-Version: 1.0\r\n");

    if (!msg.alt_name.empty()) {
        Append(out, "X-Wii-AltName: " + Base64(ToUtf16Be(msg.alt_name)) + "\r\n");
    }

    Append(out, std::string("Content-Type: multipart/mixed; boundary=\"") + boundary + "\"\r\n");
    Append(out, "\r\n");

    // header_len points at the first boundary line, i.e. where the outer
    // headers stop and the MIME body starts.
    spans.mime_offset = static_cast<uint32_t>(out.size());
    Append(out, std::string("--") + boundary + "\r\n");

    // The charset span is the value alone -- no trailing CR, unlike the
    // outbound form -- and there is no Content-Transfer-Encoding at all.
    Append(out, "Content-Type: text/plain; charset=");
    Append(out, "utf-8", &spans.charset_offset, &spans.charset_length);
    Append(out, "\r\n");
    Append(out, "Content-Description: wiimail\r\n");
    Append(out, "\r\n");

    // The body span runs from here to just before the closing boundary, so it
    // takes in the blank lines that follow the text.
    spans.body_offset = static_cast<uint32_t>(out.size());

    std::string text = msg.body;
    // Normalise to CRLF, which is what the console is given.
    std::string normalised;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r')) normalised += '\r';
        normalised += text[i];
    }
    if (normalised.size() < 2 || normalised.compare(normalised.size() - 2, 2, "\r\n") != 0) {
        normalised += "\r\n";
    }
    normalised += "\r\n\r\n\r\n";

    Append(out, normalised);
    spans.body_length = static_cast<uint32_t>(out.size()) - spans.body_offset;

    Append(out, std::string("--") + boundary + "--");
    return out;
}


// ---------------------------------------------------------------------------
// The receive index entry, worked out the way the console's WiiConnect24
// service does. The rules follow Dolphin pull request #12385, which
// reimplements receiving mail (see THIRD-PARTY.md). On a plain multipart
// message they give the flag value of an entry captured off a console.
// ---------------------------------------------------------------------------
namespace {

bool EqualsIgnoringCase(const std::string &a, size_t at, const char *b, size_t size) {
    if (at + size > a.size()) return false;
    for (size_t i = 0; i < size; i++) {
        char x = a[at + i], y = b[i];
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return false;
    }
    return true;
}

// One header in [begin, end): where its value starts and how long it is, with
// the spaces after the colon skipped. Names are matched without regard to case,
// as the console does. Continuation lines are not part of the value.
bool FindHeader(const std::string &text, size_t begin, size_t end, const char *name,
                size_t *value, size_t *size) {
    const size_t name_size = std::strlen(name);
    for (size_t line = begin; line < end;) {
        size_t eol = text.find("\r\n", line);
        if (eol == std::string::npos || eol > end) eol = end;
        if (EqualsIgnoringCase(text, line, name, name_size) && line + name_size < eol &&
            text[line + name_size] == ':') {
            size_t start = line + name_size + 1;
            while (start < eol && (text[start] == ' ' || text[start] == '\t')) start++;
            *value = start;
            *size  = eol - start;
            return true;
        }
        line = eol + 2;
    }
    return false;
}

std::string HeaderValue(const std::string &text, size_t begin, size_t end, const char *name) {
    size_t value = 0, size = 0;
    return FindHeader(text, begin, end, name, &value, &size) ? text.substr(value, size) : "";
}

bool ParseHex(const std::string &text, uint32_t *out) {
    if (text.empty() || text.size() > 8) return false;
    uint32_t value = 0;
    for (const char c : text) {
        value <<= 4;
        if (c >= '0' && c <= '9') value |= c - '0';
        else if (c >= 'a' && c <= 'f') value |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') value |= c - 'A' + 10;
        else return false;
    }
    *out = value;
    return true;
}

// The decoded size of base64 text, as the console estimates it.
uint32_t Base64Size(const std::string &text, size_t begin, size_t end) {
    size_t letters = 0, padding = 0;
    for (size_t i = begin; i < end; i++) {
        if (text[i] == '\r' || text[i] == '\n') continue;
        letters++;
        if (text[i] == '=') padding++;
    }
    return static_cast<uint32_t>(((letters - padding) * 3) / 4);
}

// The content types the console knows, and the numbers it stores for them.
uint32_t ContentTypeCode(std::string type) {
    for (auto &c : type) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    }
    static const struct {
        const char *name;
        uint32_t    code;
    } kTypes[] = {
        {"text/plain", 0x10000},
        {"text/html", 0x10001},
        {"image/jpeg", 0x20000},
        {"image/x-wii-picture", 0x20001},
        {"application/octet-stream", 0x30000},
        {"application/x-wii-msgboard", 0x30001},
        {"application/x-wii-minidata", 0x30002},
        {"multipart/mixed", 0xF0000},
        {"multipart/alternative", 0xF0001},
        {"multipart/related", 0xF0002},
    };
    for (const auto &t : kTypes) {
        if (type == t.name) return t.code;
    }
    return 0;
}

bool IsMultipartType(uint32_t code) {
    return (code & 0xF0000) == 0xF0000;
}

// The parts of a Content-Type value: the type, and a parameter if asked for.
std::string TypeOf(const std::string &value) {
    std::string type = value.substr(0, value.find(';'));
    while (!type.empty() && (type.back() == ' ' || type.back() == '\t')) type.pop_back();
    return type;
}

// Where the value of a parameter such as charset starts in `text`, and its size.
bool FindParameter(const std::string &text, size_t begin, size_t end, const char *name,
                   size_t *value, size_t *size) {
    const std::string key = std::string(name) + "=";
    for (size_t at = begin; at + key.size() <= end; at++) {
        if (!EqualsIgnoringCase(text, at, key.c_str(), key.size())) continue;
        size_t start = at + key.size();
        if (start < end && text[start] == '"') {
            const size_t close = text.find('"', start + 1);
            if (close == std::string::npos || close > end) return false;
            *value = start + 1;
            *size  = close - start - 1;
            return true;
        }
        size_t stop = start;
        while (stop < end && text[stop] != ';' && text[stop] != '\r' && text[stop] != ' ') stop++;
        *value = start;
        *size  = stop - start;
        return true;
    }
    return false;
}

// The extent of a header including its continuation lines.
size_t HeaderEnd(const std::string &text, size_t value, size_t limit) {
    size_t eol = text.find("\r\n", value);
    while (eol != std::string::npos && eol + 2 < limit &&
           (text[eol + 2] == ' ' || text[eol + 2] == '\t')) {
        eol = text.find("\r\n", eol + 2);
    }
    return eol == std::string::npos || eol > limit ? limit : eol;
}

struct Part {
    size_t headers = 0;  // where its headers start
    size_t body    = 0;  // where its body starts
    size_t end     = 0;  // where the CRLF before the next delimiter starts
};

// The parts of a multipart body between `begin` and `end`.
std::vector<Part> SplitParts(const std::string &text, size_t begin, size_t end,
                             const std::string &boundary) {
    std::vector<Part> parts;
    const std::string delim = "--" + boundary;
    size_t            at    = text.find(delim, begin);
    while (at != std::string::npos && at < end) {
        const size_t after = at + delim.size();
        if (text.compare(after, 2, "--") == 0) break;
        const size_t next = text.find("\r\n" + delim, after);
        if (next == std::string::npos || next > end) break;
        Part part;
        part.headers     = after + 2;
        const size_t gap = text.find("\r\n\r\n", part.headers);
        if (gap == std::string::npos || gap > next) {
            part.body = part.headers;  // no headers at all
        } else {
            part.body = gap + 4;
        }
        part.end = next;
        parts.push_back(part);
        at = next + 2;
    }
    return parts;
}

bool DecodeAttachment(std::string_view text, size_t limit, std::vector<uint8_t> &out) {
    constexpr std::string_view alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint32_t value = 0;
    unsigned count = 0, padding = 0;
    bool finished = false;
    for (char c : text) {
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        if (finished) return false;
        if (c == '=') {
            if (count < 2) return false;
            ++padding;
            value <<= 6;
        } else {
            const auto digit = alphabet.find(c);
            if (digit == std::string_view::npos || padding) return false;
            value = (value << 6) | static_cast<uint32_t>(digit);
        }
        if (++count != 4) continue;
        if (out.size() + 3 - padding > limit) return false;
        for (unsigned i = 0; i < 3 - padding; ++i) {
            out.push_back(static_cast<uint8_t>(value >> (16 - 8 * i)));
        }
        finished = padding != 0;
        count = 0;
        value = 0;
    }
    return count == 0 && !out.empty();
}

uint32_t BannerCrc(const std::vector<uint8_t> &bytes) {
    uint32_t crc = 0xffffffff;
    for (uint8_t byte : bytes) {
        crc ^= byte;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
    }
    return ~crc;
}

bool NumberedFilename(std::string_view name, std::string_view prefix, std::string_view suffix) {
    return name.size() > prefix.size() + suffix.size() &&
           name.starts_with(prefix) && name.ends_with(suffix) &&
           name.find_first_not_of("0123456789", prefix.size()) == name.size() - suffix.size();
}

}  // namespace

bool BuildContestBanner(const std::vector<uint8_t> &bundle, std::vector<uint8_t> &storage) {
    constexpr size_t kDetailsOffset = 0x20;
    constexpr size_t kImageOffset = 0x220;
    constexpr size_t kDetailsSize = 0xA8;
    constexpr size_t kImageSize = 0x4800;

    std::string preamble;
    std::vector<std::string> messages;
    if (!SplitBundle(std::string(bundle.begin(), bundle.end()), preamble, messages)) return false;

    for (const auto &message : messages) {
        const size_t gap = message.find("\r\n\r\n");
        if (gap == std::string::npos ||
            HeaderValue(message, 0, gap + 2, "X-Wii-AppId") != "3-48415041-3031" ||
            HeaderValue(message, 0, gap + 2, "X-Wii-Cmd") != "00080001") continue;

        size_t type = 0, type_size = 0, boundary = 0, boundary_size = 0;
        if (!FindHeader(message, 0, gap + 2, "Content-Type", &type, &type_size) ||
            !FindParameter(message, type, HeaderEnd(message, type, gap + 2), "boundary",
                           &boundary, &boundary_size) || boundary_size == 0) return false;

        std::vector<uint8_t> details, thumbnail;
        for (const auto &part : SplitParts(message, gap + 4, message.size(),
                                          message.substr(boundary, boundary_size))) {
            const size_t end = part.body - 2;
            size_t disposition = 0, disposition_size = 0, name = 0, name_size = 0;
            if (!FindHeader(message, part.headers, end, "Content-Disposition",
                            &disposition, &disposition_size) ||
                !FindParameter(message, disposition, HeaderEnd(message, disposition, end),
                               "filename", &name, &name_size)) continue;

            const auto filename = std::string_view(message).substr(name, name_size);
            const bool is_detail = NumberedFilename(filename, "con_detail", ".bin");
            const bool is_thumbnail = NumberedFilename(filename, "thumbnail_", ".tpl");
            if (!is_detail && !is_thumbnail) continue;
            auto &bytes = is_detail ? details : thumbnail;
            const size_t limit = is_detail ? kDetailsSize : kImageSize;
            if (!bytes.empty() ||
                HeaderValue(message, part.headers, end, "Content-Transfer-Encoding") != "base64" ||
                !DecodeAttachment(std::string_view(message).substr(part.body, part.end - part.body),
                                  limit, bytes)) return false;
        }
        if (details.size() != kDetailsSize || std::memcmp(details.data(), "CD\0\0", 4) != 0 ||
            std::memcmp(details.data() + 0x20, "CD\0\x88", 4) != 0) return false;
        const bool has_thumbnail = (details[0x2d] & 0x02) != 0;
        if (thumbnail.size() != (has_thumbnail ? kImageSize : 0)) return false;

        // onrecv.kwb stores one length and CRC for each payload, then writes
        // the payloads at fixed offsets. Generate that layout without inbox mail.
        const uint32_t header[] = {1, static_cast<uint32_t>(details.size()), BannerCrc(details),
                                   static_cast<uint32_t>(thumbnail.size()), BannerCrc(thumbnail)};
        storage.assign(0x8000, 0);
        for (size_t i = 0; i < std::size(header); ++i) {
            for (unsigned byte = 0; byte < 4; ++byte) {
                storage[i * 4 + byte] = static_cast<uint8_t>(header[i] >> (24 - 8 * byte));
            }
        }
        std::copy(details.begin(), details.end(), storage.begin() + kDetailsOffset);
        std::copy(thumbnail.begin(), thumbnail.end(), storage.begin() + kImageOffset);
        return true;
    }
    return false;
}

bool BuildEntry(const std::string &text, bool from_download, wc24::MailListEntry &entry,
                std::string &problem) {
    entry = wc24::MailListEntry{};
    const size_t gap = text.find("\r\n\r\n");
    if (gap == std::string::npos) {
        problem = "no end of headers";
        return false;
    }
    const size_t head = gap + 2;  // headers run to here, the last CRLF included
    const size_t body = gap + 4;

    uint32_t flag        = 0x200200;
    entry.msg_size       = static_cast<uint32_t>(text.size());
    entry.header_length  = static_cast<uint32_t>(body);
    entry.message_offset = static_cast<uint32_t>(body);

    // X-Wii-AppId: "<mode>-<8 hex app id>-<4 hex group>". Mail without one is
    // for the message board.
    const std::string app = HeaderValue(text, 0, head, "X-Wii-AppId");
    uint32_t          app_id = 0, group = 0;
    if (!app.empty()) {
        if (app.size() != 15 || app[0] < '0' || app[0] > '4' || app[1] != '-' ||
            app[10] != '-' || !ParseHex(app.substr(2, 8), &app_id) ||
            !ParseHex(app.substr(11, 4), &group)) {
            problem = "bad X-Wii-AppId";
            return false;
        }
        const int mode = app[0] - '0';
        if (mode & 1) flag |= 4;
        if (mode & 2) flag |= 8;
    }
    entry.app_id    = app_id;
    entry.app_group = static_cast<uint16_t>(group);
    if (app_id == 0 || group == 0) {
        entry.wii_cmd = app_id == 0 ? 0x44001 : 0x80000;
        flag |= 2;
    } else {
        flag |= 1;
    }

    const std::string cmd = HeaderValue(text, 0, head, "X-Wii-Cmd");
    if (!cmd.empty() && (cmd.size() != 8 || !ParseHex(cmd, &entry.wii_cmd))) {
        problem = "bad X-Wii-Cmd";
        return false;
    }
    // Not set by the Dolphin code. Kept because the field exists for it and
    // channel mail carries the header.
    uint32_t tag = 0;
    if (ParseHex(HeaderValue(text, 0, head, "X-Wii-Tag"), &tag)) entry.tag = tag;

    size_t value = 0, size = 0;
    if (!FindHeader(text, 0, head, "From", &value, &size) || size == 0) {
        problem = "no From";
        return false;
    }
    const std::string from = text.substr(value, size);
    if (from.size() >= 17 && from[0] == 'w' &&
        from.find_first_not_of("0123456789", 1) >= 17) {
        entry.from_friend_code = std::strtoull(from.substr(1, 16).c_str(), nullptr, 10);
    } else {
        entry.from_friend_code = (static_cast<uint64_t>(value - 4) << 32) | size;
    }
    entry.packed_from = wc24::PackField(static_cast<uint32_t>(value), static_cast<uint32_t>(size));

    if (!FindHeader(text, 0, head, "To", &value, &size) || size == 0) {
        problem = "no To";
        return false;
    }
    entry.packed_to = wc24::PackField(static_cast<uint32_t>(value), static_cast<uint32_t>(size));
    const size_t to_end = HeaderEnd(text, value, head);
    uint8_t      recipients = 1;
    for (size_t i = value; i < to_end; i++) recipients += text[i] == ',';
    entry.always_1 = recipients;

    if (FindHeader(text, 0, head, "Subject", &value, &size) && size > 0) {
        entry.packed_subject =
            wc24::PackField(static_cast<uint32_t>(value), static_cast<uint32_t>(size));
    }

    // The body's encoding, for a message that is not multipart.
    auto measure = [&](size_t start, size_t stop, const std::string &encoding) -> bool {
        const uint32_t length = static_cast<uint32_t>(stop - start);
        entry.encoded_length  = length + 2;
        if (encoding.empty() || encoding == "7bit" || encoding == "8bit") {
            entry.message_length = length;
        } else if (encoding == "base64") {
            entry.message_length = Base64Size(text, start, stop);
        } else {
            problem = "unsupported Content-Transfer-Encoding " + encoding;
            return false;
        }
        return true;
    };

    if (!FindHeader(text, 0, head, "Content-Type", &value, &size)) {
        problem = "no Content-Type";
        return false;
    }
    const size_t      type_end = HeaderEnd(text, value, head);
    const std::string type     = TypeOf(text.substr(value, size));
    const uint32_t    code     = ContentTypeCode(type);
    if (code == 0) {
        problem = "unsupported Content-Type " + type;
        return false;
    }

    if (!IsMultipartType(code)) {
        size_t enc = 0, enc_size = 0;
        std::string encoding;
        if (FindHeader(text, 0, head, "Content-Transfer-Encoding", &enc, &enc_size)) {
            encoding = text.substr(enc, enc_size);
            entry.packed_transfer_encoding =
                wc24::PackField(static_cast<uint32_t>(enc), static_cast<uint32_t>(enc_size));
        }
        if (!measure(body, text.size(), encoding)) return false;
        if (code == 0x10000) {
            size_t cs = 0, cs_size = 0;
            if (!FindParameter(text, value, type_end, "charset", &cs, &cs_size)) {
                problem = "text without a charset";
                return false;
            }
            entry.packed_charset =
                wc24::PackField(static_cast<uint32_t>(cs), static_cast<uint32_t>(cs_size));
        }
    } else {
        flag |= 0x10000;
        size_t b = 0, b_size = 0;
        if (!FindParameter(text, value, type_end, "boundary", &b, &b_size) || b_size == 0) {
            problem = "multipart without a boundary";
            return false;
        }
        const std::vector<Part> parts = SplitParts(text, body, text.size(), text.substr(b, b_size));
        if (parts.empty()) {
            problem = "multipart with no parts";
            return false;
        }
        // The first part is the message itself. The ones after it are
        // attachments, two at most in the index. Filing a first part that is not
        // text as an attachment as well, so the Check Mii Out Channel's script
        // would see its contest details, left the vWii Menu on a black screen.
        for (size_t i = 0; i < parts.size(); i++) {
            const Part &part = parts[i];
            const size_t part_head = part.body > part.headers ? part.body - 2 : part.headers;
            size_t pt = 0, pt_size = 0;
            const bool typed = FindHeader(text, part.headers, part_head, "Content-Type", &pt, &pt_size);
            const uint32_t part_code = typed ? ContentTypeCode(TypeOf(text.substr(pt, pt_size))) : 0;
            if (typed && part_code == 0) {
                problem = "unsupported attachment type";
                return false;
            }
            if (i == 0) {
                size_t enc = 0, enc_size = 0;
                std::string encoding;
                if (FindHeader(text, part.headers, part_head, "Content-Transfer-Encoding", &enc,
                               &enc_size)) {
                    encoding = text.substr(enc, enc_size);
                    entry.packed_transfer_encoding = wc24::PackField(
                        static_cast<uint32_t>(enc), static_cast<uint32_t>(enc_size));
                }
                if (!measure(part.body, part.end, encoding)) return false;
                size_t cs = 0, cs_size = 0;
                if (typed &&
                    FindParameter(text, pt, HeaderEnd(text, pt, part_head), "charset", &cs,
                                  &cs_size)) {
                    entry.packed_charset = wc24::PackField(static_cast<uint32_t>(cs),
                                                           static_cast<uint32_t>(cs_size));
                }
                entry.message_offset = static_cast<uint32_t>(part.body);
                continue;
            }
            const size_t slot = entry.number_of_multipart_entries;
            if (slot >= 2) break;
            entry.multipart_content_types[slot] = part_code;
            entry.multipart_entries[slot].offset = static_cast<uint32_t>(part.body);
            entry.multipart_entries[slot].size =
                static_cast<uint32_t>(part.end - part.body + 2);
            entry.multipart_sizes[slot] = Base64Size(text, part.body, part.end);
            entry.number_of_multipart_entries++;
        }
    }

    // Mail that came in through a download task may carry content for the
    // channel it is addressed to.
    if (from_download) flag |= 0x1000;

    entry.flag              = flag | 0x220;
    entry.always_0x80000000 = 0x80000000;
    return true;
}

}  // namespace mail
