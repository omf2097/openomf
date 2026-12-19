#ifndef OMF_PLATFORM_PATHS_H
#define OMF_PLATFORM_PATHS_H

#include "utils/str.h"
#include <stdbool.h>

bool omf_get_base_path(str *dst);
bool omf_get_pref_path(str *dst, const char *org, const char *app);

#endif // OMF_PLATFORM_PATHS_H
