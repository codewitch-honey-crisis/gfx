/***************************************************************************/
/*                                                                         */
/*  Anti-aliasing scan converter, derived from FreeType's ftgrays.c        */
/*                                                                         */
/*  Copyright 2000-2003, 2005-2014 by                                      */
/*  David Turner, Robert Wilhelm, and Werner Lemberg.                      */
/*                                                                         */
/*  This file is part of the FreeType project, and may only be used,       */
/*  modified, and distributed under the terms of the FreeType project      */
/*  license, FTL.txt.  By continuing to use, modify, or distribute         */
/*  this file you indicate that you have read the license and              */
/*  understand and accept it fully.                                        */
/*                                                                         */
/***************************************************************************/

/*
 * Computes exact per-pixel coverage of an outline and emits gray spans.
 *
 * Internals are 24.8 fixed point (input outlines are 26.6) and all math is
 * 32-bit integer: no floats, no 64-bit types, one integer divide per
 * DIV_MOD. The outline is rendered in horizontal bands so the cell pool
 * can stay small; when a single scanline doesn't fit, the pool grows and
 * only that scanline is redone.
 *
 * Changes from the stock ftgrays-derived code:
 *  - no setjmp/longjmp (expensive on register-window CPUs like Xtensa);
 *    pool overflow sets a flag that makes all further cell writes no-ops
 *  - no whole-outline restart + span skipping on pool exhaustion
 *  - lines skip scanlines outside the current band instead of rasterizing
 *    them into cells that get thrown away
 *  - cubic flatness test is overflow-safe with 32-bit math, and a curve
 *    that hits the subdivision limit is finished with a line instead of
 *    being silently truncated (which left the contour open)
 *  - fill rule is resolved once per sweep, not once per span
 *  - span callback failure is reported to the caller
 */

#include "plutovg-ft-raster.h"
#include <stdint.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define PVG_FT_INLINE   inline __attribute__((always_inline))
#define PVG_FT_LIKELY(x)   __builtin_expect(!!(x), 1)
#define PVG_FT_UNLIKELY(x) __builtin_expect(!!(x), 0)
#elif defined(_MSC_VER)
#define PVG_FT_INLINE   __forceinline
#define PVG_FT_LIKELY(x)   (x)
#define PVG_FT_UNLIKELY(x) (x)
#else
#define PVG_FT_INLINE   inline
#define PVG_FT_LIKELY(x)   (x)
#define PVG_FT_UNLIKELY(x) (x)
#endif

#define ErrRaster_Invalid_Outline   -1
#define ErrRaster_Invalid_Mode      -2
#define ErrRaster_OutOfMemory       -6
#define ErrRaster_Callback          -7

#define PVG_FT_MINIMUM_POOL_SIZE    4096
#define PVG_FT_MAX_GRAY_SPANS       256

/* must be at least 6 */
#define PIXEL_BITS  8
#define ONE_PIXEL   ( 1 << PIXEL_BITS )
#define TRUNC( x )  ( (TCoord)( (x) >> PIXEL_BITS ) )
#define FRACT( x )  ( (TCoord)( (x) & ( ONE_PIXEL - 1 ) ) )
#define UPSCALE( x ) ( (TPos)( x ) * ( ONE_PIXEL >> 6 ) )   /* 26.6 -> 24.8 */

typedef int32_t TCoord;   /* integer pixel / cell coordinate */
typedef int32_t TPos;     /* 24.8 sub-pixel coordinate       */
typedef int32_t TArea;    /* cell area, coordinate products  */

/* floor division with non-negative remainder, using a single divide */
#define DIV_MOD( dividend, divisor, q, r )         \
  do {                                             \
    (q) = (TCoord)( (dividend) / (divisor) );      \
    (r) = (TCoord)( (dividend) - (q) * (divisor) );\
    if ( (r) < 0 ) { --(q); (r) += (divisor); }    \
  } while ( 0 )

#define ABS32( a ) ( (a) < 0 ? -(a) : (a) )

typedef struct TCell_
{
    TCoord          x;
    TCoord          cover;
    TArea           area;
    struct TCell_*  next;
} TCell;

typedef struct TWorker_
{
    /* current cell, band relative (ex may be -1 = left of clip) */
    TCoord  ex, ey;
    TArea   area;
    TCoord  cover;
    int     invalid;

    /* pen position, 24.8 */
    TPos    x, y;

    /* clip box in pixels; min_ey/max_ey are the *current band* */
    TCoord  min_ex, max_ex;
    TCoord  min_ey, max_ey;
    TCoord  count_ex, count_ey;   /* count_ey forced to 0 on pool overflow */

    TCell** ycells;
    TCell*  cells;
    int     max_cells;
    int     num_cells;
    int     overflow;

    const PVG_FT_Outline* outline;

    PVG_FT_Raster_Span_Func render_span;
    plutovg_span_buffer_t*  render_span_data;
    int                     num_gray_spans;
    PVG_FT_Span             gray_spans[PVG_FT_MAX_GRAY_SPANS];

    void*   pool;
    size_t  pool_size;
    void*   inline_pool;   /* tail of the worker allocation, never freed separately */

    void*(*allocator)(size_t);
    void(*deallocator)(void*);
} TWorker;


