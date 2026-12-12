#ifndef WUC24_QUEUE_H
#define WUC24_QUEUE_H

#include <stddef.h>

// Selects a zero-based request for host and reports the total matching count.
// Returns 1 for a selected request, 0 if the index is absent, and -1 for a malformed queue.
int wuc24_queue_select(const char *queue, size_t size, const char *host, size_t index,
                       size_t *matches, char *url, size_t url_capacity);

#endif
