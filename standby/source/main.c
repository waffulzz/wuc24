#include <string.h>
#include <wafel/ios/prsh.h>
#include <wafel/ios/svc.h>
#include <wafel/ios/thread.h>
#include <wafel/services/fsa.h>

#ifdef WUC24_QUEUE_HOST
#include "queue.h"
#include "seen.h"
#ifdef WUC24_QUEUE_ALL
#include "dns.h"
static u32 queue_peer;
#define QUEUE_BATCH_LIMIT 64
#define QUEUE_CURSOR_PATH SD_MOUNT "/wuc24-standby-all-cursor.bin"
#else
#define QUEUE_BATCH_LIMIT 3
#define QUEUE_CURSOR_PATH SD_MOUNT "/wuc24-standby-queue-cursor.bin"
#endif
static char queue_request[910];
static struct {
    u32 magic;
    u32 identity;
    u32 next;
} queue_cursor ALIGNED(64);
static size_t queue_matches;
static bool queue_saved;
// The server or DNS gave a definite no, so asking again this wake is pointless.
static bool queue_refused;
// The server said the file is the one we already have.
static bool queue_unchanged;
// The Last-Modified date of the current file, or empty.
static char queue_date[WUC24_DATE_SIZE];
static wuc24_seen queue_seen ALIGNED(64);
#define QUEUE_SEEN_PATH SD_MOUNT "/" WUC24_SEEN_FILE
// When the current file's last byte arrived, before it was saved to SD.
static u32 queue_received_us;
#define QUEUE_CURSOR_MAGIC 0x57554331u
#endif

#define SMC_TIMER_WAKE 0x00020000u
#define SD_MOUNT "/vol/wuc24_standby_sd"
#define SOCKET_CREATE 0x11
#define SOCKET_CLOSE 0x03

#if defined(WUC24_CONNECT_IPV4) || defined(WUC24_PROBE_ECO_WINDOW) || defined(WUC24_HOLD_SECONDS)
LINKABLE u32 iosGetTimestamp(void);
#endif

#if defined(WUC24_CONNECT_IPV4) || defined(WUC24_PROBE_VWII) || defined(WUC24_PROBE_ECO_WINDOW) || \
    defined(WUC24_HOLD_SECONDS)
static void write_hex(char *output, u32 value)
{
    static const char digits[] = "0123456789abcdef";
    for (unsigned index = 0; index < 8; ++index)
        output[index] = digits[(value >> (28 - 4 * index)) & 15];
}
#endif

#ifdef WUC24_CONNECT_IPV4
#define SOCKET_CONNECT 0x04
#if defined(WUC24_CONNECT_FORECAST) || defined(WUC24_CONNECT_NEWS) || defined(WUC24_QUEUE_HOST)
#define CONNECT_PORT 80
#else
#define CONNECT_PORT 48124
#endif
#ifdef WUC24_QUEUE_HOST
// Long enough for a lost packet to be sent again.
#define CONNECT_TIMEOUT_US 6000000
#define DOWNLOAD_TRIES 3
#else
#define CONNECT_TIMEOUT_US 2000000
#endif
#define CONNECT_TIMEOUT_MESSAGE 1
#define SOCKET_RECEIVE 0x0c
#define SOCKET_SEND 0x0e
#define SOCKET_DONT_WAIT 0x0020
#define SOCKET_WOULD_BLOCK 0xfff50006u
#define RECEIVE_POLL_MS 25
#define RECEIVE_WAITS (10000 / RECEIVE_POLL_MS)
#if defined(WUC24_CONNECT_NEWS) || defined(WUC24_QUEUE_HOST)
#define HTTP_RESPONSE_LIMIT (256 * 1024)
#else
#define HTTP_RESPONSE_LIMIT (16 * 1024)
#endif

LINKABLE int iosIoctlAsync(int fd, u32 command, void *input, u32 input_size,
                           void *output, u32 output_size, int queue, ipcmessage *reply);

static bool write_marker(const char *path);
static bool write_sd_file(const char *path, void *data, u32 size);
static bool connection_attempted;

static void record_interfaces(bool timer_wake, unsigned sample, int fd,
                              const int results[2], const u16 statuses[2])
{
    char report[] ALIGNED(32) =
        "sample=00000000\nopen=00000000\n"
        "if0_result=00000000 if0_status=00000000\n"
        "if1_result=00000000 if1_status=00000000\n";
    char *field = report + sizeof("sample=") - 1;
    write_hex(field, sample);
    field += sizeof("00000000\nopen=") - 1;
    write_hex(field, (u32)fd);
    field += sizeof("00000000\nif0_result=") - 1;
    write_hex(field, (u32)results[0]);
    field += sizeof("00000000 if0_status=") - 1;
    write_hex(field, statuses[0]);
    field += sizeof("00000000\nif1_result=") - 1;
    write_hex(field, (u32)results[1]);
    field += sizeof("00000000 if1_status=") - 1;
    write_hex(field, statuses[1]);
    write_sd_file(timer_wake ? SD_MOUNT "/wuc24-standby-eco-window.txt"
                             : SD_MOUNT "/wuc24-standby-normal-window.txt",
                  report, sizeof(report) - 1);
}

static bool wait_for_interface(bool timer_wake)
{
    char device[] = "/dev/net/ifmgr/ncl";
    u16 *buffer = iosAllocAligned(0xCAFF, 64, 32);
    if (!buffer) return false;

    bool ready = false;
    int fd = -1;
    int results[2] = {-1, -1};
    u16 statuses[2] = {0xffff, 0xffff};
    unsigned limit = timer_wake ? 120 : 48;
    for (unsigned attempt = 0; attempt < limit; ++attempt) {
        if (fd < 0) fd = iosOpen(device, 0);
        if (fd >= 0) {
            for (u16 interface = 0; interface < 2; ++interface) {
                buffer[0] = interface;
                u16 *status = buffer + 16;
                results[interface] = iosIoctl(fd, 0x14, buffer, 2, status, 8);
                if (results[interface] == 0) {
                    statuses[interface] = status[2];
                    if (status[2] == 1) ready = true;
                }
            }
        }
#ifdef WUC24_QUEUE_ALL
        if (attempt + 1 == limit)
#else
        if (ready || attempt % 12 == 0 || attempt + 1 == limit)
#endif
            record_interfaces(timer_wake, attempt + 1, fd, results, statuses);
        if (ready || attempt + 1 == limit || msleep(250) < 0) break;
    }
    if (fd >= 0) iosClose(fd);
    iosFree(0xCAFF, buffer);
    return ready;
}

