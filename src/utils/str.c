#include "utils/str.h"
#include "utils/allocator.h"
#include "utils/compat.h"
#include "utils/log.h"
#include "utils/miscmath.h"
#include "utils/path.h"

#include <assert.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STR_STACK_SIZE sizeof(str)
// NOTE: fbstring has 2 flag bits so they can signal their "large" (>255 byte)
// string copy-on-write semantics. Hopefully we don't need that optimization.
#define STR_FLAGBIT_COUNT 1

// ------------------------ Memory Layout ------------------------

// here are both str string representations, "normal" and then "small":
//+------------+------------+------------+------------+------------+-----------+
//| char *data              | size_t size             | capacity               |
//+------------+------------+------------+------------+------------+-----------+
//| char small[]                                                   | spare     |
//+------------+------------+------------+------------+------------+-----------+
//
// `spare` is shorthand for referring to the last index of the small array, and
// will become the null terminating byte when the small string is at capacity.
// In a small string, `spare` counts the unused bytes.. the spare capacity.
//
// There is a flag bit to signal small/normal at the very end of the structure,
// overlapping both capacity and spare. Because small strings must have a null
// byte as their final byte for termination, a flag bit of 0 signals "small,"
// and a bit of 1 signals "large."
//
// Since the flag bits are stored in the last bits of capacity/spare, they are
// the most significant bits on little-endian architectures and least signif.
// on big-endian.

// ------------------------ Basic Accessors ------------------------

// access the 'spare' field described in the above memory layout.
// Do not add new calls to this function even on known-small strings, as
// seperating the flag bits from the spare capacity is finicky work.
//
// Use instead: str_issmall() or str_size().
static inline uint8_t str_smallspare(str const *s) {
    uint8_t spare;
    memcpy(&spare, &s->ssmall[STR_STACK_SIZE - 1], 1);
    return spare;
}

// access the heap-allocated capacity of a "normal" string.
// meaningless for small strings, which always have a capacity of STR_STACK_SIZE.
static inline size_t str_normalcapacity(str const *s) {
#ifdef BIG_ENDIAN_BUILD
    // last bit (LSB) of capacity contains flag bit. mask it off.
    return s->normal.capacity >> STR_FLAGBIT_COUNT << STR_FLAGBIT_COUNT;
#else
    // last bit (MSB) of capacity contains flag bit. shift it off.
    return s->normal.capacity << STR_FLAGBIT_COUNT;
#endif
}

// Sets the capacity and flag bits of a normal (heap-allocated) string.
static inline void str_normalsetcapacity(str *s, size_t capacity) {
    // capacity's least significant bits must be zero, so we can repurpose them
    // as flag bits. This is guaranteed by str_roundupcapacity.
    assert((capacity & ((1 << STR_FLAGBIT_COUNT) - 1)) == 0);
#ifdef BIG_ENDIAN_BUILD
    // use last bit (LSB) of capacity as flag bit
    size_t flag = 1;
    s->normal.capacity = capacity | flag;
#else
    // use last bit (MSB) of capacity as flag bit
    size_t flag = SIZE_MAX ^ (SIZE_MAX >> 1);
    // shift LSB of input capacity off, as we know its never set.
    s->normal.capacity = (capacity >> 1) | flag;
#endif
}

// Sets the size (a la str_size) and flag bits of a small string.
static inline void str_smallsetsize(str *s, uint8_t size) {
    assert(size < STR_STACK_SIZE);
    uint8_t spare = STR_STACK_SIZE - 1 - size;
#ifdef BIG_ENDIAN_BUILD
    // shift spare over to create zero flag bits on the end of spare.
    spare <<= STR_FLAGBIT_COUNT;
#else
    // no-op, flag bits are MSB on little-endian; and are already zeroed.
#endif
    memcpy(&s->ssmall[STR_STACK_SIZE - 1], &spare, 1);
}

