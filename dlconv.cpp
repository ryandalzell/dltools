/*
 * Description: yuv conversion functions
 * Author     : Ryan Dalzell
 * Copyright  : (c) 2011 4i2i Communications Ltd.
 */

#include <string.h>
#include <unistd.h>
#include <pthread.h>

#include "dlutil.h"
#include "dlconv.h"

#ifdef HAVE_LIBYUV
#include <libyuv.h>
#endif

#if defined(__x86_64__) || defined(__i386__)
#define HAVE_SSSE3_PACK
#include <immintrin.h>
#endif

/* max numner 0f threads used to pack one picture
 * the 16 came from a 40 thread machine
 * when packing with simd, 2 is sufficient as it is limited by memory bandwidth
 */
#define CONVERT_THREADS 16
#define SIMD_CONVERT_THREADS 2

static void convert_i444_uyvy(const unsigned char *i444, unsigned char *uyvy, int width, int height)
{
    const unsigned char *yuv[3] = {i444};
    for (int y=0; y<height; y++) {
        yuv[1] = i444 + width*height + width*y;
        yuv[2] = i444 + width*height*2 + width*y;
        for (int x=0; x<width/2; x++) {
            *(uyvy++) = *yuv[1];
            *(uyvy++) = *(yuv[0]++);
            *(uyvy++) = *yuv[2];
            *(uyvy++) = *(yuv[0]++);
            yuv[1] += 2;
            yuv[2] += 2;
        }
    }
}

void convert_i420_uyvy(const unsigned char *i420, unsigned char *uyvy, int width, int height, pixelformat_t pixelformat)
{
    const unsigned char *yuv[3] = {i420};

    if (pixelformat==I444)
        return convert_i444_uyvy(i420, uyvy, width, height);

    /* otherwise for 4:2:0 and 4:2:2 */
    for (int y=0; y<height; y++) {
        if (pixelformat==I422) {
            yuv[1] = i420 + width*height + (width/2)*y;
            yuv[2] = i420 + width*height*6/4 + (width/2)*y;
        } else {
            yuv[1] = i420 + width*height + (width/2)*(y/2);
            yuv[2] = i420 + width*height*5/4 + (width/2)*(y/2);
        }
        for (int x=0; x<width/2; x++) {
            *(uyvy++) = *(yuv[1]++);
            *(uyvy++) = *(yuv[0]++);
            *(uyvy++) = *(yuv[2]++);
            *(uyvy++) = *(yuv[0]++);
        }
    }
}

/* read a 10-bit sample, repeating the last one to pad a short group, and clip it
   to the legal range as 0-3 and 1020-1023 are reserved for sdi timing references */
static inline uint32_t sample10(const uint16_t *plane, int i, int n)
{
    uint16_t v = plane[i<n? i : n-1] & 0x3ff;
    return uint32_t(v<4? 4 : v>1019? 1019 : v);
}

/* pack 10-bit planar yuv in separate planes into v210, honouring the plane strides */
void convert_yuv10_v210(const unsigned char *yuv[3], const int stride[3], unsigned char *v210, int width, int height, pixelformat_t pixelformat)
{
    convert_yuv10_v210_rows(yuv, stride, v210, ((width+47)/48)*128, width, height, pixelformat);
}

/* clip a 10-bit sample to the legal range, without the bounds check of sample10 */
static inline uint32_t clip10(uint16_t v)
{
    v &= 0x3ff;
    return uint32_t(v<4? 4 : v>1019? 1019 : v);
}

