#ifndef CA_WAMR_PLATFORM_H
#define CA_WAMR_PLATFORM_H

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The mod runtime and allocator are called on the game's simulation thread. */
typedef uintptr_t korp_tid;
typedef int korp_mutex;
typedef int korp_cond;
typedef int korp_rwlock;
typedef int korp_sem;
typedef int os_file_handle;
typedef int os_raw_file_handle;
typedef struct ca_dir_stream *os_dir_stream;
typedef int bh_socket_t;
#define BH_THREAD_DEFAULT_PRIORITY 0
#define BH_APPLET_PRESERVED_STACK_SIZE (32 * 1024)
#define OS_THREAD_MUTEX_INITIALIZER 0
#define os_thread_local_attribute
#define BH_HAS_DLFCN 0
static inline os_file_handle os_get_invalid_handle(void) { return -1; }
#if defined(__wasi__)
#include <wasi/api.h>
#define _PLATFORM_WASI_TYPES_H
#endif

int os_getpagesize(void);
#endif
