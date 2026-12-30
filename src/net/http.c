#include "http.h"
#include "net.h"
#include "heap.h"
#include "pit.h"
#include "string.h"
#include "serial.h"

static bool parse_url(const char *url, char *host, size_t hsz,
                      uint16_t *port, char *path, size_t psz, char *err, size_t esz) {
    if (!url || !url[0]) {
        strncpy(err, "Empty URL", esz - 1);
        return false;
    }
    const char *p = url;
    while (*p == ' ') p++;

    if (strncmp(p, "https://", 8) == 0) {
        strncpy(err, "HTTPS/TLS not supported yet; use http://", esz - 1);
        return false;
    }
    if (strncmp(p, "http://", 7) == 0) {
        p += 7;
    }

    const char *slash = strchr(p, '/');
    const char *authority_end = slash ? slash : (p + strlen(p));
    const char *colon = NULL;
    for (const char *c = p; c < authority_end; c++) {
        if (*c == ':') { colon = c; break; }
    }

    *port = 80;
    size_t hlen = colon ? (size_t)(colon - p) : (size_t)(authority_end - p);
    if (hlen == 0 || hlen >= hsz) {
        strncpy(err, "Invalid hostname", esz - 1);
        return false;
    }
    memcpy(host, p, hlen);
    host[hlen] = '\0';

    if (colon) {
        int pv = atoi(colon + 1);
        if (pv <= 0 || pv > 65535) {
            strncpy(err, "Invalid port", esz - 1);
            return false;
        }
        *port = (uint16_t)pv;
    }

    if (slash && slash[0]) {
        strncpy(path, slash, psz - 1);
        path[psz - 1] = '\0';
    } else {
        strcpy(path, "/");
    }
    return true;
}

static size_t decode_chunked(const char *src, size_t src_len, char *dst, size_t dst_cap) {
    size_t si = 0, di = 0;
    while (si < src_len && di + 1 < dst_cap) {
        size_t chunk_sz = 0;
        bool got_digit = false;
        while (si < src_len) {
            char c = src[si];
            if (c >= '0' && c <= '9') { chunk_sz = chunk_sz * 16 + (size_t)(c - '0'); got_digit = true; }
            else if (c >= 'a' && c <= 'f') { chunk_sz = chunk_sz * 16 + (size_t)(c - 'a' + 10); got_digit = true; }
            else if (c >= 'A' && c <= 'F') { chunk_sz = chunk_sz * 16 + (size_t)(c - 'A' + 10); got_digit = true; }
            else break;
            si++;
        }
        if (!got_digit) break;
        while (si < src_len && src[si] != '\n') si++;
        if (si < src_len && src[si] == '\n') si++;
        if (chunk_sz == 0) break;

        size_t take = MIN(chunk_sz, src_len - si);
        take = MIN(take, dst_cap - 1 - di);
        memcpy(dst + di, src + si, take);
        di += take;
        si += chunk_sz;
        if (si < src_len && src[si] == '\r') si++;
        if (si < src_len && src[si] == '\n') si++;
    }
    dst[di] = '\0';
    return di;
}

