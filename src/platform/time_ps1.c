#include "platform/time.h"
#include "utils/log.h"

#include <psxapi.h>
#include <psxetc.h>
#include <psxgpu.h>

static volatile uint64_t ps1_ticks_ms = 0;
static bool ps1_timer_initialized = false;

static void ps1_vsync_tick(void) {
    // ~16.67 ms per frame at 60 Hz (NTSC); 20 ms at 50 Hz (PAL)
    ps1_ticks_ms += (GetVideoMode() == MODE_PAL) ? 20 : 17;
}

bool time_init(void) {
    if(!ps1_timer_initialized) {
        ps1_ticks_ms = 0;
        VSyncCallback(ps1_vsync_tick);
        ps1_timer_initialized = true;
        log_info("Initialized PS1 VSync timer");
    }
    return true;
}

void time_close(void) {
    if(ps1_timer_initialized) {
        VSyncCallback(NULL);
        ps1_timer_initialized = false;
    }
}

uint64_t time_ms(void) {
    return ps1_ticks_ms;
}

void time_sleep_ms(uint32_t milliseconds) {
    const uint64_t target = ps1_ticks_ms + milliseconds;
    while(ps1_ticks_ms < target) {
        VSync(0);
    }
}
