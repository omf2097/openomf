#include "platform/path.h"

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
