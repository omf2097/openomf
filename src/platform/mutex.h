#ifndef OMF_MUTEX_H
#define OMF_MUTEX_H

#include <stdbool.h>

typedef struct omf_mutex omf_mutex;

omf_mutex *omf_mutex_create(void);
void omf_mutex_destroy(omf_mutex *mutex);
int omf_mutex_lock(omf_mutex *mutex);
void omf_mutex_unlock(omf_mutex *mutex);

#endif // OMF_MUTEX_H