static void record_connection(bool submission_failed, u32 result)
{
#ifdef WUC24_QUEUE_ALL
    // Every SD write mounts the card, which adds up over a long list.
    if (!submission_failed && result == 0) return;
#endif
    char status[] ALIGNED(32) = "submit_failed=0 result=0x00000000\n";
    status[14] = submission_failed ? '1' : '0';
    write_hex(status + sizeof(status) - 10, result);
    write_sd_file(result == 0 ? SD_MOUNT "/wuc24-standby-connect.txt"
                             : SD_MOUNT "/wuc24-standby-connect-failed.txt",
                  status, sizeof(status) - 1);
}

static bool header_is(const char *field, size_t size, const char *name)
{
    if (size != strlen(name)) return false;
    for (size_t index = 0; index < size; ++index) {
        char character = field[index];
        if (character >= 'A' && character <= 'Z') character += 'a' - 'A';
        if (character != name[index]) return false;
    }
    return true;
}

// Returns 0 for an incomplete header and -1 for an unsupported response.
static int http_body_offset(const char *response, size_t size, size_t *body_size)
{
    size_t end = 0;
    while (end + 4 <= size && memcmp(response + end, "\r\n\r\n", 4)) ++end;
    if (end + 4 > size) return 0;
#ifdef WUC24_QUEUE_HOST
    if (end >= 12 && !memcmp(response, "HTTP/1.", 7) && !memcmp(response + 8, " 304", 4)) {
        queue_unchanged = true;
        return -1;
    }
    wuc24_last_modified(response, end + 2, queue_date);
#endif
    if (end < 13 || memcmp(response, "HTTP/1.", 7) ||
        (response[7] != '0' && response[7] != '1') || memcmp(response + 8, " 200 ", 5))
        return -1;

    bool length_found = false;
    for (size_t line = 0; line < end;) {
        size_t next = line;
        while (next < end && memcmp(response + next, "\r\n", 2)) ++next;
        const char *key = response + line;
        const char *value = memchr(key, ':', next - line);
        if (line != 0 && value && header_is(key, value - key, "transfer-encoding")) return -1;
        if (line != 0 && value && header_is(key, value - key, "content-length")) {
            if (length_found) return -1;
            ++value;
            const char *line_end = response + next;
            while (value < line_end && (*value == ' ' || *value == '\t')) ++value;
            while (value < line_end && (line_end[-1] == ' ' || line_end[-1] == '\t')) --line_end;
            if (value == line_end) return -1;
            size_t length = 0;
            for (; value < line_end; ++value) {
                if (*value < '0' || *value > '9') return -1;
                length = length * 10 + (unsigned)(*value - '0');
                if (length > HTTP_RESPONSE_LIMIT) return -1;
            }
            *body_size = length;
            length_found = true;
        }
        line = next + 2;
    }
    if (!length_found || *body_size == 0 || *body_size > HTTP_RESPONSE_LIMIT - (end + 4))
        return -1;
    return (int)(end + 4);
}

#ifdef WUC24_QUEUE_HOST
// Appends a magic number, the body size and its FNV-1a hash, so the importer can
// tell a complete file from one the end of a wake cut short. The response limit
// counts the HTTP header, which is longer than the seal, so there is room.
// The reader is Unseal() in aroma/source/standby.cpp.
#define RESPONSE_SEAL_MAGIC 0x57554353u
static size_t seal_response(char *body, size_t size)
{
    u32 hash = 2166136261u;
    for (size_t i = 0; i < size; ++i) hash = (hash ^ (u8)body[i]) * 16777619u;
    const u32 seal[3] = {RESPONSE_SEAL_MAGIC, (u32)size, hash};
    memcpy(body + size, seal, sizeof(seal));
    return size + sizeof(seal);
}
#endif