#ifdef HAVE_SSSE3_PACK
/* pack whole groups of six pixels with ssse3, each load reads two samples past its group so the caller keeps them inside the row */
__attribute__((target("ssse3")))
static void pack_v210_groups_ssse3(const uint16_t *ly, const uint16_t *cb, const uint16_t *cr, uint32_t *out, int groups)
{
    const __m128i mask = _mm_set1_epi16(0x3ff);
    const __m128i lo = _mm_set1_epi16(4);
    const __m128i hi = _mm_set1_epi16(1019);
    const char Z = -128;

    /* each 32-bit lane takes one sample, luma from y0-y7 and chroma from cb0-cb3,cr0-cr3 */
    const __m128i y20 = _mm_setr_epi8(Z,Z,Z,Z, 4,5,Z,Z, Z,Z,Z,Z, 10,11,Z,Z);
    const __m128i c20 = _mm_setr_epi8(8,9,Z,Z, Z,Z,Z,Z, 4,5,Z,Z, Z,Z,Z,Z);
    const __m128i y10 = _mm_setr_epi8(0,1,Z,Z, Z,Z,Z,Z, 6,7,Z,Z, Z,Z,Z,Z);
    const __m128i c10 = _mm_setr_epi8(Z,Z,Z,Z, 2,3,Z,Z, Z,Z,Z,Z, 12,13,Z,Z);
    const __m128i y00 = _mm_setr_epi8(Z,Z,Z,Z, 2,3,Z,Z, Z,Z,Z,Z, 8,9,Z,Z);
    const __m128i c00 = _mm_setr_epi8(0,1,Z,Z, Z,Z,Z,Z, 10,11,Z,Z, Z,Z,Z,Z);

    for (int g=0; g<groups; g++, ly+=6, cb+=3, cr+=3, out+=4) {
        __m128i y = _mm_loadu_si128((const __m128i *) ly);
        __m128i c = _mm_unpacklo_epi64(_mm_loadl_epi64((const __m128i *) cb), _mm_loadl_epi64((const __m128i *) cr));
        y = _mm_min_epi16(_mm_max_epi16(_mm_and_si128(y, mask), lo), hi);
        c = _mm_min_epi16(_mm_max_epi16(_mm_and_si128(c, mask), lo), hi);

        const __m128i w20 = _mm_or_si128(_mm_shuffle_epi8(y, y20), _mm_shuffle_epi8(c, c20));
        const __m128i w10 = _mm_or_si128(_mm_shuffle_epi8(y, y10), _mm_shuffle_epi8(c, c10));
        const __m128i w00 = _mm_or_si128(_mm_shuffle_epi8(y, y00), _mm_shuffle_epi8(c, c00));
        const __m128i w = _mm_or_si128(_mm_or_si128(_mm_slli_epi32(w20, 20), _mm_slli_epi32(w10, 10)), w00);
        _mm_storeu_si128((__m128i *) out, w);
    }
}
#endif

typedef struct {
    const unsigned char **yuv;
    const int *stride;
    unsigned char *v210;
    int rowbytes, width, chroma_shift;
    int y0, y1;
    bool ssse3;
} v210_job_t;