/*************************************************************************/
/* Cells                                                                 */

/* Slow path: insert/accumulate the current cell into its row list. */
static void gray_record_cell( TWorker& ras )
{
    TCell** pcell = &ras.ycells[ras.ey];
    TCell*  cell;
    const TCoord x = ras.ex;

    while ( ( cell = *pcell ) != NULL )
    {
        if ( cell->x > x )
            break;
        if ( cell->x == x )
        {
            cell->area  += ras.area;
            cell->cover += ras.cover;
            return;
        }
        pcell = &cell->next;
    }

    if ( PVG_FT_UNLIKELY( ras.num_cells >= ras.max_cells ) )
    {
        /* Pool exhausted. Make every cell invalid from here on so the */
        /* rest of the outline walk is cheap; the band gets redone.    */
        ras.overflow = 1;
        ras.count_ey = 0;
        ras.invalid  = 1;
        return;
    }

    cell        = ras.cells + ras.num_cells++;
    cell->x     = x;
    cell->area  = ras.area;
    cell->cover = ras.cover;
    cell->next  = *pcell;
    *pcell      = cell;
}

/* Move to cell (ex, ey) in absolute pixel coordinates.  Cells left of */
/* the clip collapse into column -1, right of it into column count_ex. */
static PVG_FT_INLINE void gray_set_cell( TWorker& ras, TCoord ex, TCoord ey )
{
    ey -= ras.min_ey;
    if ( ex > ras.max_ex )
        ex = ras.max_ex;
    ex -= ras.min_ex;
    if ( ex < 0 )
        ex = -1;

    if ( ex != ras.ex || ey != ras.ey )
    {
        if ( !ras.invalid && ( ras.area | ras.cover ) )
            gray_record_cell( ras );
        ras.area  = 0;
        ras.cover = 0;
        ras.ex    = ex;
        ras.ey    = ey;
    }

    ras.invalid = ( (uint32_t)ey >= (uint32_t)ras.count_ey ||
                    ex >= ras.count_ex );
}

static PVG_FT_INLINE void gray_flush_cell( TWorker& ras )
{
    if ( !ras.invalid && ( ras.area | ras.cover ) )
        gray_record_cell( ras );
}

static void gray_start_cell( TWorker& ras, TCoord ex, TCoord ey )
{
    if ( ex > ras.max_ex )
        ex = ras.max_ex;
    if ( ex < ras.min_ex )
        ex = ras.min_ex - 1;

    ras.area    = 0;
    ras.cover   = 0;
    ras.ex      = ex - ras.min_ex;
    ras.ey      = ey - ras.min_ey;
    ras.invalid = 0;

    gray_set_cell( ras, ex, ey );
}


/*************************************************************************/
/* Lines                                                                 */

/* Render the part of a line inside scanline `ey'. y1/y2 are the 0..256 */
/* fractional rows within that scanline, x1/x2 are 24.8.               */
static void gray_render_scanline( TWorker& ras, TCoord ey,
                                  TPos x1, TCoord y1,
                                  TPos x2, TCoord y2 )
{
    TCoord ex1 = TRUNC( x1 );
    TCoord ex2 = TRUNC( x2 );

    /* horizontal: just move */
    if ( y1 == y2 )
    {
        gray_set_cell( ras, ex2, ey );
        return;
    }

    TCoord fx1 = FRACT( x1 );
    TCoord fx2 = FRACT( x2 );

    if ( ex1 != ex2 )
    {
        TPos   dx = x2 - x1;
        TCoord dy = y2 - y1;
        TPos   p;
        TCoord first, delta, mod;
        int    incr;

        if ( dx > 0 )
        {
            p     = ( ONE_PIXEL - fx1 ) * dy;
            first = ONE_PIXEL;
            incr  = 1;
        }
        else
        {
            p     = fx1 * dy;
            first = 0;
            incr  = -1;
            dx    = -dx;
        }

        DIV_MOD( p, dx, delta, mod );

        ras.area  += ( fx1 + first ) * delta;
        ras.cover += delta;
        y1        += delta;
        ex1       += incr;
        gray_set_cell( ras, ex1, ey );

        if ( ex1 != ex2 )
        {
            TCoord lift, rem;
            p = ONE_PIXEL * dy;
            DIV_MOD( p, dx, lift, rem );

            do
            {
                delta = lift;
                mod  += rem;
                if ( mod >= dx )
                {
                    mod -= dx;
                    ++delta;
                }
                ras.area  += ONE_PIXEL * delta;
                ras.cover += delta;
                y1        += delta;
                ex1       += incr;
                gray_set_cell( ras, ex1, ey );
            } while ( ex1 != ex2 );
        }
        fx1 = ONE_PIXEL - first;
    }

    const TCoord dy = y2 - y1;
    ras.area  += ( fx1 + fx2 ) * dy;
    ras.cover += dy;
}

