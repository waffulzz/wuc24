// standby_test.cpp — the SD card exchange between the two plugins.
//
// Builds on a PC:
//   g++ -std=gnu++20 -I aroma/source -I standby/shared -o standby_test
//       tools/standby_test.cpp aroma/source/standby.cpp standby_dns.o standby_seen.o
// where the .o files are standby/source/dns.c and standby/shared/seen.c built
// with gcc -c.
//
// Also covers the standby plugin's own DNS code, which reads a file the Aroma
// plugin writes.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "../aroma/source/standby.h"
extern "C" {
#include "../standby/source/dns.h"
}

namespace fs = std::filesystem;

static int g_failures = 0;

static void Check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failures++;
}

static void Put(const fs::path &path, const std::string &data) {
    std::ofstream(path, std::ios::binary) << data;
}

// "body" as the standby plugin saves it. The hash was worked out separately.
static const std::string kSealed("body" "WUCS" "\x00\x00\x00\x04" "\xdb\xaa\x79\x75", 16);

static std::vector<uint8_t> FromHex(const std::string &hex) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        out.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
    }
    return out;
}

// A real reply for fore.wiilink24.com: an alias, then the address. The question
// takes up the first 36 bytes.
static const char kReply[] =
    "12348180000100020000000004666f7265097769696c696e6b323403636f6d0000010001c00c000500"
    "010000012c00080574756c6970c011c030000100010000012c0004a7ebe524";