/* pack a range of rows */
static void *convert_v210_job(void *arg)
{
    const v210_job_t *j = (const v210_job_t *) arg;
    const int width = j->width;
    const int packedbytes = ((width+47)/48)*128;
    const int chroma_width = (width+1)/2;
    const int groups = width/6;

    for (int y=j->y0; y<j->y1; y++) {
        const uint16_t *ly = (const uint16_t *) (j->yuv[0] + j->stride[0]*y);
        const uint16_t *cb = (const uint16_t *) (j->yuv[1] + j->stride[1]*(y>>j->chroma_shift));
        const uint16_t *cr = (const uint16_t *) (j->yuv[2] + j->stride[2]*(y>>j->chroma_shift));
        uint32_t *out = (uint32_t *) (j->v210 + j->rowbytes*y);
        int g = 0;

#ifdef HAVE_SSSE3_PACK
        /* the simd loads read eight luma and four of each chroma, so stop where they would leave the row */
        if (j->ssse3) {
            int simd = (width-2)/6 < (chroma_width-1)/3? (width-2)/6 : (chroma_width-1)/3;
            if (simd>0) {
                pack_v210_groups_ssse3(ly, cb, cr, out, simd);
                g = simd;
                ly += 6*simd; cb += 3*simd; cr += 3*simd; out += 4*simd;
            }
        }
#endif

        /* every four words of v210 hold six pixels, whole groups need no bounds checks */
        for (; g<groups; g++, ly+=6, cb+=3, cr+=3) {
            *(out++) = clip10(cr[0])<<20 | clip10(ly[0])<<10 | clip10(cb[0]);
            *(out++) = clip10(ly[2])<<20 | clip10(cb[1])<<10 | clip10(ly[1]);
            *(out++) = clip10(cb[2])<<20 | clip10(ly[3])<<10 | clip10(cr[1]);
            *(out++) = clip10(ly[5])<<20 | clip10(cr[2])<<10 | clip10(ly[4]);
        }

        /* a short last group repeats the last sample */
        if (width%6) {
            const int x = groups*6, c = groups*3;
            *(out++) = sample10(cr,0,chroma_width-c)<<20 | sample10(ly,0,width-x)<<10 | sample10(cb,0,chroma_width-c);
            *(out++) = sample10(ly,2,width-x)<<20 | sample10(cb,1,chroma_width-c)<<10 | sample10(ly,1,width-x);
            *(out++) = sample10(cb,2,chroma_width-c)<<20 | sample10(ly,3,width-x)<<10 | sample10(cr,1,chroma_width-c);
            *(out++) = sample10(ly,5,width-x)<<20 | sample10(cr,2,chroma_width-c)<<10 | sample10(ly,4,width-x);
        }

        /* clear the padding at the end of the row */
        unsigned char *tail = (unsigned char *) out;
        memset(tail, 0, j->v210 + j->rowbytes*y + packedbytes - tail);
    }
    return NULL;
}

/* pack 10-bit planar yuv into rows of v210 which are rowbytes apart, so a field can be packed into every other row */
void convert_yuv10_v210_rows(const unsigned char *yuv[3], const int stride[3], unsigned char *v210, int rowbytes, int width, int height, pixelformat_t pixelformat)
{
    /* chroma is subsampled vertically in 4:2:0 but not in 4:2:2 */
    const int chroma_shift = pixelformat==YU15? 1 : 0;

#ifdef HAVE_SSSE3_PACK
    const bool ssse3 = __builtin_cpu_supports("ssse3");
#else
    const bool ssse3 = false;
#endif

    /* rows are independent, so large pictures are split between threads, one per core as a hyperthread adds little */
    int nthreads = (int) sysconf(_SC_NPROCESSORS_ONLN) / 2;
    if (nthreads>CONVERT_THREADS) nthreads = CONVERT_THREADS;
    if (ssse3 && nthreads>SIMD_CONVERT_THREADS) nthreads = SIMD_CONVERT_THREADS;
    if (nthreads<1 || (long)width*height<500000) nthreads = 1;

    v210_job_t jobs[CONVERT_THREADS];
    pthread_t threads[CONVERT_THREADS];
    bool started[CONVERT_THREADS] = {false};
    for (int i=0; i<nthreads; i++) {
        jobs[i] = (v210_job_t) { yuv, stride, v210, rowbytes, width, chroma_shift, height*i/nthreads, height*(i+1)/nthreads, ssse3 };
        /* the first job runs on this thread, and so does any which fails to start */
        if (i>0 && pthread_create(&threads[i], NULL, convert_v210_job, &jobs[i])==0)
            started[i] = true;
    }
    convert_v210_job(&jobs[0]);
    for (int i=1; i<nthreads; i++) {
        if (started[i])
            pthread_join(threads[i], NULL);
        else
            convert_v210_job(&jobs[i]);
    }
}

/* pack 10-bit planar yuv held in one contiguous buffer into v210 */
void convert_yu20_v210(const unsigned char *yu20, unsigned char *v210, int width, int height, pixelformat_t pixelformat)
{
    const uint16_t *luma = (const uint16_t *) yu20;

    /* the chroma planes are half width, and half height as well in 4:2:0 */
    const unsigned char *yuv[3];
    yuv[0] = (const unsigned char *) luma;
    yuv[1] = (const unsigned char *) (luma + width*height);
    yuv[2] = (const unsigned char *) (luma + (pixelformat==YU20? width*height*6/4 : width*height*5/4));
    const int stride[3] = { width*2, (width/2)*2, (width/2)*2 };

    convert_yuv10_v210(yuv, stride, v210, width, height, pixelformat);
}

