#include "platform/mutex.h"
#include <stddef.h>

omf_mutex *omf_mutex_create(void) {
    return NULL;
}

void omf_mutex_destroy(omf_mutex *mutex) {
    (void)mutex;
}

int omf_mutex_lock(omf_mutex *mutex) {
    (void)mutex;
    return 0;
}

int omf_mutex_unlock(omf_mutex *mutex) {
    (void)mutex;
    return 0;
}
