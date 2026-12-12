// mail_test.cpp — checks that a built message and its index fields agree.
//
// The console locates each header value with (length << 20) | offset into the
// stored message. This verifies that every span we record actually lands on
// the bytes it claims to -- the same check that decoded the format from a real
// console entry in the first place.
//
//   g++ -std=gnu++20 -fsanitize=address,undefined -I aroma/source -o /tmp/mail_test \
//       tools/mail_test.cpp aroma/source/mailmsg.cpp && /tmp/mail_test
#include <algorithm>
#include <cstdio>
#include <string>

#include "mail.h"

namespace {

int g_failures = 0;

void Check(bool condition, const std::string &what) {
    std::printf("  [%s] %s\n", condition ? " OK " : "FAIL", what.c_str());
    if (!condition) g_failures++;
}

// Mirrors wc24::PackField without pulling in the console headers.
uint32_t Pack(uint32_t offset, uint32_t length) {
    return (length << 20) | (offset & 0x000FFFFF);
}

// Resolves a packed field back to the bytes it points at.
std::string Resolve(const std::string &text, uint32_t packed) {
    const uint32_t offset = packed & 0x000FFFFF;
    const uint32_t length = packed >> 20;
    if (offset + length > text.size()) return "<out of range>";
    return text.substr(offset, length);
}

}  // namespace

// A channel message shaped like the Check Mii Out Channel's: addressed to an
// app, with a binary body and one attachment.
static void TestChannelEntry() {
    const std::string text =
        "Date: Sat, 05 Dec 2026 03:00:04 UTC\r\n"
        "From: w9999999900000000@rc24.xyz\r\n"
        "To: allusers@rc24.xyz\r\n"
        "Subject: \r\n"
        "MIME-Version: 1.0\r\n"
        "X-Wii-AppID: 3-48415041-3031\r\n"
        "X-Wii-Tag: 00000001\r\n"
        "X-Wii-Cmd: 00080001\r\n"
        "Content-Type: multipart/mixed; boundary=\"----=_B\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "------=_B\r\n"
        "Content-Type: application/octet-stream;\r\n name=a.bin\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "QUJD\r\n"
        "\r\n"
        "------=_B\r\n"
        "Content-Type: application/octet-stream;\r\n name=b.tpl\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "QUJDRA==\r\n"
        "\r\n"
        "------=_B--\r\n";
    wc24::MailListEntry e;
    std::string         problem;
    Check(mail::BuildEntry(text, true, e, problem), "a channel message is accepted");
    Check(e.flag == 0x0021122d, "channel mail flags");
    Check(e.app_id == 0x48415041 && e.app_group == 0x3031, "app id and group");
    Check(e.wii_cmd == 0x00080001 && e.tag == 1, "command and tag");
    Check(e.from_friend_code == 9999999900000000ULL, "Nintendo's sender number");
    Check(text.compare(e.packed_to & 0xFFFFF, e.packed_to >> 20, "allusers@rc24.xyz") == 0,
          "packed To points at its value");
    Check(text.compare(e.message_offset, 4, "QUJD") == 0 && e.message_length == 3,
          "the first part is the body");
    // Filing the first part as an attachment too left the vWii Menu on a black
    // screen, so the first part is only ever the body.
    Check(e.number_of_multipart_entries == 1 && e.multipart_content_types[0] == 0x30000 &&
              e.multipart_sizes[0] == 4 &&
              text.compare(e.multipart_entries[0].offset, 8, "QUJDRA==") == 0,
          "the second part is the first attachment");
    Check(e.always_0x80000000 == 0x80000000, "fixed field");

    // Plain mail for the message board.
    const std::string plain =
        "From: w1234567890123456@rc24.xyz\r\n"
        "To: w0000000000000001@rc24.xyz\r\n"
        "Subject: Hi\r\n"
        "Content-Type: text/plain; charset=us-ascii\r\n"
        "\r\n"
        "Hello\r\n";
    Check(mail::BuildEntry(plain, false, e, problem), "plain mail is accepted");
    Check(e.flag == 0x00200222 && e.app_id == 0 && e.wii_cmd == 0x44001,
          "plain mail goes to the message board");
    Check(plain.compare(e.packed_charset & 0xFFFFF, e.packed_charset >> 20, "us-ascii") == 0,
          "packed charset");

    Check(!mail::BuildEntry("From: x\r\n\r\n", false, e, problem), "a message without To is refused");
    for (size_t n = 0; n < text.size(); n++) mail::BuildEntry(text.substr(0, n), true, e, problem);
    Check(true, "every truncated message is handled");
}