static bool header_value(const char *headers, const char *name, char *out, size_t osz) {
    size_t nlen = strlen(name);
    const char *p = headers;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t line_len = eol ? (size_t)(eol - p) : strlen(p);
        if (line_len > nlen && strncmp(p, name, nlen) == 0 && p[nlen] == ':') {
            /* Case-sensitive fast path */
            const char *v = p + nlen + 1;
            while (*v == ' ' || *v == '\t') v++;
            size_t vi = 0;
            while (v < p + line_len && *v != '\r' && vi + 1 < osz) out[vi++] = *v++;
            out[vi] = '\0';
            return true;
        }
        /* Case-insensitive compare */
        if (line_len > nlen && p[nlen] == ':') {
            bool match = true;
            for (size_t i = 0; i < nlen; i++) {
                char a = p[i], b = name[i];
                if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
                if (a != b) { match = false; break; }
            }
            if (match) {
                const char *v = p + nlen + 1;
                while (*v == ' ' || *v == '\t') v++;
                size_t vi = 0;
                while (v < p + line_len && *v != '\r' && vi + 1 < osz) out[vi++] = *v++;
                out[vi] = '\0';
                return true;
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    return false;
}

void http_response_free(http_response_t *resp) {
    if (resp && resp->body) {
        kfree(resp->body);
        resp->body = NULL;
        resp->body_len = 0;
    }
}

bool http_get(const char *url, http_response_t *resp, bool head_only) {
    if (!resp) return false;
    memset(resp, 0, sizeof(*resp));
    if (!url || !url[0]) {
        strcpy(resp->error, "Empty URL");
        return false;
    }

    uint64_t t0 = pit_get_uptime_ms();
    char cur_url[256];
    strncpy(cur_url, url, sizeof(cur_url) - 1);
    cur_url[sizeof(cur_url) - 1] = '\0';

    for (int redir = 0; redir < 4; redir++) {
        char host[128], path[192];
        uint16_t port = 80;
        if (!parse_url(cur_url, host, sizeof(host), &port, path, sizeof(path),
                       resp->error, sizeof(resp->error))) {
            strncpy(resp->final_url, cur_url, sizeof(resp->final_url) - 1);
            return false;
        }
        if (port == 80) snprintf(resp->final_url, sizeof(resp->final_url), "http://%s%s", host, path);
        else snprintf(resp->final_url, sizeof(resp->final_url), "http://%s:%u%s", host, (unsigned)port, path);

        uint32_t ip = 0;
        if (!net_dns_resolve(host, &ip)) {
            snprintf(resp->error, sizeof(resp->error), "DNS failed for %s", host);
            return false;
        }
        resp->resolved_ip = ip;

        int sock = tcp_connect(ip, port, 5000);
        if (sock < 0) {
            snprintf(resp->error, sizeof(resp->error), "Connection failed (%s:%u)", host, (unsigned)port);
            return false;
        }

        char req[512];
        if (port == 80) {
            snprintf(req, sizeof(req),
                     "%s %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "User-Agent: MiguelOS/1.0\r\n"
                     "Accept: */*\r\n"
                     "Accept-Encoding: identity\r\n"
                     "Connection: close\r\n\r\n",
                     head_only ? "HEAD" : "GET", path, host);
        } else {
            snprintf(req, sizeof(req),
                     "%s %s HTTP/1.1\r\n"
                     "Host: %s:%u\r\n"
                     "User-Agent: MiguelOS/1.0\r\n"
                     "Accept: */*\r\n"
                     "Accept-Encoding: identity\r\n"
                     "Connection: close\r\n\r\n",
                     head_only ? "HEAD" : "GET", path, host, (unsigned)port);
        }

        if (tcp_send(sock, req, strlen(req)) < 0) {
            tcp_close(sock);
            strcpy(resp->error, "Failed to send HTTP request");
            return false;
        }

        size_t raw_cap = HTTP_MAX_BODY + 4096;
        char *raw = (char *)kmalloc(raw_cap);
        if (!raw) {
            tcp_close(sock);
            strcpy(resp->error, "Out of heap memory");
            return false;
        }

        size_t raw_len = 0;
        while (raw_len + 1 < raw_cap) {
            int r = tcp_recv(sock, raw + raw_len, raw_cap - 1 - raw_len, 4500);
            if (r > 0) raw_len += (size_t)r;
            else break;
        }
        raw[raw_len] = '\0';
        tcp_close(sock);

        if (raw_len == 0) {
            kfree(raw);
            strcpy(resp->error, "Empty HTTP response");
            return false;
        }

        char *sep = strstr(raw, "\r\n\r\n");
        size_t sep_len = 4;
        if (!sep) { sep = strstr(raw, "\n\n"); sep_len = 2; }
        size_t hdr_len = sep ? (size_t)(sep - raw) : raw_len;
        size_t hcopy = MIN(hdr_len, sizeof(resp->headers) - 1);
        memcpy(resp->headers, raw, hcopy);
        resp->headers[hcopy] = '\0';

        /* Parse status line: HTTP/1.x 200 OK */
        const char *sp = strchr(resp->headers, ' ');
        resp->status_code = sp ? atoi(sp + 1) : 0;

        header_value(resp->headers, "Content-Type", resp->content_type, sizeof(resp->content_type));

        /* Handle redirects */
        if ((resp->status_code == 301 || resp->status_code == 302 ||
             resp->status_code == 303 || resp->status_code == 307 || resp->status_code == 308) &&
            redir < 3) {
            char loc[256];
            if (header_value(resp->headers, "Location", loc, sizeof(loc))) {
                kfree(raw);
                if (strncmp(loc, "https://", 8) == 0) {
                    snprintf(resp->error, sizeof(resp->error), "Redirected to HTTPS (not supported): %s", loc);
                    return false;
                }
                if (strncmp(loc, "http://", 7) == 0) {
                    strncpy(cur_url, loc, sizeof(cur_url) - 1);
                } else if (loc[0] == '/') {
                    if (port == 80) snprintf(cur_url, sizeof(cur_url), "http://%s%s", host, loc);
                    else snprintf(cur_url, sizeof(cur_url), "http://%s:%u%s", host, (unsigned)port, loc);
                } else {
                    strncpy(cur_url, loc, sizeof(cur_url) - 1);
                }
                continue;
            }
        }

        if (!head_only && sep) {
            const char *body_src = sep + sep_len;
            size_t body_src_len = raw_len - (size_t)(body_src - raw);
            char te[64];
            bool chunked = header_value(resp->headers, "Transfer-Encoding", te, sizeof(te)) &&
                           (strstr(te, "chunked") != NULL || strstr(te, "Chunked") != NULL);

            size_t alloc_sz = MIN(body_src_len + 1, (size_t)HTTP_MAX_BODY + 1);
            resp->body = (char *)kmalloc(alloc_sz);
            if (!resp->body) {
                kfree(raw);
                strcpy(resp->error, "Out of heap for body");
                return false;
            }
            if (chunked) {
                resp->body_len = decode_chunked(body_src, body_src_len, resp->body, alloc_sz);
            } else {
                resp->body_len = MIN(body_src_len, alloc_sz - 1);
                memcpy(resp->body, body_src, resp->body_len);
                resp->body[resp->body_len] = '\0';
            }
        }

        kfree(raw);
        resp->elapsed_ms = (uint32_t)(pit_get_uptime_ms() - t0);
        return true;
    }

    strcpy(resp->error, "Too many redirects");
    return false;
}