static bool str_issmall(str const *s) {
    // last bit of capacity contains flag bits
    // 0 is "small", 1 is "normal"
#ifdef BIG_ENDIAN_BUILD
    // last bit is least significant
    return (str_smallspare(s) & 0x01) == 0;
#else
    // last bit is most significant
    return (str_smallspare(s) & 0x80) == 0;
#endif
}

size_t str_size(str const *s) {
    uint8_t spare = str_smallspare(s);
#ifdef BIG_ENDIAN_BUILD
    // shift away the flag bits.
    spare >>= STR_FLAGBIT_COUNT;
#else
    // no-op on little endian, because the flag bits (MSB) are zero for small strings.
#endif
    return str_issmall(s) ? (STR_STACK_SIZE - 1 - spare) : s->normal.size;
}

static inline char *str_ptr(str *s) {
    return str_issmall(s) ? s->ssmall : s->normal.data;
}

char const *str_c(str const *s) {
    return str_issmall(s) ? s->ssmall : s->normal.data;
}

static inline void str_zero(str *s) {
    str_ptr(s)[str_size(s)] = '\0';
}

static inline size_t str_roundupcapacity(size_t capacity) {
    // we could set granularity even larger, if we wanted to realloc less often (& use more memory).
    size_t const granularity = 1 << STR_FLAGBIT_COUNT;
    // round up to nearest multiple of granularity (a power of 2)
    return (capacity + (granularity - 1)) & ~(granularity - 1);
}

// ------------------------ Create & destroy ------------------------

// destructively resizes str to size
// returns a char * which the caller must write size non-null bytes to, followed by a null byte.
static char *str_resize_buffer(str *s, size_t size) {
    const size_t size_with_zero = size + 1;
    const bool become_small = size_with_zero <= STR_STACK_SIZE;
    const bool is_small = str_issmall(s);
    if(become_small && is_small) {
        str_smallsetsize(s, size);
        return s->ssmall;
    } else if(become_small && !is_small) {
        omf_free(s->normal.data);
        str_smallsetsize(s, size);
        return s->ssmall;
    } else if(!become_small && is_small) {
        const size_t capacity = str_roundupcapacity(size_with_zero);
        str_normalsetcapacity(s, capacity);
        s->normal.data = omf_malloc(capacity);
        s->normal.size = size;
        return s->normal.data;
    } else /* if(!become_small && !is_small) */ {
        if(size_with_zero > str_normalcapacity(s)) {
            const size_t capacity = str_roundupcapacity(size_with_zero);
            str_normalsetcapacity(s, capacity);
            s->normal.data = omf_realloc(s->normal.data, capacity);
        }
        s->normal.size = size;
        return s->normal.data;
    }
}

// resizes str to size while preserving the contents (or as much will fit)
static void str_resize_and_copy_buffer(str *s, size_t size) {
    const size_t size_with_zero = size + 1;
    const bool become_small = size_with_zero <= STR_STACK_SIZE;
    const bool is_small = str_issmall(s);
    if(become_small && is_small) {
        str_smallsetsize(s, size);
    } else if(become_small && !is_small) {
        char *old_data = s->normal.data;
        memcpy(s->ssmall, old_data, size);
        str_smallsetsize(s, size);
        omf_free(old_data);
    } else if(!become_small && is_small) {
        // can't write to s until we've copied s->small to the heap
        const size_t capacity = str_roundupcapacity(size_with_zero);
        char *const data = omf_malloc(capacity);
        memcpy(data, s->ssmall, STR_STACK_SIZE);
        s->normal.data = data;
        str_normalsetcapacity(s, capacity);
        s->normal.size = size;
    } else /* if (!become_small && !is_small) */ {
        if(size_with_zero > str_normalcapacity(s)) {
            const size_t capacity = str_roundupcapacity(size_with_zero);
            str_normalsetcapacity(s, capacity);
            s->normal.data = omf_realloc(s->normal.data, capacity);
        }
        s->normal.size = size;
    }
}

void str_create(str *s) {
    memset(s, 0, sizeof(str));
    str_smallsetsize(s, 0);
}