static void TestContestBanner() {
    const std::string start =
        "--bundle\r\nContent-Type: text/plain\r\n\r\npreamble\r\n"
        "--bundle\r\nContent-Type: message/rfc822\r\n\r\n"
        "X-Wii-AppID: 3-48415041-3031\r\nX-Wii-Cmd: 00080001\r\n"
        "Content-Type: multipart/mixed; boundary=\"contest\"\r\n\r\n"
        "--contest\r\n"
        "Content-Disposition: attachment; filename=\"con_detail1.bin\"\r\n"
        "Content-Transfer-Encoding: base64\r\n\r\n";
    const std::string details =
        "Q0QAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABDRACIAAAAAAAA\r\n"
        "AAAAAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\r\n"
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\r\n"
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
    const std::string image_start = "\r\n--contest\r\n"
        "Content-Disposition: attachment; filename=\"thumbnail_1.tpl\"\r\n"
        "Content-Transfer-Encoding: base64\r\n\r\n";
    const std::string end = "\r\n--contest--\r\n--bundle--\r\n";
    const auto make_bundle = [&](const std::string &contest, const std::string &image) {
        std::string text = start + contest;
        if (!image.empty()) text += image_start + image;
        text += end;
        return std::vector<uint8_t>(text.begin(), text.end());
    };
    std::vector<uint8_t> storage;
    const std::string image(0x4800 / 3 * 4, 'A');
    Check(mail::BuildContestBanner(make_bundle(details, image), storage),
          "the contest details and thumbnail are built into storage.bin");
    const std::vector<uint8_t> header = {
        0, 0, 0, 1, 0, 0, 0, 0xa8, 0xc8, 0x5d, 0x1c, 0x55,
        0, 0, 0x48, 0, 0x1d, 0xce, 0xb8, 0x7a,
    };
    Check(storage.size() == 0x8000 && std::equal(header.begin(), header.end(), storage.begin()) &&
              storage[0x20] == 'C' && storage[0x21] == 'D' && storage[0x220] == 0,
          "the storage header contains big-endian sizes and CRCs at the expected offsets");
    Check(!mail::BuildContestBanner(make_bundle(details, image.substr(4)), storage),
          "a short contest thumbnail is refused");
    Check(!mail::BuildContestBanner(make_bundle(details, image + "AAAA"), storage),
          "an oversized contest thumbnail is refused");
    Check(!mail::BuildContestBanner(make_bundle(details, "?" + image.substr(1)), storage),
          "invalid base64 cannot produce a banner");
    Check(!mail::BuildContestBanner(make_bundle(details, ""), storage),
          "an advertised thumbnail cannot be omitted");
    std::string without_image = details;
    without_image.replace(without_image.find("AAAAAg"), 6, "AAAAAA");
    Check(mail::BuildContestBanner(make_bundle(without_image, ""), storage) &&
              storage.size() == 0x8000 &&
              std::all_of(storage.begin() + 12, storage.begin() + 20,
                          [](uint8_t byte) { return byte == 0; }),
          "a contest without a thumbnail has zero image size and CRC");
}

