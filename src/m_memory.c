/* Copyright (c) 1997-1999 Miller Puckette.
* For information on usage and redistribution, and for a DISCLAIMER OF ALL
* WARRANTIES, see the file, "LICENSE.txt," in this distribution.  */

#include <stdlib.h>
#include <string.h>
#include "m_pd.h"
#if (defined LOUD) || (defined DEBUGMEM)
# include <stdio.h>
#endif

/* getbytes(), resizebytes() and freebytes() are the external ABI: externals
may also free() or realloc() what getbytes() returned, or hand malloc()'d
memory to resizebytes() or freebytes(), with calls that bind to the C library.
By default they are calloc(), realloc() and free().

A host whose executable serves malloc() from a private allocator that
externals do not see (ossia score keeps one local to its executable) defines
PD_SYSTEM_ALLOCATOR: these functions then use the C library's own allocator,
glibc's __libc_* functions, the zone that owns the block on Apple, and the
UCRT's exports on Windows (the executable may define and import-patch the
plain names).  This breaks the mixed calls above under a process-wide
interposer such as AddressSanitizer or a preloaded allocator, so it is off by
default.

Memory that never reaches an external uses pd_private_getbytes() and
pd_private_freebytes(), which stay on calloc() and free(): with
PD_SYSTEM_ALLOCATOR, the host's allocator. */
#if defined(PD_SYSTEM_ALLOCATOR) && PD_SYSTEM_ALLOCATOR
# if defined(__GLIBC__)
extern void *__libc_calloc(size_t, size_t);
extern void *__libc_realloc(void *, size_t);
extern void __libc_free(void *);
#  define PD_CALLOC __libc_calloc
#  define PD_REALLOC __libc_realloc
#  define PD_FREE __libc_free
# elif defined(__APPLE__)
#  include <malloc/malloc.h>
static void *pd_zone_calloc(size_t n, size_t size)
{
    return malloc_zone_calloc(malloc_default_zone(), n, size);
}
static void *pd_zone_realloc(void *p, size_t size)
{
    malloc_zone_t *zone = p ? malloc_zone_from_ptr(p) : 0;
    return malloc_zone_realloc(zone ? zone : malloc_default_zone(), p, size);
}
static void pd_zone_free(void *p)
{
    malloc_zone_t *zone = p ? malloc_zone_from_ptr(p) : 0;
    if (zone)
        malloc_zone_free(zone, p);
    else
        free(p);
}
#  define PD_CALLOC pd_zone_calloc
#  define PD_REALLOC pd_zone_realloc
#  define PD_FREE pd_zone_free
# elif defined(_WIN32)
#  include <windows.h>
typedef void *(*t_pd_calloc_fn)(size_t, size_t);
typedef void *(*t_pd_realloc_fn)(void *, size_t);
typedef void (*t_pd_free_fn)(void *);
static INIT_ONCE pd_crt_once = INIT_ONCE_STATIC_INIT;
static t_pd_calloc_fn pd_crt_calloc;
static t_pd_realloc_fn pd_crt_realloc;
static t_pd_free_fn pd_crt_free;
    /* resolved once, so that the three always come from the same place */
