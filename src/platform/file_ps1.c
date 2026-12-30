#include "utils/compat.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/fcntl.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include <psxapi.h>
#pragma GCC diagnostic pop

struct _OMF_FILE {
    int fd;
    long pos;
    long size;
    bool eof;
    int err;
};

static long query_fd_size(int fd) {
    long cur = lseek(fd, 0, SEEK_CUR);
    long end = lseek(fd, 0, SEEK_END);
    if(cur >= 0) {
        lseek(fd, cur, SEEK_SET);
    }
    return end;
}

FILE *fopen(const char *path, const char *mode) {
    if(!path || !mode) {
        errno = EINVAL;
        return NULL;
    }
    int flags = 0;
    bool write_mode = false;
    if(strchr(mode, '+')) {
        flags = FREAD | FWRITE;
        write_mode = (mode[0] == 'w' || mode[0] == 'a');
    } else if(mode[0] == 'w' || mode[0] == 'a') {
        flags = FWRITE;
        write_mode = true;
    } else {
        flags = FREAD;
    }
    if(write_mode) {
        flags |= FCREATE;
    }

    int fd = open(path, flags);
    if(fd < 0) {
        errno = ENOENT;
        return NULL;
    }

    struct _OMF_FILE *f = calloc(1, sizeof(struct _OMF_FILE));
    if(!f) {
        close(fd);
        errno = ENOMEM;
        return NULL;
    }
    f->fd = fd;
    f->size = query_fd_size(fd);
    if(mode[0] == 'a' && f->size > 0) {
        f->pos = lseek(fd, 0, SEEK_END);
    }
    return f;
}

int fclose(FILE *stream) {
    if(!stream) {
        return EOF;
    }
    if(stream != stdin && stream != stdout && stream != stderr) {
        if(stream->fd >= 0) {
            close(stream->fd);
        }
        free(stream);
    }
    return 0;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream) {
    if(!stream || !ptr || size == 0 || nmemb == 0) {
        return 0;
    }
    size_t total = size * nmemb;
    int n = read(stream->fd, ptr, (int)total);
    if(n < 0) {
        stream->err = EIO;
        return 0;
    }
    if((size_t)n < total) {
        stream->eof = true;
    }
    stream->pos += n;
    return (size_t)n / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream) {
    if(!stream || !ptr || size == 0 || nmemb == 0) {
        return 0;
    }
    if(stream == stdout || stream == stderr) {
        const char *cbuf = (const char *)ptr;
        size_t total = size * nmemb;
        for(size_t i = 0; i < total; i++) {
            putchar(cbuf[i]);
        }
        return nmemb;
    }
    size_t total = size * nmemb;
    int n = write(stream->fd, (void *)ptr, (int)total);
    if(n < 0) {
        stream->err = EIO;
        return 0;
    }
    stream->pos += n;
    if(stream->pos > stream->size) {
        stream->size = stream->pos;
    }
    return (size_t)n / size;
}

int fseek(FILE *stream, long offset, int whence) {
    if(!stream || stream == stdin || stream == stdout || stream == stderr) {
        return -1;
    }
    long res = lseek(stream->fd, offset, whence);
    if(res < 0) {
        stream->err = EIO;
        return -1;
    }
    stream->pos = res;
    stream->eof = false;
    return 0;
}

long ftell(FILE *stream) {
    if(!stream) {
        return -1;
    }
    return stream->pos;
}

void rewind(FILE *stream) {
    if(stream) {
        fseek(stream, 0, SEEK_SET);
        stream->err = 0;
    }
}

int feof(FILE *stream) {
    return stream ? (stream->eof ? 1 : 0) : 1;
}

int ferror(FILE *stream) {
    return stream ? stream->err : EINVAL;
}

void clearerr(FILE *stream) {
    if(stream) {
        stream->eof = false;
        stream->err = 0;
    }
}

int fflush(FILE *stream) {
    (void)stream;
    return 0;
}

char *fgets(char *s, int size, FILE *stream) {
    if(!s || size <= 0 || !stream) {
        return NULL;
    }
    int i = 0;
    while(i < size - 1) {
        char c;
        if(fread(&c, 1, 1, stream) != 1) {
            break;
        }
        s[i++] = c;
        if(c == '\n') {
            break;
        }
    }
    if(i == 0) {
        return NULL;
    }
    s[i] = '\0';
    return s;
}

int fputs(const char *s, FILE *stream) {
    if(!s || !stream) {
        return EOF;
    }
    size_t len = strlen(s);
    return (fwrite(s, 1, len, stream) == len) ? 0 : EOF;
}

int fputc(int c, FILE *stream) {
    unsigned char ch = (unsigned char)c;
    return (fwrite(&ch, 1, 1, stream) == 1) ? ch : EOF;
}

int vfprintf(FILE *stream, const char *format, va_list ap) {
    char buf[512];
    int len = vsnprintf(buf, sizeof(buf), format, ap);
    if(len < 0) {
        return len;
    }
    size_t out_len = (size_t)len < sizeof(buf) ? (size_t)len : sizeof(buf) - 1;
    if(stream == stdout || stream == stderr || stream == NULL) {
        printf("%s", buf);
        return len;
    }
    fwrite(buf, 1, out_len, stream);
    return len;
}

int fprintf(FILE *stream, const char *format, ...) {
    va_list ap;
    va_start(ap, format);
    int ret = vfprintf(stream, format, ap);
    va_end(ap);
    return ret;
}

int vfscanf(FILE *stream, const char *format, va_list ap) {
    (void)stream;
    (void)format;
    (void)ap;
    return EOF;
}

int remove(const char *pathname) {
    if(!pathname) {
        return -1;
    }
    return erase(pathname) ? 0 : -1;
}