static void probe_http(int fd, int socket)
{
    if (!iosIoctlv) return;
#ifdef WUC24_QUEUE_HOST
    const char *request = queue_request;
#elif defined(WUC24_CONNECT_NEWS)
    static const char request[] =
        "GET /v2/1/049/news.bin.00 HTTP/1.0\r\n"
        "Host: news.wiilink.ca\r\nConnection: close\r\n\r\n";
#elif defined(WUC24_CONNECT_FORECAST)
    static const char request[] =
        "GET ///1/049/short.bin HTTP/1.0\r\n"
        "Host: fore.wiilink24.com\r\nConnection: close\r\n\r\n";
#else
    static const char request[] =
        "GET /wuc24-standby-probe HTTP/1.0\r\n"
        "Host: wuc24-probe\r\nConnection: close\r\n\r\n";
#endif
    const size_t request_size = strlen(request);
    const u32 start_us = iosGetTimestamp ? iosGetTimestamp() : 0;
    struct {
        IOSVec vectors[4];
        u32 input[2] ALIGNED(64);
        char data[1024] ALIGNED(64);
        char received[HTTP_RESPONSE_LIMIT] ALIGNED(64);
    } *ipc = iosAllocAligned(0xCAFF, sizeof(*ipc), 64);
    if (!ipc) {
        write_marker(SD_MOUNT "/wuc24-standby-fetch-no-memory.txt");
        return;
    }

    memset(ipc, 0, sizeof(*ipc));
    ipc->input[0] = (u32)socket;
    ipc->input[1] = SOCKET_DONT_WAIT;
    ipc->vectors[0].ptr = ipc->input;
    ipc->vectors[0].len = sizeof(ipc->input);
    ipc->vectors[1].ptr = ipc->data;

    size_t sent = 0;
    for (unsigned attempt = 0; attempt < 8 && sent < request_size; ++attempt) {
        size_t remaining = request_size - sent;
        memcpy(ipc->data, request + sent, remaining);
        ipc->vectors[1].len = remaining;
        int count = iosIoctlv(fd, SOCKET_SEND, 4, 0, ipc->vectors);
        if ((u32)count == SOCKET_WOULD_BLOCK) {
            if (msleep(125) < 0) break;
        } else if (count <= 0 || (size_t)count > remaining) {
            break;
        } else {
            sent += (size_t)count;
        }
    }

    size_t received_size = 0;
    size_t body_size = 0;
    int body_offset = 0;
    unsigned waits = 0;
    int last_read = 0;
    if (sent == request_size) {
        for (unsigned attempt = 0; attempt < 1024; ++attempt) {
            ipc->vectors[1].len = sizeof(ipc->data);
            int count = iosIoctlv(fd, SOCKET_RECEIVE, 1, 3, ipc->vectors);
            last_read = count;
            if ((u32)count == SOCKET_WOULD_BLOCK) {
                if (++waits > RECEIVE_WAITS || msleep(RECEIVE_POLL_MS) < 0) break;
            } else if (count <= 0 || (size_t)count > sizeof(ipc->data) ||
                       (size_t)count > sizeof(ipc->received) - received_size) {
                break;
            } else {
                memcpy(ipc->received + received_size, ipc->data, (size_t)count);
                received_size += (size_t)count;
                if (body_offset == 0)
                    body_offset = http_body_offset(ipc->received, received_size, &body_size);
                if (body_offset < 0 ||
                    (body_offset > 0 && received_size >= (size_t)body_offset + body_size)) break;
            }
        }
    }

#ifdef WUC24_QUEUE_HOST
    if (body_offset < 0 && !queue_unchanged) queue_refused = true;
#endif
    if (body_offset > 0 && received_size == (size_t)body_offset + body_size) {
        // Move the payload to the aligned start before passing it to FSA.
        memmove(ipc->received, ipc->received + body_offset, body_size);
#ifdef WUC24_QUEUE_HOST
        char path[] = SD_MOUNT "/wuc24-standby-cache-00000000-00000000.bin";
        char *identity = path + sizeof(SD_MOUNT "/wuc24-standby-cache-") - 1;
        write_hex(identity, queue_cursor.identity);
        write_hex(identity + 9, queue_cursor.next);
        queue_received_us = iosGetTimestamp ? iosGetTimestamp() : 0;
        queue_saved = write_sd_file(path, ipc->received,
                                    seal_response(ipc->received, body_size));
#elif defined(WUC24_CONNECT_NEWS)
        write_sd_file(SD_MOUNT "/wuc24-standby-news.00.bin", ipc->received, body_size);
#elif defined(WUC24_CONNECT_FORECAST)
        write_sd_file(SD_MOUNT "/wuc24-standby-forecast-short.bin", ipc->received, body_size);
#else
        static const char fixture[] = "wuc24 standby OK!\n";
        if (body_size == sizeof(fixture) - 1 && !memcmp(ipc->received, fixture, body_size))
            write_sd_file(SD_MOUNT "/wuc24-standby-http.txt", ipc->received, body_size);
#endif
#ifdef WUC24_QUEUE_HOST
    } else if (queue_unchanged) {
        queue_received_us = iosGetTimestamp ? iosGetTimestamp() : 0;
#endif
    } else {
        char report[] ALIGNED(64) =
            "start_us=00000000\nend_us=00000000\nlast_read=00000000\nwould_block=00000000\n"
            "received=00000000\nbody_offset=00000000\nbody_size=00000000\n";
        char *field = report + sizeof("start_us=") - 1;
        write_hex(field, start_us);
        field += sizeof("00000000\nend_us=") - 1;
        write_hex(field, iosGetTimestamp ? iosGetTimestamp() : 0);
        field += sizeof("00000000\nlast_read=") - 1;
        write_hex(field, (u32)last_read);
        field += sizeof("00000000\nwould_block=") - 1;
        write_hex(field, waits);
        field += sizeof("00000000\nreceived=") - 1;
        write_hex(field, (u32)received_size);
        field += sizeof("00000000\nbody_offset=") - 1;
        write_hex(field, (u32)body_offset);
        field += sizeof("00000000\nbody_size=") - 1;
        write_hex(field, (u32)body_size);
        write_sd_file(sent == request_size ? SD_MOUNT "/wuc24-standby-fetch-recv-detail.txt"
                                          : SD_MOUNT "/wuc24-standby-fetch-send-detail.txt",
                      report, sizeof(report) - 1);
    }
    iosFree(0xCAFF, ipc);
}

static void probe_connection(int fd, int socket, u32 *request)
{
    if (!iosIoctlAsync || !iosCreateMessageQueue || !iosReceiveMessage ||
        !iosDestroyMessageQueue || !iosCreateTimer || !iosDestroyTimer)
        return;

    ipcmessage reply ALIGNED(32) = {0};
    u32 messages[2];
    int queue = iosCreateMessageQueue(messages, 2);
    if (queue < 0) return;

    int timer = iosCreateTimer(CONNECT_TIMEOUT_US, 0, queue, CONNECT_TIMEOUT_MESSAGE);
    if (timer >= 0) {
        // Socket descriptor, big-endian sockaddr_in, then address size.
        request[0] = (u32)socket;
        request[1] = (2u << 16) | CONNECT_PORT;
#ifdef WUC24_QUEUE_ALL
        request[2] = queue_peer;
#else
        request[2] = WUC24_CONNECT_IPV4;
#endif
        request[3] = 0;
        request[4] = 0;
        request[5] = 16;
        int submitted = iosIoctlAsync(fd, SOCKET_CONNECT, request, 24, NULL, 0, queue, &reply);
        if (submitted >= 0) {
            ipcmessage *message = NULL;
            iosReceiveMessage(queue, &message, 0);
            if (message == &reply) {
                record_connection(false, reply.result);
                if (reply.result == 0) probe_http(fd, socket);
            } else {
                write_marker(SD_MOUNT "/wuc24-standby-connect-timeout.txt");
                // This detached worker owns the request until IOSU replies.
                // No further work is started and Eco shutdown can proceed.
                while (message != &reply) {
                    if (iosReceiveMessage(queue, &message, 0) < 0) msleep(250);
                }
            }
        } else {
            record_connection(true, (u32)submitted);
        }
        iosDestroyTimer(timer);
    }
    iosDestroyMessageQueue(queue);
}
#endif

#ifdef WUC24_HOLD_SECONDS
// The Eco daemon in IOS-ACP counts its users and asks MCP for standby once
// the count reaches zero. The stock Eco application takes one reference and
// drops it when its work is done. Holding another keeps this wake running.
// The count lives in RAM, so it is gone after the console sleeps.
#define EMD_SERVICE 1
#define EMD_ACQUIRE 2
#define EMD_RELEASE 3
// Leave time for the Eco application to take its own reference, so ours is
// never the one whose release ends the wake before the application starts.
#define HOLD_MINIMUM_US 60000000u
#define HOLD_GIVE_UP_US 45000000u
// The first version opened /dev/emd from the start of MCP startup, four times
// a second. The daemon never appeared and the console stuck awake. One open at
// 20 seconds worked on hardware, so stay out of the way until then.
#define HOLD_START_US 20000000u
#define HOLD_RETRY_MS 2000
#define MCP_REQUEST_STANDBY 0x66
#define FALLBACK_SLEEP_SECONDS 3600