void str_from(str *dst, const str *src) {
    str_from_buf(dst, str_c(src), str_size(src));
}

void str_from_buf(str *dst, const char *buf, size_t len) {
    str_create(dst);
    memcpy(str_resize_buffer(dst, len), buf, len);
    str_zero(dst);
}

bool str_from_file(str *dst, const path *file_path) {
    size_t size;
    if(!path_filesize(file_path, &size)) {
        log_error("Unable to get size of file '%s'", path_c(file_path));
        return false;
    }
    str_create(dst);
    if(!path_read_file(file_path, str_resize_buffer(dst, size), size)) {
        log_error("Unable to read file '%s'", path_c(file_path));
        str_free(dst);
        return false;
    }
    str_zero(dst);
    return true;
}

ATTR_FORMAT_PRINTF(2, 3) ATTR_NONNULL(2) void str_format(str *dst, const char *format, ...) {
    va_list args1;
    va_list args2;

    // Find size for the printf output. Make sure to copy the variadic
    // args for the next vsnprintf call.
    va_start(args1, format);
    va_copy(args2, args1);
    const int size = vsnprintf(NULL, 0, format, args1);
    va_end(args1);

    // vsnprintf may return -1 for errors, catch that here.
    if(size < 0) {
        crash("Call to vsnprintf returned -1");
    }

    // Make sure there is enough room for our vsnprintf call plus ending NULL,
    // then render the output to our new buffer.
    vsnprintf(str_resize_buffer(dst, size), size + 1, format, args2);
    va_end(args2);
}

void str_from_format(str *dst, const char *format, ...) {
    va_list args1;
    va_list args2;

    // Find size for the printf output. Make sure to copy the variadic
    // args for the next vsnprintf call.
    va_start(args1, format);
    va_copy(args2, args1);
    const int size = vsnprintf(NULL, 0, format, args1);
    va_end(args1);

    // vsnprintf may return -1 for errors, catch that here.
    if(size < 0) {
        crash("Call to vsnprintf returned -1");
    }

    // Make sure there is enough room for our vsnprintf call plus ending NULL,
    // then render the output to our new buffer.
    str_create(dst);
    vsnprintf(str_resize_buffer(dst, size), size + 1, format, args2);
    va_end(args2);
}

void str_append_format(str *dst, const char *format, ...) {
    int size;
    va_list args1;
    va_list args2;

    // Find size for the printf output. Make sure to copy the variadic
    // args for the next vsnprintf call.
    va_start(args1, format);
    va_copy(args2, args1);
    size = vsnprintf(NULL, 0, format, args1);
    va_end(args1);

    // vsnprintf may return -1 for errors, catch that here.
    if(size < 0) {
        log_error("Call to vsnprintf returned -1");
        abort();
    }

    const size_t offset = str_size(dst);

    // Make sure there is enough room for existing contents + vsnprintf call + ending NULL
    str_resize_and_copy_buffer(dst, offset + size);
    vsnprintf(str_ptr(dst) + offset, size + 1, format, args2);
    va_end(args2);
}

void str_from_slice(str *dst, const str *src, size_t start, size_t end) {
    assert(dst != src);
    assert(start < end);
    size_t src_len = str_size(src);
    if(end > src_len) {
        end = src_len;
    }
    if(start > end) {
        start = end;
    }
    size_t len = end - start;
    str_from_buf(dst, str_c(src) + start, len);
}

void str_free(str *dst) {
    if(dst == NULL) {
        return;
    }
    if(!str_issmall(dst)) {
        omf_free(dst->normal.data);
    }
    memset(dst, 0, sizeof(str));
}

// ------------------------ Modification ------------------------

void str_toupper(str *dst) {
    char *const ptr = str_ptr(dst);
    const size_t len = str_size(dst);
    for(size_t i = 0; i < len; i++) {
        ptr[i] = toupper(ptr[i]);
    }
}

void str_tolower(str *dst) {
    char *const ptr = str_ptr(dst);
    const size_t len = str_size(dst);
    for(size_t i = 0; i < len; i++) {
        ptr[i] = tolower(ptr[i]);
    }
}

