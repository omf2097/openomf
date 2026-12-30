#include "platform/mutex.h"

#include <SDL_mutex.h>

omf_mutex *omf_mutex_create(void) {
    return (omf_mutex *)SDL_CreateMutex();
}

void omf_mutex_destroy(omf_mutex *mutex) {
    if(mutex != NULL) {
        SDL_DestroyMutex((SDL_mutex *)mutex);
    }
}

int omf_mutex_lock(omf_mutex *mutex) {
    return SDL_LockMutex((SDL_mutex *)mutex);
}

int omf_mutex_unlock(omf_mutex *mutex) {
    if(mutex != NULL) {
        return SDL_UnlockMutex((SDL_mutex *)mutex);
    }
    return -1;
}