static u32 hold_stack[1024] ALIGNED(32);
static volatile bool hold_worker_done;
static volatile int hold_open = -1;
static volatile int hold_ipc = -1;
static volatile u32 hold_result = 0xffffffffu;
static volatile u32 hold_acquired_us;

static bool emd_call(int fd, u32 command)
{
    struct {
        IOSVec vectors[2];
        u32 response[32] ALIGNED(64);
        u32 request[32] ALIGNED(64);
    } *ipc = iosAllocAligned(0xCAFF, sizeof(*ipc), 64);
    if (!ipc) return false;

    memset(ipc, 0, sizeof(*ipc));
    ipc->response[0] = 0xffffffffu;
    ipc->request[0] = 1;
    ipc->request[1] = EMD_SERVICE;
    ipc->request[3] = command;
    ipc->vectors[0].ptr = ipc->response;
    ipc->vectors[0].len = sizeof(ipc->response);
    ipc->vectors[1].ptr = ipc->request;
    ipc->vectors[1].len = sizeof(ipc->request);
    hold_ipc = iosIoctlv(fd, 0, 1, 1, ipc->vectors);
    hold_result = ipc->response[0];
    const bool ok = hold_ipc >= 0 && (int)hold_result >= 0;
    iosFree(0xCAFF, ipc);
    return ok;
}

// The same request the daemon sends once its count reaches zero.
static void request_standby(void)
{
    char device[] = "/dev/mcp";
    u32 *request = iosAllocAligned(0xCAFF, 64, 64);
    if (!request) return;
    int fd = iosOpen(device, 0);
    if (fd >= 0) {
        request[0] = 4;
        request[1] = 0;
        request[2] = FALLBACK_SLEEP_SECONDS;
        iosIoctl(fd, MCP_REQUEST_STANDBY, request, 12, NULL, 0);
        iosClose(fd);
    }
    iosFree(0xCAFF, request);
}

// Runs apart from the worker, so a stuck download or SD write cannot keep
// the console awake past the limit.
static u32 hold_thread(void *argument)
{
    (void)argument;
    char device[] = "/dev/emd";
    int fd = -1;
    while (iosGetTimestamp() < HOLD_START_US) msleep(250);
    for (;;) {
        if (iosGetTimestamp() > HOLD_GIVE_UP_US) {
            if (fd >= 0) iosClose(fd);
            return 0;
        }
        // The daemon refuses the request until it has settled on Eco mode.
        if (fd < 0) hold_open = fd = iosOpen(device, 0);
        if (fd >= 0 && emd_call(fd, EMD_ACQUIRE)) break;
        msleep(HOLD_RETRY_MS);
    }
    hold_acquired_us = iosGetTimestamp();

    while (iosGetTimestamp() < WUC24_HOLD_SECONDS * 1000000u &&
           (!hold_worker_done || iosGetTimestamp() < HOLD_MINIMUM_US))
        msleep(250);

    bool released = false;
    for (unsigned attempt = 0; attempt < 20 && !released; ++attempt) {
        released = emd_call(fd, EMD_RELEASE);
        if (!released) msleep(250);
    }
    iosClose(fd);

    // A normal release ends the wake, and this thread with it. If the console
    // is still running well after that, ask MCP for standby directly.
    if (released) msleep(30000);
    request_standby();
    return 0;
}

static void start_hold(void)
{
    if (!iosGetTimestamp || !iosIoctlv) return;
    int thread = iosCreateThread(hold_thread, NULL, hold_stack + 1024,
                                 sizeof(hold_stack), 0x78, 1);
    if (thread >= 0) iosStartThread(thread);
}
#endif

static u32 stack[2048] ALIGNED(32);
static char marker[] ALIGNED(32) = "WiiConnect24 IOSU probe reached MCP\n";
static char fsa_device[] = "/dev/fsa";

static bool can_open_tcp_socket(void)
{
    char device[] = "/dev/socket";
    int fd = iosOpen(device, 0);
    if (fd < 0) return false;

    // IOSU expects AF_INET, SOCK_STREAM, and IPPROTO_TCP as three words.
    u32 *request = iosAllocAligned(0xCAFF, 32, 32);
    bool ready = false;
    if (request) {
        request[0] = 2;
        request[1] = 1;
        request[2] = 6;
        int socket = iosIoctl(fd, SOCKET_CREATE, request, 12, NULL, 0);
        if (socket >= 0) {
#ifdef WUC24_CONNECT_IPV4
            if (!connection_attempted) {
                connection_attempted = true;
                if (wait_for_interface(true)) {
#ifndef WUC24_QUEUE_ALL
                    write_marker(SD_MOUNT "/wuc24-standby-link-ready.txt");
#endif
                    probe_connection(fd, socket, request);
                } else {
                    write_marker(SD_MOUNT "/wuc24-standby-link-unavailable.txt");
                }
            }
#endif
            request[0] = (u32)socket;
            ready = iosIoctl(fd, SOCKET_CLOSE, request, 4, NULL, 0) >= 0;
        }
        iosFree(0xCAFF, request);
    }
    iosClose(fd);
    return ready;
}

// Set while the downloader keeps the card mounted. Only its thread uses the card.
static int sd_session = -1;

static int sd_acquire(void)
{
    if (sd_session >= 0) return sd_session;
    // Own the handle we close. Stroopwafel's FSA_Open calls an MCP internal.
    int fd = iosOpen(fsa_device, 0);
    if (fd < 0) return -1;
    if (FSA_Mount(fd, "/dev/sdcard01", SD_MOUNT, 0, NULL, 0) < 0) {
        iosClose(fd);
        return -1;
    }
    return fd;
}

static void sd_release(int fd)
{
    if (fd < 0 || fd == sd_session) return;
    FSA_Unmount(fd, SD_MOUNT, 0);
    iosClose(fd);
}

#ifdef WUC24_QUEUE_HOST
// When each step of the last SD write ended: open, write, close, flush.
static u32 sd_step_us[4];
#define SD_STEP(index) (sd_step_us[index] = iosGetTimestamp ? iosGetTimestamp() : 0)
#else
#define SD_STEP(index) ((void)0)
#endif