// Returns the new length after stripping trailing whitespace
static size_t _rstrip_len(const str *src) {
    size_t len = str_size(src);
    const char *ptr = str_c(src);
    while(len > 0 && isspace((unsigned char)ptr[len - 1])) {
        len--;
    }
    return len;
}

void str_rstrip(str *dst) {
    // This is simple, just reduce size and set ending 0.
    const size_t new_len = _rstrip_len(dst);
    str_resize_and_copy_buffer(dst, new_len);
    str_zero(dst);
}

// Returns the number of leading whitespace characters to skip
static size_t _lstrip_len(const str *src) {
    const size_t len = str_size(src);
    const char *ptr = str_c(src);
    for(size_t i = 0; i < len; i++) {
        if(!isspace((unsigned char)ptr[i])) {
            return i;
        }
    }
    return len;
}

void str_lstrip(str *dst) {
    // More complex. Move data first (memmove!), then reduce size.
    const size_t skip = _lstrip_len(dst);
    if(skip == 0) {
        return; // Nothing to strip
    }
    char *ptr = str_ptr(dst);
    const size_t len = str_size(dst);
    const size_t new_len = len - skip;
    memmove(ptr, ptr + skip, new_len);
    str_resize_and_copy_buffer(dst, new_len);
    str_zero(dst);
}

void str_strip(str *dst) {
    str_rstrip(dst);
    str_lstrip(dst);
}

void str_append(str *dst, const str *src) {
    assert(dst != src);
    str_append_buf(dst, str_c(src), str_size(src));
}

void str_append_buf(str *dst, const char *buf, size_t len) {
    const size_t offset = str_size(dst);
    str_resize_and_copy_buffer(dst, offset + len);
    memcpy(str_ptr(dst) + offset, buf, len);
    str_zero(dst);
}

bool str_find_next(const str *string, char find, size_t *pos) {
    const char *const ptr = str_c(string);
    const size_t len = str_size(string);
    for(size_t i = *pos; i < len; i++) {
        if(ptr[i] == find) {
            *pos = i;
            return true;
        }
    }
    return false;
}

void str_cut(str *dst, size_t len) {
    size_t dst_len = str_size(dst);
    if(len > dst_len) {
        len = dst_len;
    }
    dst_len -= len;
    str_resize_and_copy_buffer(dst, dst_len);
    str_zero(dst);
}

void str_cut_left(str *dst, size_t len) {
    size_t dst_len = str_size(dst);
    if(len > dst_len) {
        len = dst_len;
    }
    char *ptr = str_ptr(dst);
    dst_len -= len;
    memmove(ptr, &ptr[len], dst_len);
    str_resize_and_copy_buffer(dst, dst_len);
    str_zero(dst);
}

void str_truncate(str *dst, size_t max_len) {
    const size_t old_len = str_size(dst);
    if(old_len > max_len) {
        str_resize_and_copy_buffer(dst, max_len);
        str_zero(dst);
    }
}

void str_replace(str *dst, const char *seek, const char *replacement, int limit) {
    const size_t seek_len = strlen(seek);
    const size_t replacement_len = strlen(replacement);
    assert(seek_len > 0);
    int found = 0;
    ptrdiff_t diff = replacement_len - (ptrdiff_t)seek_len;
    size_t current_pos = 0;
    size_t len = str_size(dst);
    while(str_find_next(dst, seek[0], &current_pos) && (found < limit || limit < 0)) {
        if(strncmp(str_ptr(dst) + current_pos, seek, seek_len) == 0) {
            if(diff > 0) { // Grow first, before move.
                len += diff;
                str_resize_and_copy_buffer(dst, len);
            }
            char *ptr = str_ptr(dst) + current_pos;
            memmove(ptr + replacement_len, ptr + seek_len, len - current_pos - max2(seek_len, replacement_len));
            memcpy(ptr, replacement, replacement_len);

            if(diff < 0) { // defer actual resize til after the loop
                len += diff;
            }

            found++;
            current_pos += replacement_len;
        } else {
            current_pos++;
        }
    }
    if(diff < 0 && found) { // Reduce after all is done.
        str_resize_and_copy_buffer(dst, len);
    }
    str_zero(dst);
}