static BOOL CALLBACK pd_crt_init(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    HMODULE ucrt = GetModuleHandleW(L"ucrtbase.dll");
    FARPROC c = ucrt ? GetProcAddress(ucrt, "calloc") : 0;
    FARPROC r = ucrt ? GetProcAddress(ucrt, "realloc") : 0;
    FARPROC f = ucrt ? GetProcAddress(ucrt, "free") : 0;
    (void)once; (void)param; (void)ctx;
    if (c && r && f)
    {
        pd_crt_calloc = (t_pd_calloc_fn)(void (*)(void))c;
        pd_crt_realloc = (t_pd_realloc_fn)(void (*)(void))r;
        pd_crt_free = (t_pd_free_fn)(void (*)(void))f;
    }
    else    /* not a UCRT process: the plain names are the C library's */
    {
        pd_crt_calloc = calloc;
        pd_crt_realloc = realloc;
        pd_crt_free = free;
    }
    return TRUE;
}
static void *pd_win_calloc(size_t n, size_t size)
{
    InitOnceExecuteOnce(&pd_crt_once, pd_crt_init, 0, 0);
    return pd_crt_calloc(n, size);
}
static void *pd_win_realloc(void *p, size_t size)
{
    InitOnceExecuteOnce(&pd_crt_once, pd_crt_init, 0, 0);
    return pd_crt_realloc(p, size);
}
static void pd_win_free(void *p)
{
    InitOnceExecuteOnce(&pd_crt_once, pd_crt_init, 0, 0);
    pd_crt_free(p);
}
#  define PD_CALLOC pd_win_calloc
#  define PD_REALLOC pd_win_realloc
#  define PD_FREE pd_win_free
# else
#  error "PD_SYSTEM_ALLOCATOR is not supported on this platform"
# endif
#else
# define PD_CALLOC calloc
# define PD_REALLOC realloc
# define PD_FREE free
#endif

/* #define DEBUGMEM */
#ifdef DEBUGMEM
static int totalmem = 0;
#endif

void *getbytes(size_t nbytes)
{
    void *ret;
    if (nbytes < 1) nbytes = 1;
    ret = (void *)PD_CALLOC(nbytes, 1);
#ifdef LOUD
    fprintf(stderr, "new  %lx %d\n", (int)ret, nbytes);
#endif /* LOUD */
#ifdef DEBUGMEM
    totalmem += nbytes;
#endif
    if (!ret)
        post("pd: getbytes() failed -- out of memory");
    return (ret);
}

void *getzbytes(size_t nbytes)  /* obsolete name */
{
    return (getbytes(nbytes));
}

void *copybytes(const void *src, size_t nbytes)
{
    void *ret;
    ret = getbytes(nbytes);
    if (nbytes && ret)
        memcpy(ret, src, nbytes);
    return (ret);
}

void *resizebytes(void *old, size_t oldsize, size_t newsize)
{
    void *ret;
    if (newsize < 1) newsize = 1;
    if (oldsize < 1) oldsize = 1;
    ret = (void *)PD_REALLOC((char *)old, newsize);
    if (newsize > oldsize && ret)
        memset(((char *)ret) + oldsize, 0, newsize - oldsize);
#ifdef LOUD
    fprintf(stderr, "resize %lx %d --> %lx %d\n", (int)old, oldsize, (int)ret, newsize);
#endif /* LOUD */
#ifdef DEBUGMEM
    totalmem += (newsize - oldsize);
#endif
    if (!ret)
        post("pd: resizebytes() failed -- out of memory");
    return (ret);
}

void freebytes(void *fatso, size_t nbytes)
{
    if (nbytes == 0)
        nbytes = 1;
#ifdef LOUD
    fprintf(stderr, "free %lx %d\n", (int)fatso, nbytes);
#endif /* LOUD */
#ifdef DEBUGMEM
    totalmem -= nbytes;
#endif
    PD_FREE(fatso);
}

void *pd_private_getbytes(size_t nbytes)
{
#if defined(PD_SYSTEM_ALLOCATOR) && PD_SYSTEM_ALLOCATOR
    void *ret;
    if (nbytes < 1) nbytes = 1;
    if (!(ret = calloc(nbytes, 1)))
        post("pd: getbytes() failed -- out of memory");
    return (ret);
#else
    return (getbytes(nbytes));
#endif
}

void pd_private_freebytes(void *x, size_t nbytes)
{
#if defined(PD_SYSTEM_ALLOCATOR) && PD_SYSTEM_ALLOCATOR
    (void)nbytes;
    free(x);
#else
    freebytes(x, nbytes);
#endif
}

#ifdef DEBUGMEM
void glob_foo(void *dummy, t_symbol *s, int argc, t_atom *argv)
{
    fprintf(stderr, "total mem %d\n", totalmem);
}
#endif