/* in current band? (also false for everything after a pool overflow) */
#define IN_BAND( ey ) ( (uint32_t)( (ey) - ras.min_ey ) < (uint32_t)ras.count_ey )

static void gray_render_line( TWorker& ras, TPos to_x, TPos to_y )
{
    TCoord ey1 = TRUNC( ras.y );
    const TCoord ey2 = TRUNC( to_y );

    /* entirely above or below the band */
    if ( ( ey1 >= ras.max_ey && ey2 >= ras.max_ey ) ||
         ( ey1 <  ras.min_ey && ey2 <  ras.min_ey ) )
        goto End;
    {
        const TCoord fy1 = FRACT( ras.y );
        const TCoord fy2 = FRACT( to_y );

        /* single scanline */
        if ( ey1 == ey2 )
        {
            gray_render_scanline( ras, ey1, ras.x, fy1, to_x, fy2 );
            goto End;
        }

        TPos dx = to_x - ras.x;
        TPos dy = to_y - ras.y;

        /* vertical: no x stepping, and clip rows to the band directly */
        if ( dx == 0 )
        {
            const TCoord ex     = TRUNC( ras.x );
            const TCoord two_fx = FRACT( ras.x ) << 1;
            const TCoord first  = dy > 0 ? ONE_PIXEL : 0;
            const TCoord max_ey1 = ras.count_ey + ras.min_ey;
            TCoord delta;

            delta      = first - fy1;
            ras.area  += two_fx * delta;
            ras.cover += delta;

            delta = first + first - ONE_PIXEL;
            const TArea area = two_fx * delta;

            if ( dy < 0 )
            {
                if ( ey1 > max_ey1 )
                    ey1 = max_ey1 > ey2 ? max_ey1 : ey2;
                else
                    --ey1;
                gray_set_cell( ras, ex, ey1 );
                while ( ey1 > ey2 && ey1 >= ras.min_ey )
                {
                    ras.area  += area;
                    ras.cover += delta;
                    --ey1;
                    gray_set_cell( ras, ex, ey1 );
                }
            }
            else
            {
                if ( ey1 < ras.min_ey )
                    ey1 = ras.min_ey < ey2 ? ras.min_ey : ey2;
                else
                    ++ey1;
                gray_set_cell( ras, ex, ey1 );
                while ( ey1 < ey2 && ey1 < max_ey1 )
                {
                    ras.area  += area;
                    ras.cover += delta;
                    ++ey1;
                    gray_set_cell( ras, ex, ey1 );
                }
            }
            if ( ey1 != ey2 )
                gray_set_cell( ras, ex, ey2 );

            delta      = fy2 - ONE_PIXEL + first;
            ras.area  += two_fx * delta;
            ras.cover += delta;
            goto End;
        }

        /* general case: walk scanline by scanline */
        TPos   p, x, x2;
        TCoord first, delta, mod;
        int    incr;

        if ( dy > 0 )
        {
            p     = ( ONE_PIXEL - fy1 ) * dx;
            first = ONE_PIXEL;
            incr  = 1;
        }
        else
        {
            p     = fy1 * dx;
            first = 0;
            incr  = -1;
            dy    = -dy;
        }

        /* fractional x step is mod/dy; must be accumulated exactly */
        DIV_MOD( p, dy, delta, mod );

        x = ras.x + delta;
        if ( IN_BAND( ey1 ) )
            gray_render_scanline( ras, ey1, ras.x, fy1, x, first );

        ey1 += incr;
        gray_set_cell( ras, TRUNC( x ), ey1 );

        if ( ey1 != ey2 )
        {
            TCoord lift, rem;
            p = ONE_PIXEL * dx;
            DIV_MOD( p, dy, lift, rem );

            do
            {
                delta = lift;
                mod  += rem;
                if ( mod >= (TCoord)dy )
                {
                    mod -= (TCoord)dy;
                    ++delta;
                }
                x2 = x + delta;

                if ( IN_BAND( ey1 ) )
                    gray_render_scanline( ras, ey1, x, ONE_PIXEL - first, x2, first );
                else if ( ( incr > 0 ) == ( ey1 >= ras.max_ey ) )
                    goto End;   /* left the band for good; the in-band
                                   cells were recorded by set_cell above */
                x = x2;
                ey1 += incr;
                gray_set_cell( ras, TRUNC( x ), ey1 );
            } while ( ey1 != ey2 );
        }

        if ( IN_BAND( ey1 ) )
            gray_render_scanline( ras, ey1, x, ONE_PIXEL - first, to_x, fy2 );
    }
End:
    ras.x = to_x;
    ras.y = to_y;
}
#undef IN_BAND


