#include "string.h"

void *memcpy(void *dst, const void *src, size_t n) {
    return fast_memcpy64(dst, src, n);
}

void *fast_memcpy64(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    size_t qwords = n >> 3;
    size_t rem = n & 7;

    if (qwords > 0) {
        __asm__ volatile (
            "rep movsq"
            : "+D"(d), "+S"(s), "+c"(qwords)
            :
            : "memory"
        );
    }
    while (rem-- > 0) {
        *d++ = *s++;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    uint8_t val = (uint8_t)c;
    size_t count = n;
    __asm__ volatile (
        "rep stosb"
        : "+D"(d), "+c"(count)
        : "a"(val)
        : "memory"
    );
    return dst;
}

void *memset32(uint32_t *dst, uint32_t val, size_t count) {
    uint32_t *d = dst;
    size_t c = count;
    if (c > 0) {
        __asm__ volatile (
            "rep stosl"
            : "+D"(d), "+c"(c)
            : "a"(val)
            : "memory"
        );
    }
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0) {
        return dst;
    }
    if (d < s) {
        for (size_t i = 0; i < n; i++) {
            d[i] = s[i];
        }
    } else {
        for (size_t i = n; i > 0; i--) {
            d[i - 1] = s[i - 1];
        }
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    for (size_t i = 0; i < n; i++) {
        if (pa[i] != pb[i]) {
            return (int)pa[i] - (int)pb[i];
        }
    }
    return 0;
}

size_t strlen(const char *s) {
    size_t len = 0;
    if (!s) return 0;
    while (s[len]) len++;
    return len;
}

size_t strnlen(const char *s, size_t maxlen) {
    size_t len = 0;
    if (!s) return 0;
    while (len < maxlen && s[len]) len++;
    return len;
}

char *strcpy(char *dst, const char *src) {
    char *ret = dst;
    while ((*dst++ = *src++) != '\0') {}
    return ret;
}

char *strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i] != '\0'; i++) {
        dst[i] = src[i];
    }
    for (; i < n; i++) {
        dst[i] = '\0';
    }
    return dst;
}

char *strcat(char *dst, const char *src) {
    char *p = dst + strlen(dst);
    while ((*p++ = *src++) != '\0') {}
    return dst;
}

char *strncat(char *dst, const char *src, size_t n) {
    char *p = dst + strlen(dst);
    size_t i = 0;
    while (i < n && src[i] != '\0') {
        *p++ = src[i++];
    }
    *p = '\0';
    return dst;
}

int strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) {
        a++;
        b++;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == '\0' || b[i] == '\0') {
            return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
        }
    }
    return 0;
}

static char to_lower_ch(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c + ('a' - 'A'));
    return c;
}

int strcasecmp(const char *a, const char *b) {
    while (*a && to_lower_ch(*a) == to_lower_ch(*b)) {
        a++;
        b++;
    }
    return (int)(uint8_t)to_lower_ch(*a) - (int)(uint8_t)to_lower_ch(*b);
}

char *strchr(const char *s, int c) {
    char ch = (char)c;
    while (*s) {
        if (*s == ch) return (char *)s;
        s++;
    }
    return (ch == '\0') ? (char *)s : NULL;
}

char *strrchr(const char *s, int c) {
    char ch = (char)c;
    const char *last = NULL;
    while (*s) {
        if (*s == ch) last = s;
        s++;
    }
    if (ch == '\0') return (char *)s;
    return (char *)last;
}

char *strstr(const char *haystack, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0) return (char *)haystack;
    for (const char *h = haystack; *h; h++) {
        if (strncmp(h, needle, nlen) == 0) {
            return (char *)h;
        }
    }
    return NULL;
}

static void fmt_emit(char *buf, size_t size, size_t *pos, char ch) {
    if (buf && size > 0 && *pos + 1 < size) {
        buf[*pos] = ch;
    }
    (*pos)++;
}

static void fmt_emit_padded(char *buf, size_t size, size_t *pos,
                            const char *str, size_t len,
                            int width, bool left_align, char pad_char) {
    int pad = (width > (int)len) ? (width - (int)len) : 0;
    if (!left_align) {
        for (int i = 0; i < pad; i++) fmt_emit(buf, size, pos, pad_char);
    }
    for (size_t i = 0; i < len; i++) {
        fmt_emit(buf, size, pos, str[i]);
    }
    if (left_align) {
        for (int i = 0; i < pad; i++) fmt_emit(buf, size, pos, ' ');
    }
}

