#include "platform/mutex.h"

omf_mutex *omf_mutex_create(void) {
    return NULL;
}

void omf_mutex_destroy(omf_mutex *mutex) {
    (void)mutex;
}

bool omf_mutex_lock(omf_mutex *mutex) {
    (void)mutex;
    return 0;
}

void omf_mutex_unlock(omf_mutex *mutex) {
    (void)mutex;
}
