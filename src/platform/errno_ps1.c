#include "utils/compat.h"

int errno = 0;
FILE *stdin = NULL;
FILE *stdout = NULL;
FILE *stderr = NULL;

__attribute__((noreturn)) void exit(int status) {
    while(1)
        ;
}
