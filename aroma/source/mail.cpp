#include "mail.h"

#include <cstdio>
#include <cstring>
#include <ctime>

#include "guard.h"
#include "log.h"
#include "nand.h"
#include "vff.h"
#include "wc24.h"

namespace mail {

bool Deliver(VwiiNand &nand, const Message &msg, bool commit) {
    // The Message-Id is cosmetic, so a placeholder id is fine here; DeliverRaw
    // assigns the real one from the inbox header.
    FieldSpans        spans;
    const std::string text = BuildMessage(msg, 0, 0, 0, spans);
    return DeliverRaw(nand, text, commit);
}

bool DeliverRaw(VwiiNand &nand, const std::string &text, bool commit) {
    return DeliverAll(nand, {text}, false, commit) == 1;
}

size_t DeliverAll(VwiiNand &nand, const std::vector<std::string> &texts, bool from_download,
                  bool commit) {
    if (texts.empty()) return 0;

    // --- read the index and the mailbox ------------------------------------
    std::vector<uint8_t> ctl;
    if (!nand.ReadFile(wc24::kWc24RecvCtl, ctl)) {
        LOG("mail: cannot read the inbox index");
        return 0;
    }
    const uint32_t capacity = wc24::MailEntryCount(ctl.size());
    if (capacity == 0) {
        LOG("mail: inbox index is too small (%zu bytes)", ctl.size());
        return 0;
    }
    wc24::MailListHeader header;
    std::memcpy(&header, ctl.data(), sizeof(header));
    if (header.magic != wc24::kMailListMagic) {
        LOG("mail: bad inbox magic 0x%08X", header.magic);
        return 0;
    }
    auto *entries = reinterpret_cast<wc24::MailListEntry *>(ctl.data() +
                                                            sizeof(wc24::MailListHeader));

    std::vector<uint8_t> mbx;
    if (!nand.ReadFile(wc24::kWc24RecvMbx, mbx)) {
        LOG("mail: cannot read the inbox mailbox");
        return 0;
    }
    const size_t mbx_size = mbx.size();

    // --- add each message to the in-memory copies --------------------------
    struct Added {
        uint32_t slot, id;
    };
    std::vector<Added> added;
    {
        vff::Image image(mbx);
        if (!image.ok()) {
            LOG("mail: cannot mount the inbox mailbox");
            return 0;
        }
        for (const auto &text : texts) {
            wc24::MailListEntry entry;
            std::string         problem;
            if (!BuildEntry(text, from_download, entry, problem)) {
                LOG("mail: skipping a message the console would refuse: %s", problem.c_str());
                continue;
            }

            // Where the console says the next entry goes.
            uint32_t slot = capacity;
            if (header.next_entry_offset >= sizeof(wc24::MailListHeader)) {
                slot = (header.next_entry_offset - sizeof(wc24::MailListHeader)) /
                       sizeof(wc24::MailListEntry);
            }
            if (slot >= capacity || entries[slot].id != 0) {
                LOG("mail: the inbox is full (next entry offset %u)", header.next_entry_offset);
                break;
            }

            // Every message the console stores is padded with NULs to a
            // 32-byte boundary while msg_size keeps the true length -- 353 bytes
            // of message in a 384-byte file, and likewise for the received ones
            // (992, 320, 960).
            std::string stored = text;
            stored.resize((text.size() + 31) & ~static_cast<size_t>(31), '\0');
            const uint32_t id = header.next_entry_id;
            char msg_path[64];
            std::snprintf(msg_path, sizeof(msg_path), "mb/r%07u.msg", id);
            if (!image.WriteFile(msg_path, stored.data(), static_cast<uint32_t>(stored.size()))) {
                LOG("mail: cannot write %s into the mailbox (is it full?)", msg_path);
                break;
            }

            entry.id      = id;
            entries[slot] = entry;
            header.number_of_mail         = header.number_of_mail + 1;
            header.total_size_of_messages = header.total_size_of_messages +
                                            static_cast<uint32_t>(text.size());
            header.next_entry_id = id + 1;

            // The next free entry, as the console picks it.
            uint32_t next = capacity;
            for (uint32_t i = 0; i < capacity; i++) {
                if (entries[i].id == 0) {
                    next = i;
                    break;
                }
            }
            header.next_entry_offset = static_cast<uint32_t>(
                sizeof(wc24::MailListHeader) +
                (next == capacity ? capacity : next) * sizeof(wc24::MailListEntry));
            LOG("mail: %s, slot %u, %zu bytes, flag %08X, for app %08X", msg_path, slot,
                text.size(), entry.flag, entry.app_id);
            added.push_back({slot, id});
        }
    }
    if (added.empty()) return 0;
    if (mbx.size() != mbx_size) {
        LOG("mail: mailbox changed size, discarding");
        return 0;
    }
    std::memcpy(ctl.data(), &header, sizeof(header));
    LOG("mail: %zu message(s) added, %u mail in the box", added.size(), header.number_of_mail);

    if (!commit) {
        LOG("mail: dry run -- NAND not modified");
        return added.size();
    }

    // --- write both files back ---------------------------------------------
    //
    // Last point at which stopping is free.
    if (guard::StopRequested()) {
        LOG("mail: stopping before the write; nothing was modified");
        return 0;
    }

    // The mailbox goes first. Interrupted between the two, that leaves message
    // bodies nothing points at -- wasted space, but harmless. The other order
    // would leave the index referring to messages that are not there.
    {
        guard::CriticalSection critical;
        if (!guard::OpenJournal(wc24::kWc24RecvMbx, "wuc24_bak_recv_mbx.bin")) return 0;
        const bool ok =
            nand.WriteFile(wc24::kWc24RecvMbx, mbx.data(), static_cast<uint32_t>(mbx.size()));
        if (ok) nand.Flush();
        guard::CloseJournal();
        if (!ok) {
            LOG("mail: FAILED writing the mailbox -- inbox index left untouched");
            return 0;
        }
    }
    {
        guard::CriticalSection critical;
        if (!guard::OpenJournal(wc24::kWc24RecvCtl, "wuc24_bak_recv_ctl.bin")) return 0;
        const bool ok =
            nand.WriteFile(wc24::kWc24RecvCtl, ctl.data(), static_cast<uint32_t>(ctl.size()));
        if (ok) nand.Flush();
        guard::CloseJournal();
        if (!ok) {
            LOG("mail: FAILED writing the index; the mailbox holds orphaned messages");
            LOG("mail: restore both files from the SD backups");
            return 0;
        }
    }

    // --- read it straight back --------------------------------------------
    //
    // A write returning success is not proof it landed: these files may be
    // cached or rewritten by the console.
    std::vector<uint8_t> check;
    if (!nand.ReadFile(wc24::kWc24RecvCtl, check) || check.size() != ctl.size()) {
        LOG("mail: cannot read the index back to verify");
        return 0;
    }
    wc24::MailListHeader written;
    std::memcpy(&written, check.data(), sizeof(written));
    const auto *written_entries =
        reinterpret_cast<const wc24::MailListEntry *>(check.data() + sizeof(written));
    bool persisted = written.number_of_mail == header.number_of_mail &&
                     written.next_entry_id == header.next_entry_id;
    for (const auto &a : added) persisted = persisted && written_entries[a.slot].id == a.id;
    LOG("mail: readback -- number_of_mail=%u next_id=%u [%s]", written.number_of_mail,
        written.next_entry_id, persisted ? "PERSISTED" : "NOT PERSISTED");
    if (!persisted) {
        LOG("mail: the index did not keep our changes -- the console rejected or reverted them");
        return 0;
    }
    LOG("mail: delivered %zu message(s)", added.size());
    return added.size();
}



bool ReadOutbox(VwiiNand &nand, std::vector<Queued> &out) {
    out.clear();

    std::vector<uint8_t> ctl;
    if (!nand.ReadFile(wc24::kWc24SendCtl, ctl)) {
        LOG("outbox: cannot read the send index");
        return false;
    }
    const uint32_t capacity = wc24::MailEntryCount(ctl.size());
    if (capacity == 0) {
        LOG("outbox: send index is too small (%zu bytes)", ctl.size());
        return false;
    }

    wc24::MailListHeader header;
    std::memcpy(&header, ctl.data(), sizeof(header));
    if (header.magic != wc24::kMailListMagic) {
        LOG("outbox: bad send magic 0x%08X", header.magic);
        return false;
    }
    LOG("outbox: %u message(s) queued", header.number_of_mail);
    if (header.number_of_mail == 0) return true;

    std::vector<uint8_t> mbx;
    if (!nand.ReadFile(wc24::kWc24SendMbx, mbx)) {
        LOG("outbox: cannot read the send mailbox");
        return false;
    }

    const auto *entries =
        reinterpret_cast<const wc24::MailListEntry *>(ctl.data() + sizeof(header));

    vff::Image image(mbx);
    if (!image.ok()) {
        LOG("outbox: cannot mount the send mailbox");
        return false;
    }

    for (uint32_t i = 0; i < capacity; i++) {
        const wc24::MailListEntry &entry = entries[i];
        if (entry.id == 0) continue;

        // Outgoing messages use an 's' prefix where received ones use 'r'.
        char path[64];
        std::snprintf(path, sizeof(path), "mb/s%07u.msg", entry.id);

        std::vector<uint8_t> raw;
        if (!image.ReadFile(path, raw)) {
            LOG("outbox: slot %u claims %s but it is not there", i, path);
            continue;
        }

        // The file is NUL-padded to 32 bytes; msg_size is the real length.
        if (entry.msg_size > 0 && entry.msg_size <= raw.size()) raw.resize(entry.msg_size);

        Queued queued;
        queued.slot = i;
        queued.id   = entry.id;
        queued.text.assign(raw.begin(), raw.end());
        LOG("outbox: slot %u id %u, %zu bytes", i, entry.id, queued.text.size());
        out.push_back(std::move(queued));
    }
    return true;
}

bool ClearFromOutbox(VwiiNand &nand, const std::vector<Queued> &sent, bool commit) {
    if (sent.empty()) return true;

    std::vector<uint8_t> ctl;
    std::vector<uint8_t> mbx;
    if (!nand.ReadFile(wc24::kWc24SendCtl, ctl) || !nand.ReadFile(wc24::kWc24SendMbx, mbx)) {
        LOG("outbox: cannot re-read the send box to clear it");
        return false;
    }
    const size_t mbx_size = mbx.size();

    wc24::MailListHeader header;
    std::memcpy(&header, ctl.data(), sizeof(header));
    auto *entries = reinterpret_cast<wc24::MailListEntry *>(ctl.data() + sizeof(header));

    {
        vff::Image image(mbx);
        if (!image.ok()) {
            LOG("outbox: cannot mount the send mailbox to clear it");
            return false;
        }
        for (const Queued &q : sent) {
            char path[64];
            std::snprintf(path, sizeof(path), "mb/s%07u.msg", q.id);
            image.DeleteFile(path);

            // Mirrors how the console retires an entry: the slot and its id
            // both become the next ones to be reused.
            if (header.number_of_mail > 0) header.number_of_mail--;
            if (header.total_size_of_messages >= entries[q.slot].msg_size) {
                header.total_size_of_messages -= entries[q.slot].msg_size;
            }
            header.next_entry_id     = q.id;
            header.next_entry_offset = static_cast<uint32_t>(
                sizeof(wc24::MailListHeader) + q.slot * sizeof(wc24::MailListEntry));
            std::memset(&entries[q.slot], 0, sizeof(wc24::MailListEntry));
        }
    }
    std::memcpy(ctl.data(), &header, sizeof(header));

    if (mbx.size() != mbx_size) {
        LOG("outbox: mailbox changed size, not writing");
        return false;
    }
    LOG("outbox: %zu message(s) retired, %u still queued", sent.size(), header.number_of_mail);

    if (!commit) {
        LOG("outbox: dry run -- NAND not modified");
        return true;
    }

    // The server already has these messages, so the console must forget them or
    // it will send them again. That makes finishing more important than
    // stopping promptly -- hence no StopRequested() check here, only the
    // critical section that asks an exit to wait for us.
    {
        guard::CriticalSection critical;
        if (!guard::OpenJournal(wc24::kWc24SendMbx, "wuc24_bak_send_mbx.bin")) return false;
        const bool ok =
            nand.WriteFile(wc24::kWc24SendMbx, mbx.data(), static_cast<uint32_t>(mbx.size()));
        if (ok) nand.Flush();
        guard::CloseJournal();
        if (!ok) {
            LOG("outbox: FAILED writing the send mailbox");
            return false;
        }
    }
    {
        guard::CriticalSection critical;
        if (!guard::OpenJournal(wc24::kWc24SendCtl, "wuc24_bak_send_ctl.bin")) return false;
        const bool ok =
            nand.WriteFile(wc24::kWc24SendCtl, ctl.data(), static_cast<uint32_t>(ctl.size()));
        if (ok) nand.Flush();
        guard::CloseJournal();
        if (!ok) {
            LOG("outbox: FAILED writing the send index");
            return false;
        }
    }
    return true;
}

}  // namespace mail
