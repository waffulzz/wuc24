#include "standby.h"

#include <cstdio>
#include <cstring>
#include <set>

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

namespace standby {

namespace {

constexpr char kHeader[]    = "WUC24-STANDBY-1\n";
constexpr char kQueueName[] = "/wuc24-standby-queue.txt";
constexpr char kDnsName[]   = "/wuc24-standby-dns.txt";
constexpr char kPluginDir[] = "/wiiu/ios_plugins";
// What standby/build.sh calls its output, less the load-order number.
constexpr char kPluginName[] = "wuc24_standby.ipx";

// Both plugins have to agree on these. See seal_response() in standby/.
constexpr uint32_t kSealMagic = 0x57554353;  // "WUCS"
constexpr size_t   kSealSize  = 12;          // magic, size, hash; big-endian

// The standby plugin takes responses of up to 256 KiB.
constexpr size_t kMaxFile = 256 * 1024 + kSealSize;

uint32_t Fnv1a(const void *data, size_t size) {
    const auto *bytes = static_cast<const uint8_t *>(data);
    uint32_t    hash  = 2166136261u;
    for (size_t i = 0; i < size; i++) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

uint32_t ReadBe32(const uint8_t *p) {
    return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3];
}

// Percent-escape the delimiters without changing any URL bytes.
void AppendField(std::string &out, const std::string &field) {
    constexpr char digits[] = "0123456789ABCDEF";
    for (const unsigned char byte : field) {
        if (byte == '%' || byte < ' ' || byte > '~') {
            out += '%';
            out += digits[byte >> 4];
            out += digits[byte & 15];
        } else {
            out += static_cast<char>(byte);
        }
    }
}

int HexValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

bool DecodeField(const std::string &field, std::string &out) {
    out.clear();
    for (size_t i = 0; i < field.size(); i++) {
        if (field[i] != '%') {
            out += field[i];
            continue;
        }
        if (i + 2 >= field.size()) return false;
        const int high = HexValue(field[i + 1]);
        const int low  = HexValue(field[i + 2]);
        if (high < 0 || low < 0) return false;
        out += static_cast<char>(high * 16 + low);
        i += 2;
    }
    return !out.empty();
}

bool ParseNumber(const std::string &text, uint32_t limit, uint32_t &out) {
    if (text.empty() || text.size() > 9) return false;
    out = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        out = out * 10 + static_cast<uint32_t>(ch - '0');
    }
    return out <= limit;
}

template <typename Buffer>
bool LoadFile(const std::string &path, size_t limit, Buffer &out) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    bool ok = size > 0 && static_cast<size_t>(size) <= limit;
    if (ok) {
        out.resize(static_cast<size_t>(size));
        ok = std::fread(out.data(), 1, out.size(), f) == out.size();
    }
    std::fclose(f);
    return ok;
}

bool SaveFile(const std::string &path, const std::string &text) {
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const size_t written = std::fwrite(text.data(), 1, text.size(), f);
    return std::fclose(f) == 0 && written == text.size();
}

}  // namespace

std::string BuildQueue(const std::vector<Request> &requests) {
    std::string out = kHeader;
    for (const auto &r : requests) {
        out += std::to_string(r.entry_index);
        out += '\t';
        AppendField(out, r.vff_path);
        out += '\t';
        AppendField(out, r.filename);
        out += '\t';
        AppendField(out, r.url);
        out += '\n';
    }
    // A reader can reject a partial SD write by checking the footer and count.
    out += "END\t" + std::to_string(requests.size()) + "\n";
    return out;
}

bool ParseQueue(const std::string &text, std::vector<Request> &out) {
    out.clear();
    const size_t header = sizeof(kHeader) - 1;
    if (text.compare(0, header, kHeader) != 0) return false;

    for (size_t at = header; at < text.size();) {
        const size_t newline = text.find('\n', at);
        if (newline == std::string::npos) return false;

        std::vector<std::string> fields;
        for (size_t start = at; start <= newline;) {
            size_t end = text.find('\t', start);
            if (end == std::string::npos || end > newline) end = newline;
            fields.push_back(text.substr(start, end - start));
            start = end + 1;
        }
        at = newline + 1;

        uint32_t number = 0;
        if (fields.size() == 2 && fields[0] == "END") {
            return ParseNumber(fields[1], 10000, number) && number == out.size() &&
                   at == text.size();
        }

        Request r;
        if (fields.size() != 4 || !ParseNumber(fields[0], 0xFFFF, number) ||
            !DecodeField(fields[1], r.vff_path) || !DecodeField(fields[2], r.filename) ||
            !DecodeField(fields[3], r.url)) {
            return false;
        }
        r.entry_index = static_cast<uint16_t>(number);
        out.push_back(std::move(r));
    }
    return false;  // no footer
}

uint32_t QueueIdentity(const std::string &text) {
    return Fnv1a(text.data(), text.size());
}