/*************************************************************************/
/* Curves                                                                */

static PVG_FT_INLINE void gray_split_conic( vector_t* base )
{
    TPos a, b;

    base[4].x = base[2].x;
    b = (TPos)base[1].x;
    a = (TPos)( base[3].x = ( base[2].x + b ) >> 1 );
    b = (TPos)( base[1].x = ( base[0].x + b ) >> 1 );
    base[2].x = ( a + b ) >> 1;

    base[4].y = base[2].y;
    b = (TPos)base[1].y;
    a = (TPos)( base[3].y = ( base[2].y + b ) >> 1 );
    b = (TPos)( base[1].y = ( base[0].y + b ) >> 1 );
    base[2].y = ( a + b ) >> 1;
}

static void gray_render_conic( TWorker& ras, const vector_t* control,
                               const vector_t* to )
{
    vector_t  bez_stack[16 * 2 + 1];
    vector_t* arc = bez_stack;

    arc[0].x = UPSCALE( to->x );
    arc[0].y = UPSCALE( to->y );
    arc[1].x = UPSCALE( control->x );
    arc[1].y = UPSCALE( control->y );
    arc[2].x = ras.x;
    arc[2].y = ras.y;

    const TCoord y0 = TRUNC( (TPos)arc[0].y );
    const TCoord y1 = TRUNC( (TPos)arc[1].y );
    const TCoord y2 = TRUNC( (TPos)arc[2].y );

    /* skip arcs entirely outside the band */
    if ( ( y0 >= ras.max_ey && y1 >= ras.max_ey && y2 >= ras.max_ey ) ||
         ( y0 <  ras.min_ey && y1 <  ras.min_ey && y2 <  ras.min_ey ) )
    {
        ras.x = (TPos)arc[0].x;
        ras.y = (TPos)arc[0].y;
        return;
    }

    TPos dx = (TPos)( arc[2].x + arc[0].x - 2 * arc[1].x );
    TPos dy = (TPos)( arc[2].y + arc[0].y - 2 * arc[1].y );
    dx = ABS32( dx );
    dy = ABS32( dy );
    if ( dx < dy )
        dx = dy;

    /* each bisection cuts deviation exactly 4x, so the number of */
    /* segments is known up front                                 */
    int draw = 1;
    while ( dx > ONE_PIXEL / 4 )
    {
        dx  >>= 2;
        draw <<= 1;
    }

    /* decrementing counter; split once per trailing zero before each draw */
    do
    {
        int split = 1;
        while ( ( draw & split ) == 0 )
        {
            gray_split_conic( arc );
            arc  += 2;
            split <<= 1;
        }
        gray_render_line( ras, (TPos)arc[0].x, (TPos)arc[0].y );
        arc -= 2;
    } while ( --draw );
}

static PVG_FT_INLINE void gray_split_cubic( vector_t* base )
{
    TPos a, b, c, d;

    base[6].x = base[3].x;
    c = (TPos)base[1].x;
    d = (TPos)base[2].x;
    base[1].x = a = ( (TPos)base[0].x + c ) >> 1;
    base[5].x = b = ( (TPos)base[3].x + d ) >> 1;
    c = ( c + d ) >> 1;
    base[2].x = a = ( a + c ) >> 1;
    base[4].x = b = ( b + c ) >> 1;
    base[3].x = ( a + b ) >> 1;

    base[6].y = base[3].y;
    c = (TPos)base[1].y;
    d = (TPos)base[2].y;
    base[1].y = a = ( (TPos)base[0].y + c ) >> 1;
    base[5].y = b = ( (TPos)base[3].y + d ) >> 1;
    c = ( c + d ) >> 1;
    base[2].y = a = ( a + c ) >> 1;
    base[4].y = b = ( b + c ) >> 1;
    base[3].y = ( a + b ) >> 1;
}

