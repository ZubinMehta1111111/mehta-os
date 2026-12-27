#include "kstring.h"

void *kmemset(void *dst, int val, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) p[i] = (uint8_t)val;
    return dst;
}

void *kmemcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

int kmemcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    for (size_t i = 0; i < n; i++) {
        if (pa[i] != pb[i]) return (int)pa[i] - (int)pb[i];
    }
    return 0;
}

size_t kstrlen(const char *s) {
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

int kstrcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int kstrncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == '\0' || b[i] == '\0') {
            return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
        }
    }
    return 0;
}

char *kstrcpy(char *dst, const char *src) {
    char *d = dst;
    while ((*d++ = *src++) != '\0') {}
    return dst;
}

char *kstrncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i] != '\0'; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = '\0';
    return dst;
}

const char *kstrchr(const char *s, int c) {
    if (!s) return NULL;
    while (*s) {
        if (*s == (char)c) return s;
        s++;
    }
    return (c == 0) ? s : NULL;
}

static void emit_char(char *buf, size_t size, size_t *pos, char c) {
    if (*pos + 1 < size) {
        buf[*pos] = c;
    }
    (*pos)++;
}

static void emit_padded(char *buf, size_t size, size_t *pos,
                        const char *str, size_t len, int width, bool left_align) {
    int pad = (width > (int)len) ? (width - (int)len) : 0;
    if (!left_align) {
        for (int i = 0; i < pad; i++) emit_char(buf, size, pos, ' ');
    }
    for (size_t i = 0; i < len; i++) emit_char(buf, size, pos, str[i]);
    if (left_align) {
        for (int i = 0; i < pad; i++) emit_char(buf, size, pos, ' ');
    }
}

static size_t format_uint(uint32_t val, uint32_t base, char *tmp) {
    static const char digits[] = "0123456789abcdef";
    char rev[16];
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

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    size_t pos = 0;
    if (!buf || size == 0 || !fmt) return 0;

    while (*fmt) {
        if (*fmt != '%') {
            emit_char(buf, size, &pos, *fmt++);
            continue;
        }
        fmt++;
        bool left_align = false;
        if (*fmt == '-') {
            left_align = true;
            fmt++;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        char spec = *fmt++;
        if (spec == '\0') break;

        if (spec == '%') {
            emit_char(buf, size, &pos, '%');
        } else if (spec == 'c') {
            char c = (char)va_arg(ap, int);
            emit_padded(buf, size, &pos, &c, 1, width, left_align);
        } else if (spec == 's') {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            emit_padded(buf, size, &pos, s, kstrlen(s), width, left_align);
        } else if (spec == 'u') {
            char tmp[16];
            size_t len = format_uint(va_arg(ap, uint32_t), 10, tmp);
            emit_padded(buf, size, &pos, tmp, len, width, left_align);
        } else if (spec == 'x') {
            char tmp[16];
            size_t len = format_uint(va_arg(ap, uint32_t), 16, tmp);
            emit_padded(buf, size, &pos, tmp, len, width, left_align);
        } else if (spec == 'd') {
            int32_t v = va_arg(ap, int32_t);
            char tmp[16];
            size_t off = 0;
            uint32_t uv;
            if (v < 0) {
                tmp[off++] = '-';
                uv = (uint32_t)(-(v + 1)) + 1u;
            } else {
                uv = (uint32_t)v;
            }
            size_t len = format_uint(uv, 10, tmp + off) + off;
            emit_padded(buf, size, &pos, tmp, len, width, left_align);
        } else {
            emit_char(buf, size, &pos, '%');
            emit_char(buf, size, &pos, spec);
        }
    }

    if (pos < size) {
        buf[pos] = '\0';
    } else {
        buf[size - 1] = '\0';
    }
    return (int)pos;
}

int ksnprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = kvsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return r;
}
