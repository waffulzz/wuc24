// mail.h — put a message into the vWii's WiiConnect24 inbox.
//
// The inbox is a pair of files under /shared2/wc24/mbox/:
//   wc24recv.mbx  a VFF holding message bodies as "mb/r<id:07d>.msg"
//   wc24recv.ctl  a fixed 32768-byte index: header + 255 fixed entries
//
// Writing a message means storing its text in the VFF and adding an entry that
// points at the header values inside that text (see wc24::PackField). The Wii
// Menu then imports it onto the message board the next time it runs.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "wc24.h"

class VwiiNand;

namespace mail {

// What to deliver. Kept deliberately simple: a plain us-ascii text message,
// which is what the message board displays for ordinary mail.
struct Message {
    std::string from;      // e.g. "w0000000000000000@rc24.xyz"
    std::string to;        // normally the console's own address
    std::string subject;
    std::string body;
    std::string alt_name;  // display name; becomes X-Wii-AltName. Optional.
};

// Where each header value sits inside the built message, for the index entry.
struct FieldSpans {
    uint32_t from_offset = 0, from_length = 0;
    uint32_t to_offset = 0, to_length = 0;
    uint32_t subject_offset = 0, subject_length = 0;
    uint32_t charset_offset = 0, charset_length = 0;
    uint32_t mime_offset = 0;  // first boundary line; the entry's header_len
    uint32_t body_offset = 0, body_length = 0;
};

// Renders minutes-since-1900 as an RFC822 date (exposed for testing).
std::string FormatDate(uint32_t minutes_since_1900);

// Builds the RFC822 text the console stores, recording where each value lands.
// `id` and `friend_code` only affect the Message-Id, which is cosmetic.
std::string BuildMessage(const Message &msg, uint32_t id, uint64_t friend_code,
                         uint32_t minutes_since_1900, FieldSpans &spans);

// Works out the same spans for a message we did NOT build -- one fetched from
// the mail server, which already arrives in the form the console stores. Those
// are written verbatim rather than regenerated, so the entry has to describe
// whatever the server actually sent.
bool AnalyseMessage(const std::string &text, FieldSpans &spans);

// Splits a multipart bundle, as sent by the mail server and by download list
// entries that deliver mail. The first line is the delimiter. The first part is
// filler, or the mail server's status, and goes to `preamble`. Each later part
// holds one message behind a small header block of its own.
bool SplitBundle(const std::string &text, std::string &preamble,
                 std::vector<std::string> &messages);

// Build Check Mii Out's storage.bin from the decoded contest download.
bool BuildContestBanner(const std::vector<uint8_t> &bundle, std::vector<uint8_t> &storage);

// Works out the receive index entry for a message in its stored form, as the
// console's WiiConnect24 service does, apart from its id. `from_download` is for
// mail that came through a download task rather than the mail server. Returns
// false, with the reason in `problem`, for a message the console would refuse.
bool BuildEntry(const std::string &text, bool from_download, wc24::MailListEntry &entry,
                std::string &problem);

// Stores already-formed messages in the inbox and indexes them, with one write
// of each inbox file. Returns how many were delivered. Messages that cannot be
// indexed are skipped and logged.
size_t DeliverAll(VwiiNand &nand, const std::vector<std::string> &texts, bool from_download,
                  bool commit);

// One message from the mail server.
bool DeliverRaw(VwiiNand &nand, const std::string &text, bool commit);

// A message sitting in the outbox waiting to go out.
struct Queued {
    uint32_t    slot = 0;   // index into the send list
    uint32_t    id   = 0;
    std::string text;       // the message as stored, trimmed to msg_size
};

// Reads everything queued in wc24send. Outbound messages keep their SMTP
// envelope (MAIL FROM:/RCPT TO:/DATA) ahead of the headers, which is what the
// server parses, so they are handed over untouched.
bool ReadOutbox(VwiiNand &nand, std::vector<Queued> &out);

// Removes messages from the outbox once the server has taken them, freeing the
// slot and its id for reuse the way the console does.
bool ClearFromOutbox(VwiiNand &nand, const std::vector<Queued> &sent, bool commit);

// Reads the inbox, appends `msg`, and writes it back. Backs both files up to
// SD first via the caller-supplied callback, and leaves NAND untouched unless
// every step succeeds.
//
// `commit` false does everything except the final NAND write.
bool Deliver(VwiiNand &nand, const Message &msg, bool commit);

}  // namespace mail