static void gray_render_cubic( TWorker& ras, const vector_t* control1,
                               const vector_t* control2,
                               const vector_t* to )
{
    vector_t  bez_stack[16 * 3 + 1];
    vector_t* arc   = bez_stack;
    vector_t* limit = bez_stack + 45;

    arc[0].x = UPSCALE( to->x );
    arc[0].y = UPSCALE( to->y );
    arc[1].x = UPSCALE( control2->x );
    arc[1].y = UPSCALE( control2->y );
    arc[2].x = UPSCALE( control1->x );
    arc[2].y = UPSCALE( control1->y );
    arc[3].x = ras.x;
    arc[3].y = ras.y;

    {
        const TCoord y0 = TRUNC( (TPos)arc[0].y );
        const TCoord y1 = TRUNC( (TPos)arc[1].y );
        const TCoord y2 = TRUNC( (TPos)arc[2].y );
        const TCoord y3 = TRUNC( (TPos)arc[3].y );

        /* skip arcs entirely outside the band */
        if ( ( y0 >= ras.max_ey && y1 >= ras.max_ey &&
               y2 >= ras.max_ey && y3 >= ras.max_ey ) ||
             ( y0 <  ras.min_ey && y1 <  ras.min_ey &&
               y2 <  ras.min_ey && y3 <  ras.min_ey ) )
        {
            ras.x = (TPos)arc[0].x;
            ras.y = (TPos)arc[0].y;
            return;
        }
    }

    for ( ;; )
    {
        /* Flatness test from Hain, "Rapid Termination Evaluation for  */
        /* Recursive Subdivision of Bezier Curves".  All products are  */
        /* kept inside int32 by forcing a split when any vector is     */
        /* longer than 32767 (128px) - such a curve would need the     */
        /* split anyway (a control point that far from P0 lies off the */
        /* chord segment, which fails one of the tests below).          */
        const TPos x0 = (TPos)arc[0].x, y0 = (TPos)arc[0].y;
        const TPos dx  = (TPos)arc[3].x - x0;
        const TPos dy  = (TPos)arc[3].y - y0;
        const TPos dx1 = (TPos)arc[1].x - x0;
        const TPos dy1 = (TPos)arc[1].y - y0;
        const TPos dx2 = (TPos)arc[2].x - x0;
        const TPos dy2 = (TPos)arc[2].y - y0;

        {
            const TPos adx = ABS32( dx ), ady = ABS32( dy );
            /* alpha-max-plus-beta-min |chord|, never underestimates */
            const TPos L = adx > ady ? adx + ( ( 3 * ady ) >> 3 )
                                     : ady + ( ( 3 * adx ) >> 3 );
            if ( L > 32767 )
                goto Split;
            if ( ( ABS32( dx1 ) | ABS32( dy1 ) |
                   ABS32( dx2 ) | ABS32( dy2 ) ) > 32767 )
                goto Split;

            /* max deviation may be as much as (s/L) * 3/4 */
            const TPos s_limit = L * (TPos)( ONE_PIXEL / 6 );
            TPos s;

            /* L * perpendicular distance from P1 / P2 to P0-P3 */
            s = dy * dx1 - dx * dy1;
            if ( ABS32( s ) > s_limit )
                goto Split;
            s = dy * dx2 - dx * dy2;
            if ( ABS32( s ) > s_limit )
                goto Split;

            /* very curvy: angle P0-P1-P3 or P0-P2-P3 acute.          */
            /* a + b > 0 written as a > -b to stay inside int32.      */
            if ( dx1 * ( dx1 - dx ) > -( dy1 * ( dy1 - dy ) ) ||
                 dx2 * ( dx2 - dx ) > -( dy2 * ( dy2 - dy ) ) )
                goto Split;
        }

    Draw:
        gray_render_line( ras, x0, y0 );
        if ( arc == bez_stack )
            return;
        arc -= 3;
        continue;

    Split:
        if ( PVG_FT_UNLIKELY( arc == limit ) )
            goto Draw;   /* out of stack: draw as a line, don't drop it */
        gray_split_cubic( arc );
        arc += 3;
    }
}


/*************************************************************************/
/* Outline walk                                                          */

static void gray_move_to( TWorker& ras, const vector_t* to )
{
    gray_flush_cell( ras );

    const TPos x = UPSCALE( to->x );
    const TPos y = UPSCALE( to->y );
    gray_start_cell( ras, TRUNC( x ), TRUNC( y ) );
    ras.x = x;
    ras.y = y;
}

