/* Just enough to run a 32-bit x86 Linux process without a 32-bit C library.
 * Only for tests: this machine has none installed. */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>

int main(int argc, char** argv);
long sys3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
void bare_exit(int code) {
    for (;;) sys3(252, code, 0, 0);
}
__asm__(".globl _start\n_start:\n xorl %ebp,%ebp\n movl %esp,%eax\n andl $-16,%esp\n subl $12,%esp\n pushl %eax\n call bare_main\n");
__attribute__((used)) void bare_main(int* sp) { bare_exit(main(sp[0], (char**)(sp + 1))); }

/* Addresses from 0x20000000 up, like LINEAR memory on the 3DS. */
void* bare_map(size_t size) {
    static uint32_t next = 0x20000000;
    size = (size + 4095) & ~(size_t)4095;
    uint32_t args[6] = {next, size, 3, 0x32, (uint32_t)-1, 0};
    long r = sys3(90, (long)args, 0, 0); /* old mmap */
    if (r != (long)next) bare_exit(9);
    next += size + 4096;
    return (void*)r;
}

#define OWN __attribute__((used))
OWN void* memcpy(void* restrict d, const void* restrict s, size_t n) {
    void* r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
OWN void* memmove(void* d, const void* s, size_t n) {
    if ((uintptr_t)d - (uintptr_t)s >= n) return memcpy(d, s, n);
    for (char* a = d; n--;) a[n] = ((const char*)s)[n];
    return d;
}
OWN void* memset(void* d, int c, size_t n) {
    void* r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
OWN int memcmp(const void* a, const void* b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n--; x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
OWN size_t strlen(const char* s) { size_t n = 0; while (s[n]) n++; return n; }
OWN int strncmp(const char* a, const char* b, size_t n) {
    for (; n--; a++, b++) if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    return 0;
}
OWN int strcmp(const char* a, const char* b) { return strncmp(a, b, (size_t)-1); }
OWN char* strncpy(char* d, const char* s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
OWN char* strcpy(char* d, const char* s) { return memcpy(d, s, strlen(s) + 1); }
OWN char* strcat(char* d, const char* s) { strcpy(d + strlen(d), s); return d; }
OWN char* strchr(const char* s, int c) {
    for (;; s++) { if (*s == (char)c) return (char*)s; if (!*s) return NULL; }
}
OWN size_t strcspn(const char* s, const char* ends) {
    size_t n = 0;
    while (s[n] && !strchr(ends, s[n])) n++;
    return n;
}
OWN char* strstr(const char* s, const char* p) {
    size_t n = strlen(p);
    for (; *s; s++) if (!strncmp(s, p, n)) return (char*)s;
    return n ? NULL : (char*)s;
}

/* 64-bit division, which the compiler calls by these names. */
static uint64_t divmod(uint64_t n, uint64_t d, uint64_t* rem) {
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = r << 1 | (n >> i & 1);
        if (r >= d) r -= d, q |= 1ull << i;
    }
    if (rem) *rem = r;
    return q;
}
static uint64_t mag(int64_t v) { return v < 0 ? 0 - (uint64_t)v : (uint64_t)v; }
uint64_t __udivdi3(uint64_t a, uint64_t b) { return divmod(a, b, NULL); }
uint64_t __umoddi3(uint64_t a, uint64_t b) { uint64_t r; divmod(a, b, &r); return r; }
uint64_t __udivmoddi4(uint64_t a, uint64_t b, uint64_t* r) { return divmod(a, b, r); }
int64_t __divdi3(int64_t a, int64_t b) { uint64_t q = divmod(mag(a), mag(b), NULL); return (a < 0) != (b < 0) ? -(int64_t)q : (int64_t)q; }
int64_t __moddi3(int64_t a, int64_t b) { uint64_t r; divmod(mag(a), mag(b), &r); return a < 0 ? -(int64_t)r : (int64_t)r; }
int64_t __divmoddi4(int64_t a, int64_t b, int64_t* r) { *r = __moddi3(a, b); return __divdi3(a, b); }

/* %d %i %u %x %X %p %s %c with width, precision, 0, -, l, ll, z. A float
 * (%f) comes without width. */
int vsnprintf(char* restrict out, size_t max, const char* restrict f, va_list ap) {
    size_t at = 0;
#define PUT(c) do { if (at + 1 < max) out[at] = (char)(c); at++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        int left = 0, zero = 0, width = 0, prec = -1, longs = 0;
        for (f++;; f++) { if (*f == '-') left = 1; else if (*f == '0') zero = 1; else break; }
        while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0';
        if (*f == '.') {
            prec = 0, f++;
            if (*f == '*') prec = va_arg(ap, int), f++;
            else while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0';
        }
        while (*f == 'l' || *f == 'z' || *f == 'h') longs += *f == 'l', f++;
        char buf[24], *s = buf + 23;
        size_t n;
        *s = 0;
        int neg = 0;
        if (*f == 's') {
            s = va_arg(ap, char*);
            for (n = 0; (prec < 0 || n < (size_t)prec) && s[n]; n++) {}
            zero = 0;
        } else if (*f == 'c') {
            *--s = (char)va_arg(ap, int), n = 1;
        } else if (*f == '%') {
            *--s = '%', n = 1;
        } else if (*f == 'f') {
            double d = va_arg(ap, double);
            neg = d < 0;
            if (neg) d = -d;
            for (int i = 0; i < prec; i++) d *= 10;
            uint64_t v = (uint64_t)(d + 0.5);
            for (int i = 0; i < prec; i++, v /= 10) *--s = (char)('0' + v % 10);
            if (prec > 0) *--s = '.';
            do *--s = (char)('0' + v % 10); while (v /= 10);
            n = (size_t)(buf + 23 - s);
        } else {
            uint64_t v;
            unsigned base = 10;
            if (*f == 'd' || *f == 'i') {
                int64_t i = longs > 1 ? va_arg(ap, long long) : va_arg(ap, int);
                neg = i < 0, v = mag(i);
            } else {
                v = longs > 1 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned);
                if (*f != 'u') base = 16;
            }
            do *--s = (*f == 'X' ? "0123456789ABCDEF" : "0123456789abcdef")[v % base]; while (v /= base);
            n = (size_t)(buf + 23 - s);
        }
        int pad = width - (int)n - neg;
        if (!left && !zero) while (pad-- > 0) PUT(' ');
        if (neg) PUT('-');
        if (!left && zero) while (pad-- > 0) PUT('0');
        while (n--) PUT(*s++);
        if (left) while (pad-- > 0) PUT(' ');
    }
    if (max) out[at < max ? at : max - 1] = 0;
    return (int)at;
}
int snprintf(char* restrict out, size_t max, const char* restrict f, ...) {
    va_list ap;
    va_start(ap, f);
    int n = vsnprintf(out, max, f, ap);
    va_end(ap);
    return n;
}