static bool write_sd_file(const char *path, void *data, u32 size)
{
    int fd = sd_acquire();
    if (fd < 0) return false;

    bool saved = false;
    int file;
    if (FSA_OpenFile(fd, path, "w", &file) >= 0) {
        SD_STEP(0);
        int count = FSA_WriteFile(fd, data, 1, size, file, 0);
        SD_STEP(1);
        int closed = FSA_CloseFile(fd, file);
        SD_STEP(2);
        if (count >= 0 && (u32)count == size && closed >= 0)
            saved = FSA_FlushVolume(fd, SD_MOUNT) >= 0;
        SD_STEP(3);
    }
    sd_release(fd);
    return saved;
}

static bool write_marker(const char *path)
{
    return write_sd_file(path, marker, sizeof(marker) - 1);
}

#ifdef WUC24_PROBE_EMD_OPEN
// Opens and closes the Eco daemon once. Sends it no commands.
static void probe_emd_open(void)
{
    char report[] ALIGNED(64) = "start_us=00000000\nend_us=00000000\nopen=00000000\n";
    char *field = report + sizeof("start_us=") - 1;
    write_hex(field, iosGetTimestamp());
    // Saved first, so a blocked open can be told apart from no attempt.
    write_sd_file(SD_MOUNT "/wuc24-emd-open-start.txt", report, sizeof(report) - 1);

    char device[] = "/dev/emd";
    int fd = iosOpen(device, 0);
    field += sizeof("00000000\nend_us=") - 1;
    write_hex(field, iosGetTimestamp());
    field += sizeof("00000000\nopen=") - 1;
    write_hex(field, (u32)fd);
    if (fd >= 0) iosClose(fd);
    write_sd_file(SD_MOUNT "/wuc24-emd-open-result.txt", report, sizeof(report) - 1);
}
#endif

#ifdef WUC24_PROBE_ECO_WINDOW
static void probe_eco_window(void)
{
    if (!iosGetTimestamp) return;
#ifdef WUC24_HOLD_SECONDS
    static const unsigned samples[] = {10, 55, 61, 65, 75, 90, 120, 150, 170};
#else
    static const unsigned samples[] = {10, 55, 59, 61, 65, 75};
#endif
    for (unsigned i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
        const unsigned seconds = samples[i];
        while (iosGetTimestamp() < seconds * 1000000u) {
            if (msleep(100) < 0) return;
        }

        // Save the SD observation before calling the socket service, which
        // may stop responding when IOSU starts tearing down the network.
        char path[] = SD_MOUNT "/wuc24-eco-window-000-hold.txt";
        char *sample = path + sizeof(SD_MOUNT "/wuc24-eco-window-") - 1;
        sample[0] = '0' + seconds / 100;
        sample[1] = '0' + seconds / 10 % 10;
        sample[2] = '0' + seconds % 10;
        memcpy(sample + 4, "sd.txt", sizeof("sd.txt"));

        char report[] ALIGNED(64) = "uptime_us_hex=00000000\n";
        write_hex(report + sizeof("uptime_us_hex=") - 1, iosGetTimestamp());
        if (!write_sd_file(path, report, sizeof(report) - 1)) continue;

        char result[] ALIGNED(64) = "tcp_create_close_ok=0\n";
        result[sizeof("tcp_create_close_ok=") - 1] = can_open_tcp_socket() ? '1' : '0';
        memcpy(sample + 4, "tcp.txt", sizeof("tcp.txt"));
        write_sd_file(path, result, sizeof(result) - 1);

#ifdef WUC24_HOLD_SECONDS
        char hold[] ALIGNED(64) =
            "open=00000000\nipc=00000000\nresult=00000000\nacquired_us=00000000\n";
        char *field = hold + sizeof("open=") - 1;
        write_hex(field, (u32)hold_open);
        field += sizeof("00000000\nipc=") - 1;
        write_hex(field, (u32)hold_ipc);
        field += sizeof("00000000\nresult=") - 1;
        write_hex(field, hold_result);
        field += sizeof("00000000\nacquired_us=") - 1;
        write_hex(field, hold_acquired_us);
        memcpy(sample + 4, "hold.txt", sizeof("hold.txt"));
        write_sd_file(path, hold, sizeof(hold) - 1);
#endif
#ifdef WUC24_PROBE_EMD_OPEN
        if (i == 0) {
            while (iosGetTimestamp() < 20000000u) {
                if (msleep(100) < 0) return;
            }
            probe_emd_open();
        }
#endif
    }
}
#endif

#ifdef WUC24_QUEUE_HOST
static int read_sd_file(const char *path, void *data, u32 capacity)
{
    if (!FSA_ReadFile) return -1;
    int fd = sd_acquire();
    if (fd < 0) return -1;

    int count = -1;
    int file;
    if (FSA_OpenFile(fd, path, "r", &file) >= 0) {
        count = FSA_ReadFile(fd, data, 1, capacity, file, 0);
        FSA_CloseFile(fd, file);
    }
    sd_release(fd);
    return count;
}

#ifdef WUC24_QUEUE_ALL
#define DNS_PORT 53
#define DNS_ROUNDS 3
#define DNS_POLL_MS 100
#define DNS_POLLS 20

// Sends one query to one server and waits two seconds for the answer.
static u32 ask_dns_server(u32 server, const char *host, int *error, bool *answered)
{
    struct {
        IOSVec vectors[4];
        u32 input[6] ALIGNED(64);
        u8 data[WUC24_DNS_PACKET] ALIGNED(64);
    } *ipc = iosAllocAligned(0xCAFF, sizeof(*ipc), 64);
    if (!ipc) return 0;
    memset(ipc, 0, sizeof(*ipc));

    u32 address = 0;
    char device[] = "/dev/socket";
    int fd = iosOpen(device, 0);
    *error = fd;
    if (fd >= 0) {
        // AF_INET, SOCK_DGRAM, IPPROTO_UDP
        ipc->input[0] = 2;
        ipc->input[1] = 2;
        ipc->input[2] = 17;
        const int socket = iosIoctl(fd, SOCKET_CREATE, ipc->input, 12, NULL, 0);
        *error = socket;
        if (socket >= 0) {
            // Connecting a UDP socket only sets its peer. It lets this use the
            // same send and receive calls as the downloads, and drops packets
            // from any other address.
            ipc->input[0] = (u32)socket;
            ipc->input[1] = (2u << 16) | DNS_PORT;
            ipc->input[2] = server;
            ipc->input[3] = 0;
            ipc->input[4] = 0;
            ipc->input[5] = 16;
            int result = iosIoctl(fd, SOCKET_CONNECT, ipc->input, 24, NULL, 0);
            *error = result;

            const u16 id = (u16)(iosGetTimestamp() ^ (iosGetTimestamp() >> 16));
            const size_t size = wuc24_dns_query(host, id, ipc->data);
            if (result >= 0 && size) {
                ipc->input[0] = (u32)socket;
                ipc->input[1] = SOCKET_DONT_WAIT;
                ipc->vectors[0].ptr = ipc->input;
                ipc->vectors[0].len = 8;
                ipc->vectors[1].ptr = ipc->data;
                ipc->vectors[1].len = size;
                result = iosIoctlv(fd, SOCKET_SEND, 4, 0, ipc->vectors);
                *error = result;
                for (unsigned poll = 0; result == (int)size && poll < DNS_POLLS; ++poll) {
                    ipc->vectors[1].len = sizeof(ipc->data);
                    const int count = iosIoctlv(fd, SOCKET_RECEIVE, 1, 3, ipc->vectors);
                    *error = count;
                    if (count > 0 && (size_t)count <= sizeof(ipc->data)) {
                        address = wuc24_dns_answer(ipc->data, (size_t)count, id);
                        *answered = true;
                        break;
                    }
                    if ((u32)count != SOCKET_WOULD_BLOCK || msleep(DNS_POLL_MS) < 0) break;
                }
            }
            ipc->input[0] = (u32)socket;
            iosIoctl(fd, SOCKET_CLOSE, ipc->input, 4, NULL, 0);
        }
        iosClose(fd);
    }
    iosFree(0xCAFF, ipc);
    return address;
}

