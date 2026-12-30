#ifndef MIGUEL_STRING_H
#define MIGUEL_STRING_H

#include <stdarg.h>
#include "types.h"

void *memcpy(void *dst, const void *src, size_t n);
void *fast_memcpy64(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
void *memset32(uint32_t *dst, uint32_t val, size_t count);
void *memmove(void *dst, const void *src, size_t n);
int   memcmp(const void *a, const void *b, size_t n);

size_t strlen(const char *s);
size_t strnlen(const char *s, size_t maxlen);
char  *strcpy(char *dst, const char *src);
char  *strncpy(char *dst, const char *src, size_t n);
char  *strcat(char *dst, const char *src);
char  *strncat(char *dst, const char *src, size_t n);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);
int    strcasecmp(const char *a, const char *b);
char  *strchr(const char *s, int c);
char  *strrchr(const char *s, int c);
char  *strstr(const char *haystack, const char *needle);

int    vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int    snprintf(char *buf, size_t size, const char *fmt, ...);

int     atoi(const char *s);
int64_t atoll(const char *s);

#endif /* MIGUEL_STRING_H */
