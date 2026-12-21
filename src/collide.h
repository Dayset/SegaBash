#ifndef SB_COLLIDE_H
#define SB_COLLIDE_H
#include "physics.h"
#include "target.h"

/* Predicted collision markers. Body parts are capsules sampled as
 * spheres along each segment, with firm-core radii inside the drawn
 * outline. A contact is only reported when the predicted pose makes
 * it new, or deeper than the current pose by a clear margin, so
 * resting feet and guard contact stay clean. Positions are Q8
 * metres, depth is millimetres of overlap. */
#define SB_HIT_MAX 4        /* markers drawn, scanline budget */
#define SB_HIT_RAW 32
#define SB_HIT_MERGE_Q8 26  /* merge contacts within about 10 cm */
#define SB_HIT_NEW_MM 8     /* deeper than current by this much */

typedef struct {
    int16_t x, y, z;        /* Q8 metres */
    int16_t depth;          /* mm, deeper sorts first */
    uint16_t key;           /* contact identity for baseline compare */
} sb_hit;

typedef struct {
    sb_hit hit[SB_HIT_RAW];
    uint8_t count;
} sb_hits;

/* Parts: trunk, then arm and leg chains. Radius in mm. */
typedef struct { uint8_t a, b, r, pad; } sb_part;
static const sb_part sb_parts[] = {
    { SB_LUMBAR, SB_PELVIS, 62, 0 }, { SB_CHEST, SB_LUMBAR, 68, 0 },
    { SB_NECK, SB_CHEST, 88, 0 }, { SB_HEAD, SB_NECK, 82, 0 },
    { SB_R_SHOULDER, SB_R_ELBOW, 46, 0 }, { SB_R_ELBOW, SB_R_WRIST, 40, 0 },
    { SB_R_WRIST, SB_R_HAND, 50, 0 },
    { SB_L_SHOULDER, SB_L_ELBOW, 46, 0 }, { SB_L_ELBOW, SB_L_WRIST, 40, 0 },
    { SB_L_WRIST, SB_L_HAND, 50, 0 },
    { SB_R_HIP, SB_R_KNEE, 52, 0 }, { SB_R_KNEE, SB_R_ANKLE, 44, 0 },
    { SB_R_ANKLE, SB_R_FOOT, 44, 0 },
    { SB_L_HIP, SB_L_KNEE, 52, 0 }, { SB_L_KNEE, SB_L_ANKLE, 44, 0 },
    { SB_L_ANKLE, SB_L_FOOT, 44, 0 }
};
#define SB_PART_COUNT (sizeof(sb_parts) / sizeof(sb_parts[0]))

static inline int16_t sb_hit_q8(fx v)
{
#ifdef SGDK_GCC
    __asm__("" : "+d"(v));
#endif
    return (int16_t)(v >> 8);
}

static void sb_hits_clear(sb_hits *h) { h->count = 0; }

/* Add one contact, keeping the deepest entry per key. */
static void sb_hits_add(sb_hits *h, uint16_t key, int16_t x, int16_t y,
                        int16_t z, int16_t depth)
{
    uint8_t i;
    if (depth <= 0) return;
    for (i = 0; i < h->count; i++)
        if (h->hit[i].key == key)
        {
            if (depth > h->hit[i].depth)
            {
                h->hit[i].x = x; h->hit[i].y = y; h->hit[i].z = z;
                h->hit[i].depth = depth;
            }
            return;
        }
    if (h->count >= SB_HIT_RAW) return;
    h->hit[h->count].x = x; h->hit[h->count].y = y;
    h->hit[h->count].z = z; h->hit[h->count].depth = depth;
    h->hit[h->count].key = key;
    h->count++;
}

static int16_t sb_hits_depth(const sb_hits *h, uint16_t key)
{
    uint8_t i;
    for (i = 0; i < h->count; i++)
        if (h->hit[i].key == key) return h->hit[i].depth;
    return 0;
}