// Looks host up with the network's own DNS servers. Each name is asked for once
// per wake. Nothing is kept between wakes, so a server that moves is followed.
static u32 resolve_host(const char *host)
{
    static struct {
        char host[254];
        u32 address;
    } known[8];
    static unsigned known_count;
    static u32 servers[2];
    static unsigned server_count;

    for (unsigned i = 0; i < known_count; ++i)
        if (!strcmp(known[i].host, host)) return known[i].address;

    if (!server_count) {
        char text[64] ALIGNED(64);
        const int size = read_sd_file(SD_MOUNT "/wuc24-standby-dns.txt", text, sizeof(text));
        if (size > 0) server_count = wuc24_dns_servers(text, (size_t)size, servers);
        if (!server_count) {
            write_marker(SD_MOUNT "/wuc24-standby-dns-unavailable.txt");
            return 0;
        }
    }
    if (!iosIoctlv || !iosGetTimestamp || !wait_for_interface(true)) return 0;

    int error = 0;
    bool answered = false;
    u32 address = 0;
    for (unsigned attempt = 0; attempt < DNS_ROUNDS * server_count && !address; ++attempt)
        address = ask_dns_server(servers[attempt % server_count], host, &error, &answered);

    if (!address) {
        queue_refused = answered;
        // The host is in wuc24-standby-queue-selected-url.txt.
        char report[] ALIGNED(64) = "server=00000000\nlast_result=00000000\n";
        write_hex(report + sizeof("server=") - 1, servers[0]);
        write_hex(report + sizeof("server=00000000\nlast_result=") - 1, (u32)error);
        write_sd_file(SD_MOUNT "/wuc24-standby-dns-failed.txt", report, sizeof(report) - 1);
        return 0;
    }
    if (known_count < sizeof(known) / sizeof(known[0])) {
        strncpy(known[known_count].host, host, sizeof(known[0].host) - 1);
        known[known_count++].address = address;
    }
    return address;
}
#endif

static bool prepare_queue_request(const char *url)
{
    const char *authority = url + 7;
    const char *path = strchr(authority, '/');
    const size_t host_size = (size_t)(path - authority);
#ifdef WUC24_QUEUE_ALL
    char host[254];
    if (host_size >= sizeof(host)) return false;
    for (size_t i = 0; i < host_size; ++i) {
        char ch = authority[i];
        host[i] = ch >= 'A' && ch <= 'Z' ? ch + 'a' - 'A' : ch;
    }
    host[host_size] = '\0';
    queue_peer = resolve_host(host);
    if (!queue_peer) return false;
#endif
    static const char host_prefix[] = " HTTP/1.0\r\nHost: ";
    static const char since_prefix[] = "\r\nIf-Modified-Since: ";
    static const char tail[] = "\r\nConnection: close\r\n\r\n";
    const char *since = wuc24_seen_get(&queue_seen, url);
    const size_t path_size = strlen(path);
    if (4 + path_size + sizeof(host_prefix) - 1 + host_size + sizeof(since_prefix) - 1 +
            WUC24_DATE_SIZE + sizeof(tail) > sizeof(queue_request))
        return false;
    char *out = queue_request;
    memcpy(out, "GET ", 4);
    out += 4;
    memcpy(out, path, path_size);
    out += path_size;
    memcpy(out, host_prefix, sizeof(host_prefix) - 1);
    out += sizeof(host_prefix) - 1;
    memcpy(out, authority, host_size);
    out += host_size;
    if (since) {
        memcpy(out, since_prefix, sizeof(since_prefix) - 1);
        out += sizeof(since_prefix) - 1;
        memcpy(out, since, WUC24_DATE_SIZE - 1);
        out += WUC24_DATE_SIZE - 1;
    }
    memcpy(out, tail, sizeof(tail));
    return true;
}

// One line per file, in hex milliseconds since boot: the file's index, when it
// started, its last byte, then the SD open, write, close, and flush. Unchanged
// files have no SD times.
#define TIMING_FIELDS 6
#define TIMING_LINE (2 + TIMING_FIELDS * 9 + 1)
static char queue_timing[QUEUE_BATCH_LIMIT * TIMING_LINE] ALIGNED(64);
static size_t queue_timing_size;

static void record_timing(u32 index, u32 start_us)
{
    if (queue_timing_size + TIMING_LINE > sizeof(queue_timing)) return;
    const u32 times[TIMING_FIELDS] = {start_us, queue_received_us, sd_step_us[0], sd_step_us[1],
                                      sd_step_us[2], sd_step_us[3]};
    char *line = queue_timing + queue_timing_size;
    char number[8];
    write_hex(number, index);
    memcpy(line, number + 6, 2);
    for (unsigned i = 0; i < TIMING_FIELDS; ++i) {
        line[2 + i * 9] = ' ';
        write_hex(line + 3 + i * 9, times[i] / 1000);
    }
    line[TIMING_LINE - 1] = '\n';
    queue_timing_size += TIMING_LINE;
}

