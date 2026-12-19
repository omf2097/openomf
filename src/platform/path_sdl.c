#include "platform/path.h"
#include <SDL.h>

bool omf_get_base_path(str *dst) {
    char *base = SDL_GetBasePath();
    if(base) {
        str_from_c(dst, base);
        SDL_free(base);
        return true;
    }
    return false;
}

bool omf_get_pref_path(str *dst, const char *org, const char *app) {
    char *pref = SDL_GetPrefPath(org, app);
    if(pref) {
        str_from_c(dst, pref);
        SDL_free(pref);
        return true;
    }
    return false;
}