/* Returns 0 or ErrRaster_Invalid_Outline.  Stops early (returning 0) */
/* once the cell pool overflows; the caller checks ras.overflow.      */
static int gray_decompose( TWorker& ras )
{
    const PVG_FT_Outline* outline = ras.outline;
    int first = 0;

    for ( int n = 0; n < outline->n_contours; ++n )
    {
        const int last = outline->contours[n];
        if ( last < 0 )
            return ErrRaster_Invalid_Outline;

        vector_t*       limit = outline->points + last;
        vector_t*       point = outline->points + first;
        const char*     tags  = outline->tags + first;
        vector_t        v_start   = *point;
        vector_t        v_last    = *limit;
        vector_t        v_control = v_start;
        char            tag = PVG_FT_CURVE_TAG( tags[0] );

        /* a contour cannot start with a cubic control point */
        if ( tag == PVG_FT_CURVE_TAG_CUBIC )
            return ErrRaster_Invalid_Outline;

        if ( tag == PVG_FT_CURVE_TAG_CONIC )
        {
            /* first point is a conic control point */
            if ( PVG_FT_CURVE_TAG( outline->tags[last] ) == PVG_FT_CURVE_TAG_ON )
            {
                v_start = v_last;   /* start at last point */
                --limit;
            }
            else
            {
                /* both first and last are conic: start in the middle */
                v_start.x = ( v_start.x + v_last.x ) / 2;
                v_start.y = ( v_start.y + v_last.y ) / 2;
            }
            --point;
            --tags;
        }

        gray_move_to( ras, &v_start );

        while ( point < limit )
        {
            if ( PVG_FT_UNLIKELY( ras.overflow ) )
                return 0;

            ++point;
            ++tags;
            tag = PVG_FT_CURVE_TAG( tags[0] );

            if ( tag == PVG_FT_CURVE_TAG_ON )
            {
                gray_render_line( ras, UPSCALE( point->x ), UPSCALE( point->y ) );
                continue;
            }

            if ( tag == PVG_FT_CURVE_TAG_CONIC )
            {
                v_control = *point;
                for ( ;; )
                {
                    if ( point >= limit )
                    {
                        gray_render_conic( ras, &v_control, &v_start );
                        goto Close;
                    }
                    ++point;
                    ++tags;
                    tag = PVG_FT_CURVE_TAG( tags[0] );

                    if ( tag == PVG_FT_CURVE_TAG_ON )
                    {
                        gray_render_conic( ras, &v_control, point );
                        break;
                    }
                    if ( tag != PVG_FT_CURVE_TAG_CONIC )
                        return ErrRaster_Invalid_Outline;

                    vector_t v_middle;
                    v_middle.x = ( v_control.x + point->x ) / 2;
                    v_middle.y = ( v_control.y + point->y ) / 2;
                    gray_render_conic( ras, &v_control, &v_middle );
                    v_control = *point;
                }
                continue;
            }

            /* PVG_FT_CURVE_TAG_CUBIC */
            if ( point + 1 > limit ||
                 PVG_FT_CURVE_TAG( tags[1] ) != PVG_FT_CURVE_TAG_CUBIC )
                return ErrRaster_Invalid_Outline;

            point += 2;
            tags  += 2;

            if ( point <= limit )
            {
                gray_render_cubic( ras, point - 2, point - 1, point );
                continue;
            }
            gray_render_cubic( ras, point - 2, point - 1, &v_start );
            goto Close;
        }

        /* close the contour */
        gray_render_line( ras, UPSCALE( v_start.x ), UPSCALE( v_start.y ) );

    Close:
        first = last + 1;
    }
    return 0;
}


/*************************************************************************/
/* Span output                                                           */

template<bool EvenOdd>
static PVG_FT_INLINE bool gray_hline( TWorker& ras, TCoord x, TCoord y,
                                      TArea area, TCoord acount )
{
    /* area is in units of ONE_PIXEL^2 * 2; bring it to 0..256 */
    int coverage = (int)( area >> ( PIXEL_BITS * 2 + 1 - 8 ) );
    if ( coverage < 0 )
        coverage = -coverage;

    if constexpr ( EvenOdd )
    {
        coverage &= 511;
        if ( coverage > 256 )
            coverage = 512 - coverage;
        else if ( coverage == 256 )
            coverage = 255;
    }
    else if ( coverage >= 256 )
        coverage = 255;

    if ( !coverage )
        return true;

    x += ras.min_ex;
    y += ras.min_ey;

    int          count = ras.num_gray_spans;
    PVG_FT_Span* span  = ras.gray_spans + count;

    /* extend the previous span if it's contiguous with the same coverage */
    if ( count > 0 )
    {
        PVG_FT_Span* prev = span - 1;
        if ( prev->y == y && prev->x + prev->len == x &&
             prev->coverage == coverage )
        {
            prev->len += acount;
            return true;
        }
        if ( count >= PVG_FT_MAX_GRAY_SPANS )
        {
            if ( ras.render_span &&
                 !ras.render_span( count, ras.gray_spans, ras.render_span_data ) )
                return false;
            count = 0;
            span  = ras.gray_spans;
        }
    }

    span->x        = x;
    span->len      = acount;
    span->y        = y;
    span->coverage = (unsigned char)coverage;
    ras.num_gray_spans = count + 1;
    return true;
}