// Downloads whatever has changed. Returns false if the list is unusable.
static bool download_changed(const char *queue, size_t size)
{
    u32 identity = 2166136261u;
    for (size_t i = 0; i < size; ++i) identity = (identity ^ (u8)queue[i]) * 16777619u;
    for (const char *p = WUC24_QUEUE_HOST; *p; ++p) identity = (identity ^ (u8)*p) * 16777619u;

    int cursor_size = read_sd_file(QUEUE_CURSOR_PATH, &queue_cursor, sizeof(queue_cursor));
    if (cursor_size != sizeof(queue_cursor) || queue_cursor.magic != QUEUE_CURSOR_MAGIC ||
        queue_cursor.identity != identity) {
        queue_cursor.magic = QUEUE_CURSOR_MAGIC;
        queue_cursor.identity = identity;
        queue_cursor.next = 0;
    }
    int seen_size = read_sd_file(QUEUE_SEEN_PATH, &queue_seen, sizeof(queue_seen));
    if (seen_size < 0 || !wuc24_seen_valid(&queue_seen, (size_t)seen_size))
        wuc24_seen_clear(&queue_seen);

    // Go round the whole list once, from where the last wake stopped. A file
    // that has not changed costs one short request.
    char url[512] ALIGNED(64);
    for (unsigned job = 0; job < QUEUE_BATCH_LIMIT; ++job) {
        int selected = wuc24_queue_select(queue, size, WUC24_QUEUE_HOST, queue_cursor.next,
                                          &queue_matches, url, sizeof(url));
        if (selected == 0 && queue_matches > 0 && queue_cursor.next >= queue_matches) {
            queue_cursor.next = 0;
            selected = wuc24_queue_select(queue, size, WUC24_QUEUE_HOST, 0, &queue_matches, url,
                                          sizeof(url));
        }
        if (selected != 1) return false;
        if (job >= queue_matches) break;

#ifdef WUC24_HOLD_SECONDS
        // Stop in good order. A file cut off by the end of the wake is wasted.
        if (iosGetTimestamp && iosGetTimestamp() > (WUC24_HOLD_SECONDS - 15) * 1000000u) break;
#endif
        const u32 start_us = iosGetTimestamp ? iosGetTimestamp() : 0;
        queue_received_us = 0;
        queue_saved = false;
        queue_refused = false;
        queue_unchanged = false;
        const bool prepared = prepare_queue_request(url);
        for (unsigned tries = 0; prepared && tries < DOWNLOAD_TRIES; ++tries) {
#ifdef WUC24_HOLD_SECONDS
            if (tries && iosGetTimestamp &&
                iosGetTimestamp() > (WUC24_HOLD_SECONDS - 15) * 1000000u) break;
#endif
            queue_date[0] = '\0';
            connection_attempted = false;
            for (unsigned attempt = 0; attempt < 20; ++attempt) {
                if (can_open_tcp_socket() || connection_attempted || msleep(250) < 0) break;
            }
            if (queue_saved || queue_unchanged || queue_refused) break;
        }
        // A failure report is an SD write too, and is not the file's own.
        if (!queue_saved) memset(sd_step_us, 0, sizeof(sd_step_us));
        record_timing(queue_cursor.next, start_us);
        if (!queue_saved && !queue_unchanged) {
            write_sd_file(SD_MOUNT "/wuc24-standby-queue-selected-url.txt", url, strlen(url));
            // Step over a file that is gone, or it would block the rest of the
            // list on every wake. Anything else may be the network, so retry it
            // next time.
            if (!queue_refused) break;
        }
        if (queue_saved) {
            // Only after the file itself is safe, or a lost one would be
            // reported as unchanged from then on.
            wuc24_seen_set(&queue_seen, url, queue_date);
            write_sd_file(QUEUE_SEEN_PATH, &queue_seen, sizeof(queue_seen));
        }

        ++queue_cursor.next;
        if (queue_cursor.next == queue_matches) queue_cursor.next = 0;
        // Unchanged files are not worth a write each. Repeating them is cheap.
        if (!queue_unchanged &&
            !write_sd_file(QUEUE_CURSOR_PATH, &queue_cursor, sizeof(queue_cursor)))
            break;
    }
    write_sd_file(QUEUE_CURSOR_PATH, &queue_cursor, sizeof(queue_cursor));
    write_sd_file(SD_MOUNT "/wuc24-standby-timing.txt", queue_timing, queue_timing_size);
    return true;
}

static void download_queue(void)
{
    const u32 capacity = 64 * 1024;
    char *queue = iosAllocAligned(0xCAFF, capacity, 64);
    if (!queue) return;

    // One mount for the whole run. Every write is still flushed.
    sd_session = sd_acquire();
    int count = read_sd_file(SD_MOUNT "/wuc24-standby-queue.txt", queue, capacity);
    if (count <= 0 || (u32)count >= capacity || !download_changed(queue, (size_t)count))
        write_marker(SD_MOUNT "/wuc24-standby-queue-unavailable.txt");
    const int fd = sd_session;
    sd_session = -1;
    sd_release(fd);
    iosFree(0xCAFF, queue);
}
#endif

