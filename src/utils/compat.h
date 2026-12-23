/**
 * @file compat.h
 * @brief Platform compatibility definitions.
 * @details Provides type definitions and includes that may vary across platforms.
 *          Ensures consistent availability of char16_t and char32_t types.
 * @copyright MIT License
 * @date 2026
 * @author OpenOMF Project
 */

#ifndef COMPAT_H
#define COMPAT_H

#include <stdio.h>

#ifndef PSN00BSDK
#include <inttypes.h>
#include <time.h>
#else
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#define PRId8 "d"
#define PRId16 "d"
#define PRId32 "ld"
#define PRId64 "lld"
#define PRIi8 "i"
#define PRIi16 "i"
#define PRIi32 "li"
#define PRIi64 "lli"
#define PRIu8 "u"
#define PRIu16 "u"
#define PRIu32 "lu"
#define PRIu64 "llu"
#define PRIx8 "x"
#define PRIx16 "x"
#define PRIx32 "lx"
#define PRIx64 "llx"
#define PRIX8 "X"
#define PRIX16 "X"
#define PRIX32 "lX"
#define PRIX64 "llX"
#endif

#ifdef PSN00BSDK

static inline void qsort(void *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *)) {
    unsigned char *arr = (unsigned char *)base;
    if(nmemb < 2 || size == 0) {
        return;
    }
    for(size_t i = 1; i < nmemb; i++) {
        size_t j = i;
        while(j > 0 && compar(arr + (j - 1) * size, arr + j * size) > 0) {
            unsigned char *a = arr + (j - 1) * size;
            unsigned char *b = arr + j * size;
            for(size_t k = 0; k < size; k++) {
                unsigned char tmp = a[k];
                a[k] = b[k];
                b[k] = tmp;
            }
            j--;
        }
    }
}

static inline float strtof(const char *nptr, char **endptr) {
    const char *s = nptr;
    while(*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\f' || *s == '\v') {
        s++;
    }
    float sign = 1.0f;
    if(*s == '-') {
        sign = -1.0f;
        s++;
    } else if(*s == '+') {
        s++;
    }
    float val = 0.0f;
    int any = 0;
    while(*s >= '0' && *s <= '9') {
        val = val * 10.0f + (float)(*s - '0');
        s++;
        any = 1;
    }
    if(*s == '.') {
        s++;
        float place = 0.1f;
        while(*s >= '0' && *s <= '9') {
            val += (float)(*s - '0') * place;
            place *= 0.1f;
            s++;
            any = 1;
        }
    }
    if((*s == 'e' || *s == 'E') && any) {
        s++;
        int exp_sign = 1;
        if(*s == '-') {
            exp_sign = -1;
            s++;
        } else if(*s == '+') {
            s++;
        }
        int exp = 0;
        while(*s >= '0' && *s <= '9') {
            exp = exp * 10 + (*s - '0');
            s++;
        }
        float pow10 = 1.0f;
        while(exp-- > 0) {
            pow10 *= 10.0f;
        }
        val = (exp_sign < 0) ? (val / pow10) : (val * pow10);
    }
    if(endptr) {
        *endptr = (char *)(any ? s : nptr);
    }
    return sign * val;
}

static inline int atoi(const char *nptr) {
    return (int)strtol(nptr, NULL, 10);
}

static inline long atol(const char *nptr) {
    return strtol(nptr, NULL, 10);
}

typedef long time_t;

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

static inline time_t time(time_t *tloc) {
    if(tloc) {
        *tloc = 0;
    }
    return 0;
}

static inline double difftime(time_t time1, time_t time0) {
    return (double)(time1 - time0);
}

static inline struct tm *localtime(const time_t *timep) {
    (void)timep;
    static struct tm zero_tm = {0, 0, 0, 1, 0, 97, 0, 0, 0};
    return &zero_tm;
}

static inline size_t strftime(char *s, size_t max, const char *format, const struct tm *tm) {
    (void)format;
    (void)tm;
    if(max > 0 && s) {
        s[0] = '\0';
    }
    return 0;
}

typedef struct _OMF_FILE FILE;
#ifndef EOF
#define EOF (-1)
#endif

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include <psxapi.h>
#pragma GCC diagnostic pop

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

FILE *fopen(const char *path, const char *mode);
int fclose(FILE *stream);
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);
int fseek(FILE *stream, long offset, int whence);
long ftell(FILE *stream);
void rewind(FILE *stream);
int feof(FILE *stream);
int ferror(FILE *stream);
void clearerr(FILE *stream);
int fflush(FILE *stream);
char *fgets(char *s, int size, FILE *stream);
int fputs(const char *s, FILE *stream);
int fputc(int c, FILE *stream);
int fprintf(FILE *stream, const char *format, ...);
int vfprintf(FILE *stream, const char *format, va_list ap);
int vfscanf(FILE *stream, const char *format, va_list ap);
int remove(const char *pathname);
int rename(const char *oldpath, const char *newpath);

__attribute__((noreturn)) void abort(void);
__attribute__((noreturn)) void exit(int status);
#endif

#include <assert.h>
#ifndef static_assert
#define static_assert _Static_assert
#endif

#ifdef PSN00BSDK
extern int errno;
#define EPERM 1
#define ENOENT 2
#define EIO 5
#define EBADF 9
#define ENOMEM 12
#define EACCES 13
#define EEXIST 17
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENOSPC 28
#define ERANGE 34

static inline char *getenv(const char *name) {
    (void)name;
    return NULL;
}

static inline char *strerror(int errnum) {
    (void)errnum;
    return "PS1 I/O error";
}

#else
#include <errno.h>
#endif

#include <string.h>

#ifdef OMF_HAVE_UCHAR_H
#include <uchar.h>
#else
// Use standard integer types when the C11 uchar.h header is unavailable.
#include <stdint.h>
typedef uint_least16_t char16_t;
typedef uint_least32_t char32_t;
#endif

// Tell the compiler that the marked a function takes printf- or scanf-style
// arguments
#if defined(__GNUC__)
#define ATTR_FORMAT_PRINTF(fmt_idx, args_idx) __attribute__((format(printf, fmt_idx, args_idx)))
#define ATTR_FORMAT_SCANF(fmt_idx, args_idx) __attribute__((format(scanf, fmt_idx, args_idx)))
#define ATTR_NONNULL(args_idx) __attribute__((nonnull(args_idx)))
#else
#define ATTR_FORMAT_PRINTF(fmt_idx, args_idx)
#define ATTR_FORMAT_SCANF(fmt_idx, args_idx)
#define ATTR_NONNULL(args_idx)
#endif

#if defined(_WIN32) && defined(_WIN64)
#define PRI_SIZE_T PRIu64
#define PRI_PTRDIFF_T PRId64
#elif defined(_WIN32)
#define PRI_SIZE_T PRIu32
#define PRI_PTRDIFF_T PRId32
#else
#define PRI_SIZE_T "zu"
#define PRI_PTRDIFF_T "zd"
#endif

#endif // COMPAT_H
