#include "platform/path.h"
#include "utils/path.h"

bool omf_get_base_path(str *dst) {
    str_from_c(dst, "");
    return true;
}

bool omf_get_pref_path(str *dst, const char *org, const char *app) {
    (void)org;
    (void)app;
    str_from_c(dst, "bu00:");
    return true;
}

bool path_create_tmpdir(path *p) {
    (void)p;
    return false;
}

bool path_resolve(path *p) {
    (void)p;
    return true;
}

bool path_is_directory(const path *p) {
    (void)p;
    return false;
}

bool path_is_file(const path *p) {
    (void)p;
    return false;
}

bool path_exists(const path *p) {
    (void)p;
    return false;
}

bool path_unlink(const path *p) {
    (void)p;
    return false;
}

bool path_mkdir(const path *p) {
    (void)p;
    return false;
}

bool path_rmdir(const path *p) {
    (void)p;
    return false;
}

bool path_glob(const path *dir, list *results, const char *pattern) {
    (void)dir;
    (void)results;
    (void)pattern;
    return false;
}

FILE *path_fopen(const path *file, const char *mode) {
    return fopen(file->buf, mode);
}

bool path_filesize(const path *file, size_t *size) {
    FILE *handle = fopen(file->buf, "rb");
    if(handle == NULL) {
        return false;
    }
    if(fseek(handle, 0, SEEK_END) != 0) {
        fclose(handle);
        return false;
    }
    long len = ftell(handle);
    fclose(handle);
    if(len < 0) {
        return false;
    }
    *size = (size_t)len;
    return true;
}

bool path_read_file(const path *file, char *buffer, size_t size) {
    FILE *handle = fopen(file->buf, "rb");
    if(handle == NULL) {
        return false;
    }
    bool success = (fread(buffer, 1, size, handle) == size);
    fclose(handle);
    return success;
}
