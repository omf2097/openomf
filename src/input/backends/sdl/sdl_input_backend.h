/**
 * @file sdl_backend.h
 * @brief SDL2 input backend
 * @copyright MIT License
 * @date 2026
 * @author OpenOMF Project
 */

#ifndef SDL_INPUT_BACKEND_H
#define SDL_INPUT_BACKEND_H

#include "input/backends/input_backend.h"

void sdl_input_backend_set_callbacks(input_backend *sdl_backend);

#endif // SDL_INPUT_BACKEND_H