bool Unseal(std::vector<uint8_t> &file) {
    if (file.size() <= kSealSize) return false;
    const size_t   size = file.size() - kSealSize;
    const uint8_t *seal = file.data() + size;
    if (ReadBe32(seal) != kSealMagic || ReadBe32(seal + 4) != size ||
        ReadBe32(seal + 8) != Fnv1a(file.data(), size)) {
        return false;
    }
    file.resize(size);
    return true;
}

bool PluginInstalled(const std::string &sd_root) {
    DIR *dir = opendir((sd_root + kPluginDir).c_str());
    if (!dir) return false;
    bool found = false;
    while (const dirent *entry = readdir(dir)) {
        const std::string name   = entry->d_name;
        const size_t      suffix = sizeof(kPluginName) - 1;
        if (name.size() >= suffix &&
            strcasecmp(name.c_str() + name.size() - suffix, kPluginName) == 0) {
            found = true;
            break;
        }
    }
    closedir(dir);
    return found;
}

Downloads::Downloads(const std::string &sd_root) : m_root(sd_root) {
    // The standby plugin reads the queue into a 64 KiB buffer.
    if (!LoadFile(m_root + kQueueName, 64 * 1024 - 1, m_queue)) return;
    m_ok       = ParseQueue(m_queue, m_requests);
    m_identity = QueueIdentity(m_queue);
}

std::string Downloads::PathFor(size_t index) const {
    char name[64];
    std::snprintf(name, sizeof(name), "/wuc24-standby-cache-%08x-%08x.bin",
                  static_cast<unsigned>(m_identity), static_cast<unsigned>(index));
    return m_root + name;
}

int Downloads::Find(const std::string &vff_path, const std::string &filename,
                    const std::string &url) const {
    if (!m_ok) return -1;
    for (size_t i = 0; i < m_requests.size(); i++) {
        const Request &r = m_requests[i];
        if (r.vff_path == vff_path && r.filename == filename && r.url == url) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool Downloads::Has(size_t index) const {
    struct stat info;
    return m_ok && index < m_requests.size() && stat(PathFor(index).c_str(), &info) == 0;
}

bool Downloads::Read(size_t index, std::vector<uint8_t> &body) const {
    return m_ok && index < m_requests.size() && LoadFile(PathFor(index), kMaxFile, body) &&
           Unseal(body);
}

void Downloads::Discard(size_t index) const {
    if (m_ok && index < m_requests.size()) std::remove(PathFor(index).c_str());
}

void Downloads::DiscardAll() const {
    for (size_t i = 0; i < m_requests.size(); i++) Discard(i);
}

size_t Downloads::Saved() const {
    size_t count = 0;
    for (size_t i = 0; i < m_requests.size(); i++) count += Has(i);
    return count;
}

size_t Downloads::ContainersReady() const {
    if (!m_ok) return 0;
    std::set<std::string> ready;
    for (size_t i = 0; i < m_requests.size(); i++) {
        if (Has(i)) ready.insert(m_requests[i].vff_path);
    }
    return ready.size();
}

Seen::Seen(const std::string &sd_root, const char *file)
    : m_path(sd_root + "/" + file) {
    std::string raw;
    if (LoadFile(m_path, sizeof(m_data), raw)) {
        std::memcpy(&m_data, raw.data(), raw.size());
        if (wuc24_seen_valid(&m_data, raw.size())) return;
    }
    wuc24_seen_clear(&m_data);
}

std::string Seen::Get(const std::string &url) const {
    const char *date = wuc24_seen_get(&m_data, url.c_str());
    return date ? date : "";
}

void Seen::Set(const std::string &url, const std::string &response_headers) {
    char date[WUC24_DATE_SIZE];
    wuc24_last_modified(response_headers.data(), response_headers.size(), date);
    if (Get(url) == date) return;
    wuc24_seen_set(&m_data, url.c_str(), date);
    m_changed = true;
}

void Seen::Forget(const std::string &url) {
    if (Get(url).empty()) return;
    wuc24_seen_set(&m_data, url.c_str(), nullptr);
    m_changed = true;
}

void Seen::ForgetAll() {
    wuc24_seen_clear(&m_data);
    m_changed = true;
}

bool Seen::Save() {
    if (!m_changed) return true;
    const std::string raw(reinterpret_cast<const char *>(&m_data), sizeof(m_data));
    if (!SaveFile(m_path, raw)) return false;
    m_changed = false;
    return true;
}

bool SaveDnsServers(const std::string &sd_root, uint32_t first, uint32_t second) {
    char text[64];
    std::snprintf(text, sizeof(text), "WUC24-DNS-1\n%08x\n%08x\nEND\n",
                  static_cast<unsigned>(first), static_cast<unsigned>(second));
    std::string current;
    if (LoadFile(sd_root + kDnsName, sizeof(text), current) && current == text) return true;
    return SaveFile(sd_root + kDnsName, text);
}

bool WriteQueue(const std::string &sd_root, const std::string &text) {
    return SaveFile(sd_root + kQueueName, text);
}

}  // namespace standby