template<bool EvenOdd>
static bool gray_sweep( TWorker& ras, TCoord ycount )
{
    if ( ras.num_cells == 0 )
        return true;

    const TArea  one2     = ONE_PIXEL * 2;
    const TCoord count_ex = ras.count_ex;

    for ( TCoord y = 0; y < ycount; ++y )
    {
        TCoord cover = 0;
        TCoord x     = 0;

        for ( const TCell* cell = ras.ycells[y]; cell != NULL; cell = cell->next )
        {
            const TCoord cx = cell->x;

            if ( cx > x && cover != 0 )
                if ( !gray_hline<EvenOdd>( ras, x, y, cover * one2, cx - x ) )
                    return false;

            cover += cell->cover;
            const TArea area = cover * one2 - cell->area;

            if ( area != 0 && cx >= 0 )
                if ( !gray_hline<EvenOdd>( ras, cx, y, area, 1 ) )
                    return false;

            x = cx + 1;
        }

        if ( count_ex > x && cover != 0 )
            if ( !gray_hline<EvenOdd>( ras, x, y, cover * one2, count_ex - x ) )
                return false;
    }
    return true;
}


/*************************************************************************/
/* Driver                                                                */

/* Replace the pool with one twice as big.  Contents are scratch, so no copy. */
static bool gray_grow_pool( TWorker& ras )
{
    const size_t new_size = ras.pool_size * 2;
    void* mem = ras.allocator( new_size );
    if ( mem == NULL )
        return false;
    if ( ras.pool != ras.inline_pool )
        ras.deallocator( ras.pool );
    ras.pool      = mem;
    ras.pool_size = new_size;
    return true;
}

static int gray_convert_glyph( TWorker& ras, const PVG_FT_BBox& clip )
{
    struct TBand { TCoord min, max; };
    TBand bands[40];

    /* control box of the outline, in pixels */
    const PVG_FT_Outline* outline = ras.outline;
    const vector_t* vec   = outline->points;
    const vector_t* vlim  = vec + outline->n_points;
    vector_pos_t    xmin = vec->x, xmax = vec->x;
    vector_pos_t    ymin = vec->y, ymax = vec->y;

    for ( ++vec; vec < vlim; ++vec )
    {
        const vector_pos_t x = vec->x, y = vec->y;
        if ( x < xmin ) xmin = x;
        if ( x > xmax ) xmax = x;
        if ( y < ymin ) ymin = y;
        if ( y > ymax ) ymax = y;
    }
    xmin >>= 6;
    ymin >>= 6;
    xmax = ( xmax + 63 ) >> 6;
    ymax = ( ymax + 63 ) >> 6;

    /* clip; nothing to do if disjoint */
    if ( xmax <= clip.xMin || xmin >= clip.xMax ||
         ymax <= clip.yMin || ymin >= clip.yMax )
        return 0;

    if ( xmin < clip.xMin ) xmin = clip.xMin;
    if ( ymin < clip.yMin ) ymin = clip.yMin;
    if ( xmax > clip.xMax ) xmax = clip.xMax;
    if ( ymax > clip.yMax ) ymax = clip.yMax;

    ras.min_ex   = (TCoord)xmin;
    ras.max_ex   = (TCoord)xmax;
    ras.count_ex = (TCoord)( xmax - xmin );

    const TCoord y_min = (TCoord)ymin;
    const TCoord y_max = (TCoord)ymax;
    const bool   even_odd = ( outline->flags & PVG_FT_OUTLINE_EVEN_ODD_FILL ) != 0;

    /* initial band height: about 8 cells per row fit in the pool */
    int band_size = (int)( ras.pool_size / ( sizeof( TCell ) * 8 ) );
    if ( band_size < 1 )
        band_size = 1;
    int num_bands = ( y_max - y_min ) / band_size;
    if ( num_bands == 0 )  num_bands = 1;
    if ( num_bands >= 39 ) num_bands = 39;

    TCoord min = y_min;
    for ( int n = 0; n < num_bands; ++n )
    {
        TCoord max = min + band_size;
        if ( n == num_bands - 1 || max > y_max )
            max = y_max;

        bands[0].min = min;
        bands[0].max = max;
        TBand* band  = bands;

        while ( band >= bands )
        {
            const TCoord bmin   = band->min;
            const TCoord bmax   = band->max;
            const TCoord ycount = bmax - bmin;

            /* pool layout: [ycount row heads][cells...] */
            size_t cell_start = sizeof( TCell* ) * (size_t)ycount;
            const size_t cmod = cell_start % sizeof( TCell );
            if ( cmod )
                cell_start += sizeof( TCell ) - cmod;
            const size_t cell_end = ras.pool_size - ras.pool_size % sizeof( TCell );

            if ( cell_end <= cell_start ||
                 ( cell_end - cell_start ) / sizeof( TCell ) < 2 )
                goto ReduceBand;

            ras.ycells    = (TCell**)ras.pool;
            ras.cells     = (TCell*)( (char*)ras.pool + cell_start );
            ras.max_cells = (int)( ( cell_end - cell_start ) / sizeof( TCell ) );
            memset( ras.ycells, 0, sizeof( TCell* ) * (size_t)ycount );

            ras.num_cells = 0;
            ras.overflow  = 0;
            ras.invalid   = 1;
            ras.min_ey    = bmin;
            ras.max_ey    = bmax;
            ras.count_ey  = ycount;

            {
                const int error = gray_decompose( ras );
                if ( error )
                    return error;
            }
            if ( !ras.overflow )
                gray_flush_cell( ras );

            if ( !ras.overflow )
            {
                const bool ok = even_odd ? gray_sweep<true>( ras, ycount )
                                         : gray_sweep<false>( ras, ycount );
                if ( !ok )
                    return ErrRaster_Callback;
                --band;
                continue;
            }

        ReduceBand:
            /* pool overflow: halve the band, or grow the pool if this */
            /* is already a single scanline and redo just that row     */
            if ( ycount <= 1 )
            {
                if ( !gray_grow_pool( ras ) )
                    return ErrRaster_OutOfMemory;
                continue;
            }
            {
                const TCoord middle = bmin + ( ycount >> 1 );
                band[1].min = bmin;
                band[1].max = middle;
                band[0].min = middle;
                band[0].max = bmax;
                ++band;
            }
        }
        min = max;
    }
    return 0;
}

