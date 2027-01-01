// Triangle culling for the RSX: the positions of a cached display list go through the draw's matrices, and the index
// list comes out without the triangles that face away or lie wholly outside the view. The RSX then runs its vertex
// program only for what is left. The rest of the output is triangles of one point, which cost it next to nothing.
#include <spu_intrinsics.h>
#include <string.h>

#include "../spujob.h"
#include "job_spu.h"

typedef vec_float4 V;
typedef vec_uchar16 B;

#define POS_CHUNK 256
#define IDX_CHUNK 8160 // whole triangles, a multiple of 16 bytes

static CullJob c __attribute__((aligned(128)));
// Triangles the first of two matrices shows, a bit each (more than this: the second is not looked at, all stay).
#define SEEN_TRIS 65536
typedef struct Room {
    V pos[POS_CHUNK];
    V leaf[POS_CHUNK]; // the middle of each vertex's leaf, and its size times its limit
    V clip[CULL_MAX_VERTS]; // x, y, w, -
    uint16_t idx[IDX_CHUNK] __attribute__((aligned(128)));
    uint16_t out[IDX_CHUNK + 8] __attribute__((aligned(128)));
    uint16_t ordered[IDX_CHUNK] __attribute__((aligned(128)));
    uint8_t code[CULL_MAX_VERTS];
    uint8_t seen[SEEN_TRIS / 8];
    uint8_t bin[IDX_CHUNK / 3 + 1]; // each triangle's distance: 4 steps to a doubling
} __attribute__((aligned(128))) Room;
_Static_assert(sizeof(Room) <= CULL_SCRATCH, "the culling's room");
uint32_t cull_in, cull_kept;

// The first n of out[] by their bins, as they came within one.
static const uint16_t* by_distance(Room* room, uint32_t n)
{
    const uint16_t* const out = room->out;
    const uint8_t* const bin = room->bin;
    uint16_t* const ordered = room->ordered;
    uint16_t at[64];
    uint32_t i, sum = 0;

    memset(at, 0, sizeof(at));
    for (i = 0; i < n / 3; i++) {
        at[bin[i]]++;
    }
    for (i = 0; i < 64; i++) {
        uint32_t k = at[i];

        at[i] = (uint16_t) sum;
        sum += k;
    }
    for (i = 0; i < n / 3; i++) {
        uint32_t to = at[bin[i]]++ * 3;

        ordered[to] = out[3 * i];
        ordered[to + 1] = out[3 * i + 1];
        ordered[to + 2] = out[3 * i + 2];
    }
    return ordered;
}

static inline V splat(V v, int i)
{
    static const B s[3] = { { 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3 },
                            { 4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7 },
                            { 8, 9, 10, 11, 8, 9, 10, 11, 8, 9, 10, 11, 8, 9, 10, 11 } };

    return spu_shuffle(v, v, s[i]);
}

// Makes leaves far away for their size smaller, towards their middles. c0 to c3: the columns of model to clip for the
// picture the job is for. The ones that are gone are marked in code as if behind a sixth plane.
static void shrink(Room* room, uint32_t n, uint8_t* code, const V col[4], int write)
{
    const V unproj = { c.unproj[0], c.unproj[1], 1.0f, 0.0f }, thin = spu_splats(c.thin);
    const V end = spu_splats(THIN_END), rate = spu_splats(1.0f / (THIN_END - 1.0f));
    const V one = spu_splats(1.0f), zero = spu_splats(0.0f), least = spu_splats(0.04f);
    const V scale = { c.leaf_scale, c.leaf_scale, c.leaf_scale, 0.0f }, w1 = { 0.0f, 0.0f, 0.0f, 1.0f };
    uint32_t i;

    for (i = 0; i < n; i++) {
        const V mid = room->leaf[i];
        V q = spu_madd(splat(mid, 0), col[0], spu_madd(splat(mid, 1), col[1], spu_madd(splat(mid, 2), col[2], col[3])));
        V limit = spu_mul(spu_promote(spu_extract(mid, 3), 0), thin), far, s;
        vec_uint4 gone;

        q = spu_mul(q, unproj);
        q = spu_mul(q, q);
        far = spu_add(spu_add(q, splat(q, 1)), splat(q, 2));
        far = spu_mul(far, spu_rsqrte(far));
        s = spu_mul(spu_nmsub(far, spu_re(limit), end), rate);
        s = spu_sel(s, one, spu_cmpgt(s, one));
        // limit 0: the leaf stays
        s = spu_sel(s, one, spu_cmpeq(limit, zero));
        gone = spu_cmpgt(least, s);
        code[i] |= (uint8_t) (spu_extract(gone, 0) & 0x20);
        if (write) {
            const V p = spu_madd(spu_sub(room->pos[i], mid), splat(s, 0), mid);

            room->pos[i] = spu_madd(p, scale, w1);
        }
    }
}