// ------------------------ Getters ------------------------

bool str_first_of(const str *string, char find, size_t *pos) {
    const char *const ptr = str_c(string);
    const size_t len = str_size(string);
    for(size_t i = 0; i < len; i++) {
        if(ptr[i] == find) {
            *pos = i;
            return true;
        }
    }
    return false;
}

bool str_last_of(const str *string, char find, size_t *pos) {
    const char *const ptr = str_c(string);
    const size_t len = str_size(string);
    for(size_t i = 0; i < len; i++) {
        const size_t tmp = len - i - 1;
        if(ptr[tmp] == find) {
            *pos = tmp;
            return true;
        }
    }
    return false;
}

bool str_equal(const str *a, const str *b) {
    const size_t len = str_size(a);
    if(len != str_size(b)) {
        return false;
    }
    const char *const ptr_a = str_c(a);
    const char *const ptr_b = str_c(b);
    if(memcmp(ptr_a, ptr_b, len) != 0) {
        return false;
    }
    return true;
}

bool str_equal_buf(const str *a, const char *buf, size_t len) {
    if(str_size(a) != len) {
        return false;
    }
    const char *const ptr = str_c(a);
    if(memcmp(ptr, buf, len) != 0) {
        return false;
    }
    return true;
}

char str_at(const str *string, size_t pos) {
    if(pos >= str_size(string)) {
        return '\0';
    }
    const char *const ptr = str_c(string);
    return ptr[pos];
}

bool str_delete_at(str *string, size_t pos) {
    size_t len = str_size(string);
    if(pos >= len) {
        return false;
    }
    char *const buf = str_ptr(string);
    const size_t n = len - pos - 1;
    memmove(&buf[pos], &buf[pos + 1], n);
    len--;
    str_resize_and_copy_buffer(string, len);
    str_zero(string);
    return true;
}

bool str_set_at(str *string, size_t pos, char value) {
    if(pos >= str_size(string)) {
        return false;
    }
    char *buf = str_ptr(string);
    buf[pos] = value;
    return true;
}

void str_set_c(str *string, const char *value) {
    const size_t size = strlen(value);
    memcpy(str_resize_buffer(string, size), value, size);
    str_zero(string);
}

void str_set(str *string, const str *value) {
    const size_t size = str_size(value);
    memcpy(str_resize_buffer(string, size), str_c(value), size);
    str_zero(string);
}

bool str_insert_at(str *string, size_t pos, char value) {
    const size_t len = str_size(string);
    if(pos > len) {
        return false;
    }
    str_resize_and_copy_buffer(string, len + 1);
    str_zero(string);
    char *const buf = str_ptr(string);
    const size_t n = len - pos;
    memmove(&buf[pos + 1], &buf[pos], n);
    buf[pos] = value;
    return true;
}

bool str_insert_buf_at(str *dst, size_t pos, const char *src, size_t src_len) {
    const size_t len = str_size(dst);
    if(pos > len) {
        return false;
    }
    const size_t n = len - pos;
    str_resize_and_copy_buffer(dst, len + src_len);
    str_zero(dst);
    char *const buf = str_ptr(dst);
    memmove(&buf[pos + src_len], &buf[pos], n);
    memcpy(&buf[pos], src, src_len);
    return true;
}

void str_free_cb(void *ptr) {
    str_free((str *)ptr);
}

void str_split(vector *dst, const str *src, char ch, bool skip_empty) {
    vector_create_with_size_cb(dst, sizeof(str), 1, str_free_cb);
    iterator it;
    str buf;
    str *part;
    str_create(&buf);
    str_split_iter_begin(&it, src, ch, &buf, skip_empty);
    foreach(it, part) {
        str_from(vector_append_ptr(dst), part);
    }
    str_free(&buf);
}

