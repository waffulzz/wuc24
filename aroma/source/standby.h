// standby.h — the SD card exchange with the standby (IOSU) plugin.
//
// vWii content can be downloaded while the console sleeps, by a separate
// Stroopwafel plugin (see standby/). The two never run at the same time, so
// they talk through files on the SD card:
//
//   wuc24-standby-queue.txt                   what to download, written here
//   wuc24-standby-cache-<queue>-<job>.bin     one raw response, written there
//
// <queue> is a hash of the whole queue file, so a response can always be tied
// to the exact list that asked for it. Every response ends in a seal holding
// its size and hash, because a wake can end halfway through saving one.
//
// Responses are deleted once they have been used. Any that exist are therefore
// new, and no clocks have to be compared.
//
// Nothing here depends on the console, so tools/standby_test.cpp can cover it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "seen.h"

namespace standby {

struct Request {
    uint16_t    entry_index;  // the download list entry it came from
    std::string vff_path;
    std::string filename;
    std::string url;
};

std::string BuildQueue(const std::vector<Request> &requests);
// False if the queue is truncated or malformed.
bool ParseQueue(const std::string &text, std::vector<Request> &out);
uint32_t QueueIdentity(const std::string &text);

// Checks the seal on a saved response and strips it. False if it is missing or
// does not match, in which case the file was not saved in full.
bool Unseal(std::vector<uint8_t> &file);

// True when the standby plugin is on the SD card and active. A copy parked
// under another suffix does not count, nor does one installed only on SLC.
bool PluginInstalled(const std::string &sd_root);

// The queue on the SD card and whatever has been downloaded for it.
class Downloads {
public:
    explicit Downloads(const std::string &sd_root);

    // False when there is no readable queue, so nothing can have been saved.
    bool ok() const { return m_ok; }
    const std::string &queue() const { return m_queue; }
    const std::vector<Request> &requests() const { return m_requests; }

    // Position of a request in the queue, or -1.
    int Find(const std::string &vff_path, const std::string &filename,
             const std::string &url) const;

    bool Has(size_t index) const;
    bool Read(size_t index, std::vector<uint8_t> &body) const;
    void Discard(size_t index) const;
    void DiscardAll() const;

    // Files saved so far.
    size_t Saved() const;
    // Containers with at least one saved file. Only changed files are downloaded,
    // so a container does not need all of them: the rest are in it already.
    size_t ContainersReady() const;

private:
    std::string PathFor(size_t index) const;

    std::string          m_root;
    std::string          m_queue;
    std::vector<Request> m_requests;
    uint32_t             m_identity = 0;
    bool                 m_ok       = false;
};

// What has been downloaded already, by either plugin. See standby/shared/seen.h.
//
// An entry means the console has that version of the file, or will once the
// standby downloads are imported. Whenever that stops being true the entry has
// to be forgotten, or the file would be reported as unchanged and never arrive.
class Seen {
public:
    // `file` is for a separate record, kept apart from the shared one.
    explicit Seen(const std::string &sd_root, const char *file = WUC24_SEEN_FILE);

    // The date to ask the server about, or empty.
    std::string Get(const std::string &url) const;
    void Set(const std::string &url, const std::string &response_headers);
    void Forget(const std::string &url);
    void ForgetAll();
    // Writes the file if anything changed.
    bool Save();

private:
    std::string m_path;
    wuc24_seen  m_data;
    bool        m_changed = false;
};

// Saves the network's DNS servers for the standby plugin to ask, unless the file
// already holds them. Addresses are in network order read as big-endian, and
// zero means none. False if it could not be written.
bool SaveDnsServers(const std::string &sd_root, uint32_t first, uint32_t second);

// Replaces the queue file. False if it could not be written in full.
bool WriteQueue(const std::string &sd_root, const std::string &text);

}  // namespace standby