static size_t fmt_uint(char *tmp, uint64_t val, uint32_t base, bool upper) {
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char rev[64];
    size_t n = 0;
    if (val == 0) {
        tmp[0] = '0';
        return 1;
    }
    while (val > 0 && n < sizeof(rev)) {
        rev[n++] = digits[val % base];
        val /= base;
    }
    for (size_t i = 0; i < n; i++) {
        tmp[i] = rev[n - 1 - i];
    }
    return n;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    size_t pos = 0;
    if (!fmt) {
        if (buf && size > 0) buf[0] = '\0';
        return 0;
    }

    for (const char *p = fmt; *p; p++) {
        if (*p != '%') {
            fmt_emit(buf, size, &pos, *p);
            continue;
        }
        p++;
        if (*p == '\0') break;
        if (*p == '%') {
            fmt_emit(buf, size, &pos, '%');
            continue;
        }

        bool left_align = false;
        bool zero_pad = false;
        while (*p == '-' || *p == '0') {
            if (*p == '-') left_align = true;
            if (*p == '0') zero_pad = true;
            p++;
        }

        int width = 0;
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            p++;
        }

        int length = 0; /* 0=int, 1=long, 2=long long, 3=size_t */
        if (*p == 'l') {
            length = 1;
            p++;
            if (*p == 'l') {
                length = 2;
                p++;
            }
        } else if (*p == 'z') {
            length = 3;
            p++;
        }

        char spec = *p;
        char pad_char = (zero_pad && !left_align) ? '0' : ' ';
        char tmp[72];

        switch (spec) {
            case 'c': {
                char c = (char)va_arg(ap, int);
                fmt_emit_padded(buf, size, &pos, &c, 1, width, left_align, ' ');
                break;
            }
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                fmt_emit_padded(buf, size, &pos, s, strlen(s), width, left_align, ' ');
                break;
            }
            case 'd':
            case 'i': {
                int64_t val;
                if (length == 2) val = va_arg(ap, long long);
                else if (length == 1) val = va_arg(ap, long);
                else if (length == 3) val = (int64_t)va_arg(ap, ssize_t);
                else val = va_arg(ap, int);

                bool neg = false;
                uint64_t uval;
                if (val < 0) {
                    neg = true;
                    uval = (uint64_t)(-(val + 1)) + 1ULL;
                } else {
                    uval = (uint64_t)val;
                }
                size_t len = fmt_uint(tmp + 1, uval, 10, false);
                if (neg && zero_pad && !left_align) {
                    fmt_emit(buf, size, &pos, '-');
                    fmt_emit_padded(buf, size, &pos, tmp + 1, len,
                                    width > 0 ? width - 1 : 0, false, '0');
                } else if (neg) {
                    tmp[0] = '-';
                    fmt_emit_padded(buf, size, &pos, tmp, len + 1, width, left_align, pad_char);
                } else {
                    fmt_emit_padded(buf, size, &pos, tmp + 1, len, width, left_align, pad_char);
                }
                break;
            }
            case 'u': {
                uint64_t val;
                if (length == 2) val = va_arg(ap, unsigned long long);
                else if (length == 1) val = va_arg(ap, unsigned long);
                else if (length == 3) val = (uint64_t)va_arg(ap, size_t);
                else val = va_arg(ap, unsigned int);

                size_t len = fmt_uint(tmp, val, 10, false);
                fmt_emit_padded(buf, size, &pos, tmp, len, width, left_align, pad_char);
                break;
            }
            case 'x':
            case 'X': {
                uint64_t val;
                if (length == 2) val = va_arg(ap, unsigned long long);
                else if (length == 1) val = va_arg(ap, unsigned long);
                else if (length == 3) val = (uint64_t)va_arg(ap, size_t);
                else val = va_arg(ap, unsigned int);

                size_t len = fmt_uint(tmp, val, 16, spec == 'X');
                fmt_emit_padded(buf, size, &pos, tmp, len, width, left_align, pad_char);
                break;
            }
            case 'p': {
                uintptr_t ptr = (uintptr_t)va_arg(ap, void *);
                tmp[0] = '0';
                tmp[1] = 'x';
                size_t len = fmt_uint(tmp + 2, (uint64_t)ptr, 16, false);
                fmt_emit_padded(buf, size, &pos, tmp, len + 2, width, left_align, ' ');
                break;
            }
            default:
                fmt_emit(buf, size, &pos, '%');
                fmt_emit(buf, size, &pos, spec);
                break;
        }
    }

    if (buf && size > 0) {
        size_t nul = (pos < size) ? pos : (size - 1);
        buf[nul] = '\0';
    }
    return (int)pos;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int ret = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return ret;
}

int atoi(const char *s) {
    return (int)atoll(s);
}

int64_t atoll(const char *s) {
    int64_t val = 0;
    bool neg = false;
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { neg = true; s++; }
    else if (*s == '+') { s++; }
    while (*s >= '0' && *s <= '9') {
        val = val * 10 + (*s - '0');
        s++;
    }
    return neg ? -val : val;
}