void str_split_c(vector *dst, const char *src, char ch, bool skip_empty) {
    str tmp;
    str_from_c(&tmp, src);
    str_split(dst, &tmp, ch, skip_empty);
    str_free(&tmp);
}

// ------------------------ Type conversion ------------------------

bool str_to_float(const str *string, float *result) {
    char *end;
    const char *const ptr = str_c(string);
    *result = strtof(ptr, &end);
    return (ptr != end);
}

bool str_to_long(const str *string, long *result) {
    char *end;
    const char *const ptr = str_c(string);
    *result = strtol(ptr, &end, 10);
    return (ptr != end);
}

bool str_to_int(const str *string, int *result) {
    long value;
    bool got = str_to_long(string, &value);
    if(got) {
        *result = clamp_long_to_int(value);
    }
    return got;
}

bool str_starts_with(const str *src, const char *prefix) {
    const size_t prefix_len = strlen(prefix);
    if(str_size(src) < prefix_len) {
        return false;
    }
    const char *const ptr = str_c(src);
    return memcmp(ptr, prefix, prefix_len) == 0;
}

bool str_ends_with(const str *src, const char *suffix) {
    const size_t suffix_len = strlen(suffix);
    const size_t src_len = str_size(src);
    if(src_len < suffix_len) {
        return false;
    }
    const char *const ptr = str_c(src);
    return memcmp(ptr + (src_len - suffix_len), suffix, suffix_len) == 0;
}

bool str_match(const str *test, const char *pattern) {
    const char *string = str_c(test);
    while(*string != '\0' && *pattern != '\0') {
        if(*string == *pattern) {
            string++;
            pattern++;
            continue;
        }
        if(*pattern == '*') {
            if(*(pattern + 1) == '\0') {
                return true;
            }
            if(strcmp(string, pattern + 1) == 0) {
                pattern++;
            } else {
                string++;
            }
            continue;
        }
        return false;
    }
    if(*pattern == '*') {
        pattern++;
    }
    return *string == '\0' && *pattern == '\0';
}

static int strcmp_i(char const *s1, char const *s2) {
    while(*s1 != '\0' && *s2 != '\0' && tolower(*s1) == tolower(*s2)) {
        s1++;
        s2++;
    }
    return tolower(*s1) - tolower(*s2);
}

bool str_imatch(const str *test, const char *pattern) {
    const char *string = str_c(test);
    while(*string != '\0' && *pattern != '\0') {
        if(tolower(*string) == tolower(*pattern)) {
            string++;
            pattern++;
            continue;
        }
        if(*pattern == '*') {
            if(*(pattern + 1) == '\0') {
                return true;
            }
            if(strcmp_i(string, pattern + 1) == 0) {
                pattern++;
            } else {
                string++;
            }
            continue;
        }
        return false;
    }
    if(*pattern == '*') {
        pattern++;
    }
    return *string == '\0' && *pattern == '\0';
}

// ------------------------ Split iterator ------------------------

static void *str_split_iter_next(iterator *it) {
    const str *src = it->data;
    const size_t start = (size_t)it->inow;
    str *part = it->vnow;
    size_t end = start;
    if(!str_find_next(src, (char)it->arg, &end)) {
        end = str_size(src);
        it->ended = 1;
    }
    str_truncate(part, 0);
    str_append_buf(part, str_c(src) + start, end - start);
    it->inow = (int)(end + 1);
    return part;
}

static void *str_split_iter_next_nonempty(iterator *it) {
    while(!it->ended) {
        str *part = str_split_iter_next(it);
        if(str_size(part) > 0) {
            return part;
        }
    }
    return NULL;
}

void str_split_iter_begin(iterator *it, const str *src, char ch, str *part, bool skip_empty) {
    it->data = src;
    it->vnow = part;
    it->inow = 0;
    it->ended = 0;
    it->arg = ch;
    it->next = skip_empty ? str_split_iter_next_nonempty : str_split_iter_next;
    it->peek = NULL;
    it->prev = NULL;
}