void convert_yuv_uyvy(const unsigned char *yuv[3], unsigned char *uyvy, int width, int height, pixelformat_t pixelformat)
{
#ifndef HAVE_LIBYUV
    const unsigned char *ptr[3] = {yuv[0]};
    for (int y=0; y<height; y++) {
        if (pixelformat==I422) {
            ptr[1] = yuv[1] + (width/2)*y;
            ptr[2] = yuv[2] + (width/2)*y;
        } else {
            ptr[1] = yuv[1] + (width/2)*(y/2);
            ptr[2] = yuv[2] + (width/2)*(y/2);
        }
        for (int x=0; x<width/2; x++) {
            *(uyvy++) = *(ptr[1]++);
            *(uyvy++) = *(ptr[0]++);
            *(uyvy++) = *(ptr[2]++);
            *(uyvy++) = *(ptr[0]++);
        }
    }
#else
    switch (pixelformat) {
        case I420: libyuv::I420ToUYVY(yuv[0], width, yuv[1], width/2, yuv[2], width/2, uyvy, 2*width, width, height); break;
        case I422: libyuv::I422ToUYVY(yuv[0], width, yuv[1], width/2, yuv[2], width/2, uyvy, 2*width, width, height); break;
        case I444: convert_i444_uyvy(yuv[0], uyvy, width, height); break;   /* no suitable accelerated routine in libyuv */
        case YU15: convert_yu20_v210(yuv[0], uyvy, width, height, pixelformat); break;
        case YU20: convert_yu20_v210(yuv[0], uyvy, width, height, pixelformat); break;
        default  : dlexit("unknown pixel format in conversion: %s", pixelformatname[pixelformat]);
    }
#endif
}

/* convert 8-bit planar yuv with the plane strides into rows of uyvy which are rowbytes apart, so a field can be written into every other row */
void convert_yuv_uyvy_rows(const unsigned char *yuv[3], const int stride[3], unsigned char *uyvy, int rowbytes, int width, int height, pixelformat_t pixelformat)
{
#ifdef HAVE_LIBYUV
    switch (pixelformat) {
        case I420: libyuv::I420ToUYVY(yuv[0], stride[0], yuv[1], stride[1], yuv[2], stride[2], uyvy, rowbytes, width, height); return;
        case I422: libyuv::I422ToUYVY(yuv[0], stride[0], yuv[1], stride[1], yuv[2], stride[2], uyvy, rowbytes, width, height); return;
        default  : break;
    }
#endif
    if (pixelformat!=I420 && pixelformat!=I422)
        dlexit("unknown pixel format in conversion: %s", pixelformatname[pixelformat]);
    for (int y=0; y<height; y++) {
        const int c = pixelformat==I422? y : y/2;
        const unsigned char *ly = yuv[0] + stride[0]*y;
        const unsigned char *cb = yuv[1] + stride[1]*c;
        const unsigned char *cr = yuv[2] + stride[2]*c;
        unsigned char *out = uyvy + rowbytes*y;
        for (int x=0; x<width/2; x++) {
            *(out++) = *(cb++);
            *(out++) = *(ly++);
            *(out++) = *(cr++);
            *(out++) = *(ly++);
        }
    }
}

void convert_i420_uyvy_lumaonly(const unsigned char *i420, unsigned char *uyvy, int width, int height)
{
    for (int y=0; y<height; y++) {
        for (int x=0; x<width/2; x++) {
            *(uyvy++) = 0x80;
            *(uyvy++) = *(i420++);
            *(uyvy++) = 0x80;
            *(uyvy++) = *(i420++);
        }
    }
}

