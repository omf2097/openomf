/**
 * @file compat.h
 * @brief Platform compatibility definitions.
 * @details Provides type definitions and includes that may vary across platforms.
 *          Ensures consistent availability of char16_t and char32_t types.
 * @copyright MIT License
 * @date 2026
 * @author OpenOMF Project
 */

#ifndef COMPAT_H
#define COMPAT_H

#include <stdio.h>
#include <string.h>

#ifdef PSN00BSDK
#include "utils/compat_ps1.h"
#else
#include <errno.h>
#include <inttypes.h>
#include <time.h>
#endif

#include <assert.h>
#ifndef static_assert
#define static_assert _Static_assert
#endif

#ifdef OMF_HAVE_UCHAR_H
#include <uchar.h>
#else
// Use standard integer types when the C11 uchar.h header is unavailable.
#include <stdint.h>
typedef uint_least16_t char16_t;
typedef uint_least32_t char32_t;
#endif

// Tell the compiler that the marked a function takes printf- or scanf-style
// arguments
#if defined(__GNUC__)
#define ATTR_FORMAT_PRINTF(fmt_idx, args_idx) __attribute__((format(printf, fmt_idx, args_idx)))
#define ATTR_FORMAT_SCANF(fmt_idx, args_idx) __attribute__((format(scanf, fmt_idx, args_idx)))
#define ATTR_NONNULL(args_idx) __attribute__((nonnull(args_idx)))
#else
#define ATTR_FORMAT_PRINTF(fmt_idx, args_idx)
#define ATTR_FORMAT_SCANF(fmt_idx, args_idx)
#define ATTR_NONNULL(args_idx)
#endif

#if defined(_WIN32) && defined(_WIN64)
#define PRI_SIZE_T PRIu64
#define PRI_PTRDIFF_T PRId64
#elif defined(_WIN32)
#define PRI_SIZE_T PRIu32
#define PRI_PTRDIFF_T PRId32
#else
#define PRI_SIZE_T "zu"
#define PRI_PTRDIFF_T "zd"
#endif

#endif // COMPAT_H
