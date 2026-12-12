#ifndef WUC24_DNS_H
#define WUC24_DNS_H

#include <stddef.h>
#include <stdint.h>

#define WUC24_DNS_PACKET 512

// The network's DNS servers, as saved to SD by SaveStandbyDns() in the Aroma
// plugin. Returns how many were read, up to two, or 0 for a bad file.
unsigned wuc24_dns_servers(const char *text, size_t size, uint32_t servers[2]);

// Writes a query for host's IPv4 address. Returns its size, or 0 if the name
// cannot be encoded.
size_t wuc24_dns_query(const char *host, uint16_t id, uint8_t out[WUC24_DNS_PACKET]);

// Returns the first IPv4 address in a reply to that query, or 0 if it has none.
uint32_t wuc24_dns_answer(const uint8_t *reply, size_t size, uint16_t id);

#endif
