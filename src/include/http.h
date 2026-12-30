#ifndef MIGUEL_HTTP_H
#define MIGUEL_HTTP_H

#include "types.h"

#define HTTP_MAX_BODY (128 * 1024)

typedef struct {
    int      status_code;
    uint32_t resolved_ip;
    char     final_url[256];
    char     content_type[64];
    char     headers[2048];
    char    *body;
    size_t   body_len;
    uint32_t elapsed_ms;
    char     error[96];
} http_response_t;

bool http_get(const char *url, http_response_t *resp, bool head_only);
void http_response_free(http_response_t *resp);

#endif /* MIGUEL_HTTP_H */