int main() {
    mail::Message msg;
    msg.from     = "w0000000000000000@rc24.xyz";
    msg.to       = "w1234567890123456@rc24.xyz";
    msg.subject  = "Wii Message";
    msg.alt_name = "wuc24";
    msg.body     = "Hello from wuc24.\nSecond line.\n";

    mail::FieldSpans  spans;
    const std::string text = mail::BuildMessage(msg, 17, 0x0018FDEF28C70E57ULL, 66587943, spans);

    std::printf("built %zu bytes\n\n--- message ---\n%s\n--- end ---\n\n", text.size(),
                text.c_str());

    std::printf("1. every packed field resolves to exactly its value\n");
    Check(Resolve(text, Pack(spans.from_offset, spans.from_length)) == msg.from,
          "packed_from -> the From address");
    Check(Resolve(text, Pack(spans.to_offset, spans.to_length)) == msg.to,
          "packed_to -> the To address");
    Check(Resolve(text, Pack(spans.subject_offset, spans.subject_length)) == msg.subject,
          "packed_subject -> the Subject");
    Check(Resolve(text, Pack(spans.charset_offset, spans.charset_length)) == "utf-8",
          "packed_charset -> the charset, value only (received form)");
    // The body span deliberately covers the text AND the blank lines that
    // follow it, up to the closing boundary -- that is what the real entry
    // does (message_length 46 for a 38-character line).
    Check(text.substr(spans.body_offset, spans.body_length).rfind("Hello from wuc24.", 0) == 0,
          "message_offset -> the start of the body text");
    Check(text.substr(spans.body_offset, spans.body_length).find("Second line.") !=
              std::string::npos,
          "message_length covers the whole body");

    std::printf("\n2. structure the message board relies on\n");
    Check(text.rfind("From: ", 0) == 0, "starts at From: -- received mail has no Date: header");
    Check(text.find("Date:") == std::string::npos, "no Date: header at all");
    Check(text.find("multipart/mixed; boundary=") != std::string::npos, "is multipart/mixed");
    Check(text.find("Content-Description: wiimail") != std::string::npos,
          "text part is marked as the wiimail body");
    Check(text.find("Content-Transfer-Encoding") == std::string::npos,
          "no Content-Transfer-Encoding, matching received mail");
    Check(text.find("MIME-Version: 1.0") != std::string::npos, "declares MIME");
    Check(text.compare(spans.mime_offset, 2, "--") == 0,
          "header_len points at the first boundary line");
    Check(text.substr(text.size() - 2) == "--", "ends with the closing boundary");
    Check(text.find("X-Wii-AltName: ") != std::string::npos, "carries the display name");
    // "wuc24" as UTF-16BE base64.
    Check(text.find("X-Wii-AltName: AHcAdQBjADIANA==") != std::string::npos,
          "display name is base64 of UTF-16BE");

    std::printf("\n3. offsets stay in range and in header order\n");
    Check(spans.from_offset < spans.to_offset, "From precedes To");
    Check(spans.to_offset < spans.subject_offset, "To precedes Subject");
    Check(spans.subject_offset < spans.mime_offset, "Subject precedes the MIME body");
    Check(spans.mime_offset < spans.charset_offset, "boundary precedes the part charset");
    Check(spans.charset_offset < spans.body_offset, "charset precedes the body");
    Check(spans.body_offset + spans.body_length < text.size(),
          "body stops before the closing boundary");
    Check(Pack(spans.body_offset, spans.body_length) >> 20 == spans.body_length,
          "lengths survive packing");

    std::printf("\n4. awkward inputs\n");
    {
        mail::Message empty;
        empty.from = "a@b";
        empty.to   = "c@d";
        mail::FieldSpans s2;
        const std::string t2 = mail::BuildMessage(empty, 0, 0, 0, s2);
        Check(s2.subject_length == 0, "empty subject gives a zero-length span");
        Check(t2.find("X-Wii-AltName") == std::string::npos,
              "no display name means no AltName header");
        Check(s2.body_offset <= t2.size(), "empty body offset is still in range");
    }
    {
        mail::Message long_msg;
        long_msg.from    = "a@b";
        long_msg.to      = "c@d";
        long_msg.subject = std::string(200, 'S');
        long_msg.body    = std::string(5000, 'B');
        mail::FieldSpans s3;
        const std::string t3 = mail::BuildMessage(long_msg, 1, 0, 0, s3);
        Check(t3.substr(s3.subject_offset, s3.subject_length) == long_msg.subject,
              "a 200-char subject still resolves");
        Check(t3.substr(s3.body_offset, s3.body_length).rfind(long_msg.body, 0) == 0,
              "a 5000-byte body still resolves");
        Check(s3.body_offset < (1u << 20), "offsets fit the 20-bit field");
    }

    std::printf("\n5. AnalyseMessage agrees with BuildMessage\n");
    {
        // Anything we build must parse back to the same spans, since fetched
        // mail is indexed by parsing rather than by construction.
        mail::FieldSpans parsed;
        Check(mail::AnalyseMessage(text, parsed), "parsed a message we built");
        Check(parsed.from_offset == spans.from_offset &&
                  parsed.from_length == spans.from_length, "From span round-trips");
        Check(parsed.to_offset == spans.to_offset &&
                  parsed.to_length == spans.to_length, "To span round-trips");
        Check(parsed.subject_offset == spans.subject_offset &&
                  parsed.subject_length == spans.subject_length, "Subject span round-trips");
        Check(parsed.charset_offset == spans.charset_offset &&
                  parsed.charset_length == spans.charset_length, "charset span round-trips");
        Check(parsed.mime_offset == spans.mime_offset, "header_len round-trips");
        Check(parsed.body_offset == spans.body_offset, "body offset round-trips");
        Check(parsed.body_length == spans.body_length, "body length round-trips");
    }

    std::printf("\n6. date rendering (minutes since 1900)\n");
    {
        struct Case { uint32_t minutes; const char *expect; };
        // Cross-checked against Python: (datetime - 1900-01-01) in minutes.
        const Case cases[] = {
            {0,        "01 Jan 1900 00:00:00 -0000"},
            {525600,   "01 Jan 1901 00:00:00 -0000"},   // 365 days
            {52596000, "02 Jan 2000 00:00:00 -0000"},   // 1900 was not a leap year
            {66587943, "09 Aug 2026 15:03:00 -0000"},   // the captured entry's timestamp
        };
        for (const auto &c : cases) {
            const std::string got = mail::FormatDate(c.minutes);
            Check(got == c.expect, std::string(c.expect) + "  (got " + got + ")");
        }
    }

    std::printf("\n7. splitting a bundle of messages\n");
    {
        // The shape of a real download list bundle: filler, then one part per
        // message, each with a multipart body and boundary of its own.
        const std::string first =
            "From: a\r\nContent-Type: multipart/mixed; boundary=\"----=_One\"\r\n\r\n"
            "------=_One\r\nContent-Type: text/plain\r\n\r\nhi\r\n\r\n------=_One--\r\n";
        const std::string second = "From: b\r\n\r\nbye\r\n";
        const std::string part   = "\r\nContent-Type: text/plain\r\n\r\n";
        const std::string bundle = "--Outer/1" + part + "This part is ignored.\r\n\r\n" +
                                   "--Outer/1" + part + first + "\r\n" + "--Outer/1" + part +
                                   second + "\r\n--Outer/1--\r\n";

        std::string              preamble;
        std::vector<std::string> messages;
        Check(mail::SplitBundle(bundle, preamble, messages), "bundle accepted");
        Check(preamble.find("ignored") != std::string::npos, "filler is kept apart");
        Check(messages.size() == 2, "two messages found");
        Check(messages.size() == 2 && messages[0] == first && messages[1] == second,
              "messages come out unchanged");
        Check(!mail::SplitBundle("<html>404</html>", preamble, messages) && messages.empty(),
              "something else is refused");
        for (size_t n = 0; n < bundle.size(); n++) {
            mail::SplitBundle(bundle.substr(0, n), preamble, messages);
        }
        Check(true, "every truncation handled cleanly");
    }

    TestChannelEntry();
    TestContestBanner();

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "ALL CHECKS PASSED" : "FAILURES",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