static void TestDns(const std::string &root) {
    const std::vector<uint8_t> reply = FromHex(kReply);
    uint8_t query[WUC24_DNS_PACKET];
    size_t  size = wuc24_dns_query("fore.wiilink24.com", 0x1234, query);
    Check(size == 36 && query[2] == 1 && std::equal(query + 12, query + size, reply.begin() + 12),
          "a DNS query matches a real one");
    Check(!wuc24_dns_query("", 1, query) && !wuc24_dns_query("a..b", 1, query) &&
              !wuc24_dns_query((std::string(64, 'x') + ".com").c_str(), 1, query) &&
              !wuc24_dns_query(std::string(300, 'x').c_str(), 1, query),
          "bad host names are refused");

    Check(wuc24_dns_answer(reply.data(), reply.size(), 0x1234) == 0xa7ebe524,
          "the address is found past an alias");
    Check(!wuc24_dns_answer(reply.data(), reply.size(), 0x9999), "another query's reply is ignored");
    bool rejected = true;
    for (size_t n = 0; n < reply.size(); n++) {
        // A heap copy of the exact size lets the sanitizer see any overread.
        const std::vector<uint8_t> cut(reply.begin(), reply.begin() + n);
        if (wuc24_dns_answer(cut.data(), n, 0x1234)) rejected = false;
    }
    Check(rejected, "every truncated reply is rejected");
    std::vector<uint8_t> failed = reply;
    failed[3] |= 3;
    Check(!wuc24_dns_answer(failed.data(), failed.size(), 0x1234), "a DNS error is not an address");

    auto load = [&](uint32_t servers[2]) {
        std::ifstream     in(root + "/wuc24-standby-dns.txt", std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        for (size_t n = 0; n < text.size(); n++) {
            if (wuc24_dns_servers(text.data(), n, servers)) return 99u;
        }
        return wuc24_dns_servers(text.data(), text.size(), servers);
    };
    uint32_t servers[2] = {};
    Check(standby::SaveDnsServers(root, 0x0a000001, 0x0a0000fe) && load(servers) == 2 &&
              servers[0] == 0x0a000001 && servers[1] == 0x0a0000fe,
          "both DNS servers reach the standby plugin");
    Check(standby::SaveDnsServers(root, 0, 0x0a0000fe) && load(servers) == 1 &&
              servers[0] == 0x0a0000fe,
          "a missing server is skipped");
}

static void TestSeen(const std::string &root) {
    const std::string url = "http://a.example/1", other = "http://a.example/2";
    const std::string date = "Fri, 11 Dec 2026 16:02:57 GMT";
    const std::string header = "HTTP/1.1 200 OK\r\nlast-MODIFIED: " + date + "\r\nX: y\r\n\r\n";
    const fs::path file = fs::path(root) / WUC24_SEEN_FILE;
    {
        standby::Seen seen(root);
        Check(seen.Get(url).empty(), "nothing is known at first");
        seen.Set(url, header);
        seen.Set(other, header);
        Check(seen.Get(url) == date && seen.Save(), "a date is remembered");
    }
    {
        standby::Seen seen(root);
        Check(seen.Get(url) == date && seen.Get(other) == date, "dates survive a reload");
        seen.Forget(url);
        Check(seen.Get(url).empty() && seen.Get(other) == date, "one URL is forgotten");
        seen.Set(other, "HTTP/1.1 200 OK\r\n\r\n");
        Check(seen.Get(other).empty(), "a response without a date is always fetched again");
        seen.Set(other, "HTTP/1.1 200 OK\r\nLast-Modified: Fri, 11 Dec 2026 16:02:57 +00\r\n\r\n");
        Check(seen.Get(other).empty(), "an unusual date is not used");
        for (int i = 0; i < 100; i++) seen.Set("http://b.example/" + std::to_string(i), header);
        Check(seen.Get("http://b.example/99") == date && seen.Save(), "a full list still works");
    }
    std::fstream damage(file, std::ios::in | std::ios::out | std::ios::binary);
    damage.seekp(40);
    damage.put('!');
    damage.close();
    Check(standby::Seen(root).Get("http://b.example/99").empty(), "a damaged file is ignored");

    char out[WUC24_DATE_SIZE];
    for (size_t n = 0; n <= header.size(); n++) wuc24_last_modified(header.data(), n, out);
    Check(out == date, "the date is found, and cut-off headers are safe");
}

int main() {
    char              dir[] = "/tmp/wuc24_standby_XXXXXX";
    const std::string root  = mkdtemp(dir);

    const std::vector<standby::Request> requests = {
        {8, "/title/a/wc24dl.vff", "2.bin.00", "http://h/n.00?x=1%202"},
        {8, "/title/a/wc24dl.vff", "2.bin.01", "http://h/n.01"},
        {12, "/title/b/wc24dl.vff", "3.bin", "http://h/f\tb"},
    };
    const std::string queue = standby::BuildQueue(requests);

    std::vector<standby::Request> parsed;
    Check(standby::ParseQueue(queue, parsed) && parsed.size() == 3, "queue parses");
    Check(parsed[0].url == requests[0].url && parsed[2].url == requests[2].url &&
              parsed[2].entry_index == 12,
          "fields survive escaping");
    bool rejected = true;
    for (size_t n = 0; n < queue.size(); n++) {
        if (standby::ParseQueue(queue.substr(0, n), parsed)) rejected = false;
    }
    Check(rejected, "every truncated queue is rejected");
    Check(!standby::ParseQueue(queue + "x", parsed), "trailing data is rejected");

    std::vector<uint8_t> file(kSealed.begin(), kSealed.end());
    Check(standby::Unseal(file) && std::string(file.begin(), file.end()) == "body",
          "a sealed response opens");
    rejected = true;
    for (size_t n = 0; n < kSealed.size(); n++) {
        std::vector<uint8_t> cut(kSealed.begin(), kSealed.begin() + n);
        if (standby::Unseal(cut)) rejected = false;
    }
    Check(rejected, "every truncated response is rejected");
    file.assign(kSealed.begin(), kSealed.end());
    file[1] ^= 1;
    Check(!standby::Unseal(file), "a damaged response is rejected");

    Check(!standby::PluginInstalled(root), "no plugin folder means not installed");
    const fs::path plugins = fs::path(root) / "wiiu/ios_plugins";
    fs::create_directories(plugins);
    Put(plugins / "90wuc24_standby.ipx.disabled", "x");
    Put(plugins / "90wuc24_standby_diagnostic.ipx", "x");
    Check(!standby::PluginInstalled(root), "parked and diagnostic copies do not count");
    Put(plugins / "90wuc24_standby.ipx", "x");
    Check(standby::PluginInstalled(root), "an active copy is found");

    Check(!standby::Downloads(root).ok(), "no queue means no downloads");
    Check(standby::WriteQueue(root, queue), "queue is saved");
    const standby::Downloads downloads(root);
    Check(downloads.ok() && downloads.queue() == queue, "queue reads back");
    Check(downloads.Find("/title/a/wc24dl.vff", "2.bin.01", "http://h/n.01") == 1,
          "a request is found");
    Check(downloads.Find("/title/a/wc24dl.vff", "2.bin.01", "http://h/other") == -1,
          "a changed URL does not match");

    char prefix[64];
    std::snprintf(prefix, sizeof(prefix), "wuc24-standby-cache-%08x-0000000",
                  static_cast<unsigned>(standby::QueueIdentity(queue)));
    auto cache = [&](int i) { return fs::path(root) / (prefix + std::to_string(i) + ".bin"); };
    Put(cache(0), kSealed);
    Check(downloads.Saved() == 1 && downloads.ContainersReady() == 1,
          "a container with one changed file is ready");
    Put(cache(1), kSealed);
    Put(cache(2), "body");
    Check(downloads.ContainersReady() == 2, "containers with saved files are ready");
    std::vector<uint8_t> body;
    Check(downloads.Read(0, body) && body.size() == 4, "a saved response reads back");
    Check(!downloads.Read(2, body), "an unsealed response is refused");
    downloads.Discard(0);
    Check(!fs::exists(cache(0)) && downloads.Saved() == 2 &&
              downloads.ContainersReady() == 2,
          "discard removes one file and leaves the other");
    downloads.DiscardAll();
    Check(downloads.Saved() == 0, "discard all removes the rest");

    TestDns(root);
    TestSeen(root);

    fs::remove_all(root);
    std::printf("%s\n", g_failures ? "FAILURES" : "all passed");
    return g_failures != 0;
}