void convert_field_yuv_uyvy(const unsigned char *top[3], const unsigned char *bot[3], unsigned char *uyvy, int width, int height, pixelformat_t pixelformat)
{
    const unsigned char *ptr[2][3] = {{top[0]}, {bot[0]}};
    for (int y=0; y<height/2; y++) {
        if (pixelformat==I422) {
            ptr[0][1] = top[1] + (width/2)*y;
            ptr[0][2] = top[2] + (width/2)*y;
            ptr[1][1] = bot[1] + (width/2)*y;
            ptr[1][2] = bot[2] + (width/2)*y;
        } else {
            ptr[0][1] = top[1] + (width/2)*(y/2);
            ptr[0][2] = top[2] + (width/2)*(y/2);
            ptr[1][1] = bot[1] + (width/2)*(y/2);
            ptr[1][2] = bot[2] + (width/2)*(y/2);
        }
        /* first field */
        for (int x=0; x<width/2; x++) {
            *(uyvy++) = *(ptr[0][1]++);
            *(uyvy++) = *(ptr[0][0]++);
            *(uyvy++) = *(ptr[0][2]++);
            *(uyvy++) = *(ptr[0][0]++);
        }
        /* second field */
        for (int x=0; x<width/2; x++) {
            *(uyvy++) = *(ptr[1][1]++);
            *(uyvy++) = *(ptr[1][0]++);
            *(uyvy++) = *(ptr[1][2]++);
            *(uyvy++) = *(ptr[1][0]++);
        }
    }
}

void convert_top_field_yuv_uyvy(const unsigned char *top[3], unsigned char *uyvy, int width, int height, pixelformat_t pixelformat)
{
#ifndef HAVE_LIBYUV
    const unsigned char *ptr[3] = {top[0]};
    for (int y=0; y<height/2; y++) {
        if (pixelformat==I422) {
            ptr[1] = top[1] + (width/2)*y;
            ptr[2] = top[2] + (width/2)*y;
        } else {
            ptr[1] = top[1] + (width/2)*(y/2);
            ptr[2] = top[2] + (width/2)*(y/2);
        }
        /* first field */
        for (int x=0; x<width/2; x++) {
            *(uyvy++) = *(ptr[1]++);
            *(uyvy++) = *(ptr[0]++);
            *(uyvy++) = *(ptr[2]++);
            *(uyvy++) = *(ptr[0]++);
        }
        /* second field */
        uyvy += 2*width;
    }
#else
    switch (pixelformat) {
        case I420: libyuv::I420ToUYVY(top[0], width, top[1], width/2, top[2], width/2, uyvy, 4*width, width, height/2); break;
        case I422: libyuv::I422ToUYVY(top[0], width, top[1], width/2, top[2], width/2, uyvy, 4*width, width, height/2); break;
        default  : dlerror("unknown pixel format in conversion: %s", pixelformatname[pixelformat]);
    }
#endif
}

void convert_bot_field_yuv_uyvy(const unsigned char *bot[3], unsigned char *uyvy, int width, int height, pixelformat_t pixelformat)
{
#ifndef HAVE_LIBYUV
    const unsigned char *ptr[3] = {bot[0]};
    for (int y=0; y<height/2; y++) {
        if (pixelformat==I422) {
            ptr[1] = bot[1] + (width/2)*y;
            ptr[2] = bot[2] + (width/2)*y;
        } else {
            ptr[1] = bot[1] + (width/2)*(y/2);
            ptr[2] = bot[2] + (width/2)*(y/2);
        }
        /* first field */
        uyvy += 2*width;
        /* second field */
        for (int x=0; x<width/2; x++) {
            *(uyvy++) = *(ptr[1]++);
            *(uyvy++) = *(ptr[0]++);
            *(uyvy++) = *(ptr[2]++);
            *(uyvy++) = *(ptr[0]++);
        }
    }
#else
    switch (pixelformat) {
        case I420: libyuv::I420ToUYVY(bot[0], width, bot[1], width/2, bot[2], width/2, uyvy+2*width, 4*width, width, height/2); break;
        case I422: libyuv::I422ToUYVY(bot[0], width, bot[1], width/2, bot[2], width/2, uyvy+2*width, 4*width, width, height/2); break;
        default  : dlerror("unknown pixel format in conversion: %s", pixelformatname[pixelformat]);
    }
#endif
}
