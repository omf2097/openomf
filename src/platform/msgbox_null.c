#include "platform/msgbox.h"
#include "utils/compat.h"
#include <stdarg.h>
#include <stdio.h>

void err_msgbox(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "... Exiting\n");
    va_end(args);
}