/* Copy contacts that are new or clearly deeper than baseline. */
static void sb_hits_new(sb_hits *out, const sb_hits *scan,
                        const sb_hits *baseline)
{
    uint8_t i;
    for (i = 0; i < scan->count; i++)
    {
        const sb_hit *s = &scan->hit[i];
        if (s->depth > sb_hits_depth(baseline, s->key) + SB_HIT_NEW_MM)
            sb_hits_add(out, s->key, s->x, s->y, s->z, s->depth);
    }
}

/* Merge nearby contacts, deepest first, cap at SB_HIT_MAX.
 * Returns the marker count written to out. */
static uint8_t sb_hits_markers(const sb_hits *h, sb_hit *out)
{
    uint8_t order[SB_HIT_RAW], i, j, n = 0;
    for (i = 0; i < h->count; i++) order[i] = i;
    for (i = 1; i < h->count; i++)
    {
        uint8_t t = order[i];
        j = i;
        while (j > 0 && h->hit[order[j - 1]].depth < h->hit[t].depth)
        {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = t;
    }
    for (i = 0; i < h->count && n < SB_HIT_MAX; i++)
    {
        const sb_hit *s = &h->hit[order[i]];
        int near = 0;
        for (j = 0; j < n; j++)
        {
            int32_t dx = s->x - out[j].x, dy = s->y - out[j].y,
                    dz = s->z - out[j].z;
            if (dx * dx + dy * dy + dz * dz <=
                SB_HIT_MERGE_Q8 * SB_HIT_MERGE_Q8)
                near = 1;
        }
        if (!near) out[n++] = *s;
    }
    return n;
}

/* n / d for d 1..5, truncated toward zero like C division, with a
 * 16x16 multiply instead of a libgcc 32-bit divide. Exact for
 * |n| < 13000; a part never spans that (it is about 50 m). */
static inline int16_t sb_div_small(int16_t n, uint8_t d)
{
    static const uint16_t recip[6] = { 0, 0, 32768, 21846, 16384, 13108 };
    uint16_t m;
    if (d == 1) return n;
    m = (uint16_t)(n < 0 ? -n : n);
    m = (uint16_t)(((uint32_t)m * recip[d]) >> 16);
    return n < 0 ? (int16_t)-m : (int16_t)m;
}

/* mm to Q8 metres, x * 256 / 1000 for x 0..600, by multiply. */
static inline int16_t sb_mm_q8(uint16_t x)
{
    return (int16_t)(((uint32_t)x * 16778u) >> 16);
}

/* Sample spheres along one part. Returns count, fills Q8 centres. */
static uint8_t sb_part_samples(const int16_t pts[][3], const sb_part *p,
                               int16_t out[][3])
{
    int16_t a[3], b[3];
    int32_t len2 = 0;
    uint8_t i, steps;
    for (i = 0; i < 3; i++)
    {
        a[i] = pts[p->a][i];
        b[i] = pts[p->b][i];
        len2 += (int32_t)(int16_t)(b[i] - a[i]) * (int16_t)(b[i] - a[i]);
    }
    /* One sample per 55 mm or so, endpoints included. */
    steps = 1;
    while (steps < 5 && len2 > (int32_t)(int16_t)(14 * steps) * (int16_t)(14 * steps))
        steps++;
    for (i = 0; i <= steps; i++)
    {
        uint8_t k;
        for (k = 0; k < 3; k++)
            out[i][k] = (int16_t)(a[k] + sb_div_small((int16_t)((b[k] - a[k]) * i), steps));
    }
    return (uint8_t)(steps + 1);
}

static int16_t sb_isqrt32(int32_t v)
{
    int32_t r = 0, bit = 1L << 30;
    while (bit)
    {
        if (v >= r + bit)
        {
            v -= r + bit;
            r = (r >> 1) + bit;
        }
        else r >>= 1;
        bit >>= 2;
    }
    return (int16_t)r;
}

/* 16x16 multiply (muls.w on the 68000, not a libgcc 32-bit call). */
static inline int32_t sb_sq16(int16_t v) { return (int32_t)v * v; }

/* True when the endpoint boxes of two parts are at least gap apart
 * on some axis. */
static int sb_parts_apart(const int16_t pts[][3], const sb_part *p,
                          const sb_part *q, int16_t gap)
{
    uint8_t k;
    for (k = 0; k < 3; k++)
    {
        int16_t pa = pts[p->a][k], pb = pts[p->b][k];
        int16_t qa = pts[q->a][k], qb = pts[q->b][k];
        int16_t plo = pa < pb ? pa : pb, phi = pa < pb ? pb : pa;
        int16_t qlo = qa < qb ? qa : qb, qhi = qa < qb ? qb : qa;
        if (qlo - phi >= gap || plo - qhi >= gap) return 1;
    }
    return 0;
}

/* Geometric scan: self capsule overlap, floor penetration, and prop
 * overlap for the mode. Ball centre and radius are Q8, ball_r 0
 * means no ball prop. Board is read from target.h constants. */
/* Parts whose endpoints differ from ref, one bit per part. */
static uint16_t sb_parts_changed(const int16_t pts[][3], const int16_t ref[][3])
{
    uint16_t mask = 0;
    uint8_t i, k;
    for (i = 0; i < SB_PART_COUNT; i++)
        for (k = 0; k < 3; k++)
            if (pts[sb_parts[i].a][k] != ref[sb_parts[i].a][k] ||
                pts[sb_parts[i].b][k] != ref[sb_parts[i].b][k])
            {
                mask |= (uint16_t)(1u << i);
                break;
            }
    return mask;
}

static void sb_collide_scan_parts(sb_hits *h, const int16_t pts[][3],
                                  const int16_t (*ref)[3], uint8_t mode,
                                  const int16_t ball[3], int16_t ball_r);

static void sb_collide_scan(sb_hits *h, const int16_t pts[][3], uint8_t mode,
                            const int16_t ball[3], int16_t ball_r)
{
    sb_collide_scan_parts(h, pts, 0, mode, ball, ball_r);
}

/* Scan only what moved against ref, a pose already scanned and merged
 * into the same accumulator with the same ball: a part pair, floor
 * check or ball check whose points all match ref repeats a contact
 * of the same depth, which adds nothing. ref 0 scans everything. */
static void sb_collide_scan_parts(sb_hits *h, const int16_t pts[][3],
                                  const int16_t (*ref)[3], uint8_t mode,
                                  const int16_t ball[3], int16_t ball_r)
{
    uint16_t moved = ref ? sb_parts_changed(pts, ref) : 0xFFFFu;
    /* Samples are recomputed per part: a full cache is 576 bytes
     * of BSS, and BSS growth starves the SGDK heap that unpacks
     * the boot font. Preview scans are not frame critical. */
    int16_t sample_i[6][3], sample_j[6][3];
    uint8_t i, j, s, t, samples_i, samples_j;
    sb_hits_clear(h);
    for (i = 0; i < SB_PART_COUNT; i++)
    {
        uint8_t moved_i = (moved >> i) & 1;
        samples_i = sb_part_samples(pts, &sb_parts[i], sample_i);
        /* Floor penetration past the firm core. Resting contact
         * sits near zero and the baseline compare filters it. */
        for (s = 0; moved_i && s < samples_i; s++)
        {
            int16_t pen = (int16_t)(sb_mm_q8(sb_parts[i].r) -
                                    sample_i[s][1]);
            if (pen > 3)
                sb_hits_add(h, (uint16_t)(0x100 + i), sample_i[s][0], 0,
                            sample_i[s][2], (int16_t)(pen * 4));
        }
        for (j = (uint8_t)(i + 1); j < SB_PART_COUNT; j++)
        {
            int16_t rr;
            /* Trunk parts overlap by construction, and parts that
             * share a joint are one limb, not a collision. */
            if (j < 4) continue;
            if (!moved_i && !((moved >> j) & 1)) continue;
            if (sb_parts[i].a == sb_parts[j].a ||
                sb_parts[i].a == sb_parts[j].b ||
                sb_parts[i].b == sb_parts[j].a ||
                sb_parts[i].b == sb_parts[j].b)
                continue;
            rr = sb_mm_q8((uint16_t)(sb_parts[i].r + sb_parts[j].r));
            /* Samples lie between their part's endpoints, so parts
             * whose endpoint boxes are rr apart on any axis cannot
             * touch. Most pairs end here, before any sampling. */
            if (sb_parts_apart(pts, &sb_parts[i], &sb_parts[j], rr))
                continue;
            samples_j = sb_part_samples(pts, &sb_parts[j], sample_j);
            for (s = 0; s < samples_i; s++)
                for (t = 0; t < samples_j; t++)
                {
                    int16_t dx = (int16_t)(sample_j[t][0] - sample_i[s][0]);
                    int16_t dy = (int16_t)(sample_j[t][1] - sample_i[s][1]);
                    int16_t dz = (int16_t)(sample_j[t][2] - sample_i[s][2]);
                    int32_t d2 = sb_sq16(dx) + sb_sq16(dy) + sb_sq16(dz);
                    if (d2 < (int32_t)rr * rr)
                    {
                        int16_t d = sb_isqrt32(d2);
                        sb_hits_add(h, (uint16_t)(i * 16 + j),
                            (int16_t)((sample_i[s][0] + sample_j[t][0]) / 2),
                            (int16_t)((sample_i[s][1] + sample_j[t][1]) / 2),
                            (int16_t)((sample_i[s][2] + sample_j[t][2]) / 2),
                            (int16_t)((rr - d) * 4));
                    }
                }
        }
    }

    if (ball_r > 0)
    {
        for (i = 0; i < SB_POINT_COUNT; i++)
        {
            int16_t pr;
            if (ref && pts[i][0] == ref[i][0] && pts[i][1] == ref[i][1] &&
                pts[i][2] == ref[i][2])
                continue;
            pr = i == SB_CHEST ? 44 : i == SB_HEAD ? 34 :
                         i == SB_LUMBAR ? 37 : i == SB_PELVIS ? 30 : 24;
            int16_t rr = (int16_t)(ball_r + pr);
            int16_t dx = (int16_t)(pts[i][0] - ball[0]);
            int16_t dy = (int16_t)(pts[i][1] - ball[1]);
            int16_t dz = (int16_t)(pts[i][2] - ball[2]);
            int32_t d2 = sb_sq16(dx) + sb_sq16(dy) + sb_sq16(dz);
            if (d2 < (int32_t)rr * rr)
            {
                int16_t d = sb_isqrt32(d2);
                sb_hits_add(h, (uint16_t)(0x200 + i),
                    (int16_t)((pts[i][0] + ball[0]) / 2),
                    (int16_t)((pts[i][1] + ball[1]) / 2),
                    (int16_t)((pts[i][2] + ball[2]) / 2),
                    (int16_t)((rr - d) * 4));
            }
        }
    }
    if (mode == MODE_PLANK)
    {
        static const uint8_t ends[] = { SB_R_HAND, SB_L_HAND,
                                        SB_R_FOOT, SB_L_FOOT };
        for (i = 0; i < 4; i++)
        {
            int16_t x;
            if (ref && pts[ends[i]][0] == ref[ends[i]][0] &&
                pts[ends[i]][1] == ref[ends[i]][1] &&
                pts[ends[i]][2] == ref[ends[i]][2])
                continue;
            x = pts[ends[i]][0];
            int16_t y = pts[ends[i]][1];
            int16_t z = pts[ends[i]][2];
            int16_t dx = (int16_t)(x - BOARD_X);
            if (dx < 0) dx = (int16_t)-dx;
            if (z < 0) z = (int16_t)-z;
            /* Inside the board slab, or just through its top face. */
            if (dx <= BOARD_DEPTH && z <= BOARD_HALF &&
                y <= BOARD_Y + 20 && y >= BOARD_Y - 40)
                sb_hits_add(h, (uint16_t)(0x300 + ends[i]), x,
                            (int16_t)(BOARD_Y + 20),
                            pts[ends[i]][2],
                            (int16_t)((BOARD_Y + 20 - y) * 4 + 20));
        }
    }
}

#endif