#ifdef WUC24_PROBE_VWII
static void probe_vwii_list(void)
{
    if (!FSA_ReadFile) return;
    int fd = iosOpen(fsa_device, 0);
    if (fd < 0) {
        write_marker(SD_MOUNT "/wuc24-standby-vwii-fsa-unavailable.txt");
        return;
    }

    int file;
    static const char *const paths[] = {
        "/vol/storage_slccmpt01/shared2/wc24/nwc24dl.bin",
        "/vol/storage_slccmpt/shared2/wc24/nwc24dl.bin",
    };
    int file_results[2] = {-1, -1};
    int opened = -1;
    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        for (unsigned index = 0; index < 2; ++index) {
            opened = FSA_OpenFile(fd, paths[index], "r", &file);
            file_results[index] = opened;
            if (opened >= 0) break;
        }
        if (opened >= 0 || msleep(250) < 0) break;
    }
    if (opened < 0) {
        // Observe whether IOSU can address the partition without attaching a filesystem.
        int raw_opened = -1;
        int geometry = -1;
        u32 sector_size = 0;
        int raw_start = -1;
        int raw_end = -1;
        if (FSA_RawOpen && FSA_RawRead && FSA_RawClose) {
            const char *partition = "/dev/slccmpt01";
            int device;
            raw_opened = FSA_RawOpen(fd, partition, &device);
            if (raw_opened >= 0) {
                u32 info[10] = {0};
                if (FSA_GetDeviceInfo) geometry = FSA_GetDeviceInfo(fd, partition, 4, info);
                if (geometry >= 0) sector_size = info[4];
                u32 read_size = sector_size >= 512 && sector_size <= 16384 ? sector_size : 2048;
                void *sector = iosAllocAligned(0xCAFF, read_size, 64);
                if (sector) {
                    raw_start = FSA_RawRead(fd, sector, 1, read_size, 0, device);
                    u64 sectors = ((u64)info[2] << 32) | info[3];
                    if (geometry >= 0 && sector_size == read_size && sectors > 16 &&
                        sectors <= 0x20000000u / read_size) {
                        u64 tail = (sectors - 16) * read_size;
                        raw_end = FSA_RawRead(fd, sector, 1, read_size, tail, device);
                    }
                    iosFree(0xCAFF, sector);
                }
                FSA_RawClose(fd, device);
            }
        }
        iosClose(fd);
        char report[] ALIGNED(32) =
            "volume01=00000000\nvolume=00000000\nraw_open=00000000\n"
            "geometry=00000000\nsector=00000000\nraw_start=00000000\nraw_end=00000000\n";
        char *field = report + sizeof("volume01=") - 1;
        write_hex(field, (u32)file_results[0]);
        field += sizeof("00000000\nvolume=") - 1;
        write_hex(field, (u32)file_results[1]);
        field += sizeof("00000000\nraw_open=") - 1;
        write_hex(field, (u32)raw_opened);
        field += sizeof("00000000\ngeometry=") - 1;
        write_hex(field, (u32)geometry);
        field += sizeof("00000000\nsector=") - 1;
        write_hex(field, sector_size);
        field += sizeof("00000000\nraw_start=") - 1;
        write_hex(field, (u32)raw_start);
        field += sizeof("00000000\nraw_end=") - 1;
        write_hex(field, (u32)raw_end);
        write_sd_file(SD_MOUNT "/wuc24-standby-vwii-geometry.txt", report, sizeof(report) - 1);
        return;
    }

    u8 header[8] ALIGNED(64);
    int count = FSA_ReadFile(fd, header, 1, sizeof(header), file, 0);
    FSA_CloseFile(fd, file);
    iosClose(fd);
    static const u8 expected[] = {'W', 'c', 'D', 'l', 0, 0, 0, 1};
    write_marker(count == sizeof(expected) && !memcmp(header, expected, sizeof(expected))
                     ? SD_MOUNT "/wuc24-standby-vwii-list-readable.txt"
                     : SD_MOUNT "/wuc24-standby-vwii-list-bad-header.txt");
}
#endif

#ifdef WUC24_PROBE_ECO_SETTINGS
static void probe_eco_settings(void)
{
    if (!FSA_ReadFile) return;
    int fd = iosOpen(fsa_device, 0);
    if (fd < 0) return;

    static const char *const paths[] = {
        "/vol/system_slc/sys/config/eco.xml",
        "/vol/storage_slc/sys/config/eco.xml",
    };
    char xml[4096] ALIGNED(64);
    int bytes = -1;
    for (unsigned attempt = 0; attempt < 20 && bytes < 0; ++attempt) {
        for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
            int file;
            if (FSA_OpenFile(fd, paths[i], "r", &file) < 0) continue;
            bytes = FSA_ReadFile(fd, xml, 1, sizeof(xml), file, 0);
            FSA_CloseFile(fd, file);
            if (bytes >= 0) break;
        }
        if (bytes < 0 && msleep(250) < 0) break;
    }
    iosClose(fd);

    if (bytes > 0 && (size_t)bytes < sizeof(xml))
        write_sd_file(SD_MOUNT "/wuc24-standby-eco-settings.xml", xml, (u32)bytes);
    else
        write_marker(SD_MOUNT "/wuc24-standby-eco-settings-unavailable.txt");
}
#endif

static u32 probe_thread(void *argument)
{
    const bool timer_wake = argument != NULL;
    const char *path = timer_wake ? SD_MOUNT "/wuc24-standby-wake.txt"
                                 : SD_MOUNT "/wuc24-standby-normal.txt";

    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        if (msleep(250) < 0 || write_marker(path)) break;
    }

    if (!timer_wake) {
#ifdef WUC24_CONNECT_IPV4
        wait_for_interface(false);
#endif
        return 0;
    }
#if defined(WUC24_PROBE_ECO_WINDOW)
    probe_eco_window();
#elif defined(WUC24_PROBE_VWII)
    probe_vwii_list();
#elif defined(WUC24_PROBE_ECO_SETTINGS)
    probe_eco_settings();
#elif defined(WUC24_QUEUE_HOST)
    download_queue();
#else
    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        if (can_open_tcp_socket() && write_marker(SD_MOUNT "/wuc24-standby-tcp.txt"))
            break;
        if (msleep(250) < 0) break;
    }
#endif

#ifdef WUC24_HOLD_SECONDS
    if (iosGetTimestamp) {
        char report[] ALIGNED(64) = "finished_us=00000000\nacquired_us=00000000\n";
        char *field = report + sizeof("finished_us=") - 1;
        write_hex(field, iosGetTimestamp());
        field += sizeof("00000000\nacquired_us=") - 1;
        write_hex(field, hold_acquired_us);
        write_sd_file(SD_MOUNT "/wuc24-standby-finished.txt", report, sizeof(report) - 1);
    }
    hold_worker_done = true;
#endif
    return 0;
}

void kern_main(void)
{
}

void mcp_main(void)
{
    if (!prsh_get_entry || !iosCreateThread || !iosStartThread || !msleep ||
        !FSA_Mount || !FSA_OpenFile || !FSA_WriteFile ||
        !FSA_CloseFile || !FSA_FlushVolume || !FSA_Unmount || !iosClose ||
        !iosOpen || !iosIoctl || !iosAllocAligned || !iosFree)
        return;

    void *entry = NULL;
    size_t size = 0;
    if (prsh_get_entry("boot_info", &entry, &size) != 0 || !entry ||
        size < offsetof(boot_info_t, boot_state) + sizeof(u32))
        return;

    const boot_info_t *boot = entry;
    void *argument = (void *)(uintptr_t)(boot->boot_state & SMC_TIMER_WAKE);
#ifdef WUC24_PROBE_ECO_WINDOW
    if (!argument) return;
#endif
#ifdef WUC24_HOLD_SECONDS
    if (argument) start_hold();
#endif
    int thread = iosCreateThread(probe_thread, argument, stack + 2048,
                                 sizeof(stack), 0x78, 1);
    if (thread >= 0) iosStartThread(thread);
}