int job_cull(uint32_t ea)
{
    static const B yzx = { 4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 13, 14, 15 };
    static const B zxy = { 8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 12, 13, 14, 15 };
    static const B xyab = { 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23 };
    const V absmask = (V) spu_splats(0x7FFFFFFFu), margin = spu_splats(1.002f), neg = (V) spu_splats(0x80000000u);
    const V tol = spu_splats(1e-5f);
    uint32_t v, i, n, done, written = 0, fill = 0, pass, last;
    V c0, c1, c2, c3, face, col[4];
    Room* const room = (Room*) job_scratch;
    V* const pos = room->pos;
    V* const clip = room->clip;
    uint8_t* const code = room->code;
    uint8_t* const seen = room->seen;
    uint8_t* const bin = room->bin;
    uint16_t* const idx = room->idx;
    uint16_t* const out = room->out;

    job_get(&c, ea, sizeof(c));
    if (c.nverts == 0 || c.nverts > CULL_MAX_VERTS || c.nidx % 3 != 0) {
        return 0;
    }
    last = c.twin && c.nidx / 3 <= SEEN_TRIS ? 1 : 0;
    if (last) {
        memset(seen, 0, sizeof(room->seen));
    }
    face = spu_splats(c.face);
    for (pass = 0; pass <= last; pass++) {
    uint32_t tri = 0;

    if (pass == 1) {
        memcpy(c.m, c.m2, sizeof(c.m));
    }
    // Columns of the rows x, y, w.
    c0 = (V) { c.m[0][0], c.m[1][0], c.m[2][0], 0 };
    c1 = (V) { c.m[0][1], c.m[1][1], c.m[2][1], 0 };
    c2 = (V) { c.m[0][2], c.m[1][2], c.m[2][2], 0 };
    c3 = (V) { c.m[0][3], c.m[1][3], c.m[2][3], 0 };
    if (pass == 0) {
        col[0] = c0;
        col[1] = c1;
        col[2] = c2;
        col[3] = c3;
    }
    for (v = 0; v < c.nverts; v += n) {
        n = c.nverts - v < POS_CHUNK ? c.nverts - v : POS_CHUNK;
        job_get(pos, c.pos_ea + v * 16, n * 16);
        for (i = 0; i < n; i++) {
            V p = pos[i];
            V q = spu_madd(splat(p, 0), c0, spu_madd(splat(p, 1), c1, spu_madd(splat(p, 2), c2, c3)));
            V w = splat(q, 2);
            V ab = spu_shuffle(q, spu_xor(q, neg), xyab); // x, y, -x, -y

            clip[v + i] = q;
            // Outside the right, top, left, bottom plane; behind the eye.
            code[v + i] = (uint8_t) (spu_extract(spu_gather(spu_cmpgt(ab, spu_mul(w, margin))), 0) |
                                     (spu_extract(spu_gather(spu_cmpgt(spu_splats(0.0f), w)), 0) & 1) << 4);
        }
        if (c.thin != 0.0f) {
            job_get(room->leaf, c.leaf_ea + v * 16, n * 16);
            shrink(room, n, code + v, col, pass == last);
            if (pass == last) {
                job_put(pos, c.leaf_out_ea + v * 16, n * 16);
            }
        }
    }
    for (done = 0; done < c.nidx; done += n) {
        n = c.nidx - done < IDX_CHUNK ? c.nidx - done : IDX_CHUNK;
        job_get(idx, c.idx_ea + done * 2, (n * 2 + 15) & ~15u);
        for (i = 0; i < n; i += 3, tri++) {
            uint32_t ia = idx[i], ib = idx[i + 1], ic = idx[i + 2], keep;
            const uint32_t la = ia - c.base, lb = ib - c.base, lc = ic - c.base;
            V a = clip[la], b = clip[lb], d = clip[lc];
            V p = spu_mul(spu_shuffle(b, b, yzx), spu_shuffle(d, d, zxy));
            V m = spu_mul(spu_shuffle(b, b, zxy), spu_shuffle(d, d, yzx));
            V t = spu_mul(a, spu_sub(p, m));
            V s = spu_mul(spu_and(a, absmask), spu_add(spu_and(p, absmask), spu_and(m, absmask)));

            // det(a, b, d) over x, y, w: the side the triangle shows, right across the eye plane too. Within the
            // rounding of the terms the RSX decides.
            t = spu_add(spu_add(t, splat(t, 1)), splat(t, 2));
            s = spu_add(spu_add(s, splat(s, 1)), splat(s, 2));
            keep = (code[la] & code[lb] & code[lc]) == 0;
            keep &= ia != ib && ib != ic && ia != ic;
            keep &= ~spu_extract(spu_gather(spu_cmpgt(spu_mul(t, face), spu_mul(s, tol))), 0) >> 3;
            if (pass != last) {
                seen[tri >> 3] |= (uint8_t) ((keep & 1) << (tri & 7));
                continue;
            }
            if (last) {
                keep |= seen[tri >> 3] >> (tri & 7);
            }
            if (c.sort) {
                // The nearest corner's w: its exponent and two more bits.
                V near = spu_sel(a, b, spu_cmpgt(a, b));
                int k;

                near = spu_sel(near, d, spu_cmpgt(near, d));
                k = (spu_extract((vec_int4) near, 2) >> 21) - 508;
                bin[fill / 3] = (uint8_t) (k < 0 ? 0 : k > 63 ? 63 : k);
            }
            out[fill] = (uint16_t) ia;
            out[fill + 1] = (uint16_t) ib;
            out[fill + 2] = (uint16_t) ic;
            fill += keep & 1 ? 3 : 0;
            if (fill == IDX_CHUNK) {
                job_put(c.sort ? by_distance(room, fill) : out, c.out_ea + written * 2, IDX_CHUNK * 2);
                written += IDX_CHUNK;
                fill = 0;
            }
        }
    }
    }
    cull_in += c.nidx / 3;
    cull_kept += (written + fill) / 3;
    if (c.sort && fill != 0) {
        memcpy(out, by_distance(room, fill), fill * 2);
    }
    while (written < c.nidx) {
        uint32_t left = c.nidx - written;

        n = left < IDX_CHUNK ? left : IDX_CHUNK;
        memset(out + fill, 0, (IDX_CHUNK - fill) * 2);
        job_put(out, c.out_ea + written * 2, (n * 2 + 15) & ~15u);
        written += n;
        fill = 0;
    }
    return 1;
}