bool PVG_FT_Raster_Render( const PVG_FT_Raster_Params* params )
{
    const PVG_FT_Outline* outline = (const PVG_FT_Outline*)params->source;

    /* Invalid input draws nothing but isn't treated as a failure. */
    if ( outline == NULL )
        return true;
    if ( outline->n_points == 0 || outline->n_contours <= 0 )
        return true;
    if ( !outline->contours || !outline->points )
        return true;
    if ( outline->n_points != outline->contours[outline->n_contours - 1] + 1 )
        return true;
    /* only direct anti-aliased rendering is supported */
    if ( ( params->flags & ( PVG_FT_RASTER_FLAG_AA | PVG_FT_RASTER_FLAG_DIRECT ) ) !=
         ( PVG_FT_RASTER_FLAG_AA | PVG_FT_RASTER_FLAG_DIRECT ) )
        return true;

    PVG_FT_BBox clip;
    if ( params->flags & PVG_FT_RASTER_FLAG_CLIP )
        clip = params->clip_box;
    else
    {
        clip.xMin = -( 1 << 23 );
        clip.yMin = -( 1 << 23 );
        clip.xMax =  ( 1 << 23 ) - 1;
        clip.yMax =  ( 1 << 23 ) - 1;
    }

    /* worker and initial cell pool in one allocation */
    const size_t worker_size = ( sizeof( TWorker ) + 15 ) & ~(size_t)15;
    TWorker* worker = (TWorker*)params->allocator( worker_size + PVG_FT_MINIMUM_POOL_SIZE );
    if ( worker == NULL )
        return false;

    TWorker& ras = *worker;
    ras.outline          = outline;
    ras.render_span      = (PVG_FT_Raster_Span_Func)params->gray_spans;
    ras.render_span_data = params->user;
    ras.num_gray_spans   = 0;
    ras.inline_pool      = (char*)worker + worker_size;
    ras.pool             = ras.inline_pool;
    ras.pool_size        = PVG_FT_MINIMUM_POOL_SIZE;
    ras.allocator        = params->allocator;
    ras.deallocator      = params->deallocator;
    ras.area             = 0;
    ras.cover            = 0;
    ras.invalid          = 1;
    ras.overflow         = 0;
    ras.num_cells        = 0;

    int error = gray_convert_glyph( ras, clip );

    if ( error == 0 && ras.num_gray_spans > 0 && ras.render_span )
    {
        if ( !ras.render_span( ras.num_gray_spans, ras.gray_spans,
                               ras.render_span_data ) )
            error = ErrRaster_Callback;
    }

    if ( ras.pool != ras.inline_pool )
        params->deallocator( ras.pool );
    params->deallocator( worker );

    return error != ErrRaster_OutOfMemory && error != ErrRaster_Callback;
}

/* END */