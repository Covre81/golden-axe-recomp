/* Golden Axe (W REV01) custom scene renderer.
 * Same shared GameVideo contract and presentation rules as the RKA renderer;
 * the formats and instruction sites are Golden Axe's own:
 *
 *   Plane B is the whole map (no parallax); plane A is the screen-space HUD.
 *   $FF4000  decompressed map, 128x32 block bytes
 *   $FFC214  block dictionary, 8 bytes per 16px block (4 name-table words)
 *   $FFC210/$FFC20C  map X/Y scroll; $FFC228  last camera X
 *   $FFD000  64 entities, 128 bytes each, in VDP sprite coordinates
 *   $FFCB00  640-byte SAT cache, DMA'd to VRAM $A800 at VBlank
 *   $00B7F8  AllocateEntitySprites: culls sprite X outside [$40,$200)
 *
 * The native 320px image is kept pixel-exact whenever it is centered; only
 * the margins are rebuilt. No guest state changes except the optional
 * Expanded Spawn Range X shift, which is session configuration.
 */
#include "goldenaxe_video.h"
#include "goldenaxe_hd_pack.h"
#include "genesis_runtime.h"
#include "video/genesis_vdp.h"
#include "video/genesis_dac.h"
#include "cmd_server.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { VIDEO_OFF, VIDEO_FIT, VIDEO_RATIO };
enum { MAX_SPRITES = 2048, HISTORY = 4, SAT_BYTES = 640, MAX_SPAWN_SHIFT = 300 };
enum { SITE_SPRITES_DONE = 0x00B8BE, SITE_SPAWN_PLACED = 0x0139EA };
enum { SPR_OPAQUE = 1, SPR_HIGH = 2 };

typedef struct {
    int16_t x, y;       /* VDP sprite coordinates, not wrapped to 9 bits */
    uint16_t attr;
    uint8_t size, fixed;
} Sprite;
typedef struct {
    uint8_t sat[SAT_BYTES];
    Sprite sprites[MAX_SPRITES];
    unsigned count, serial;
} Scene;

static int s_mode, s_requested_width = 320, s_expanded = 0;
static double s_ratio = 16.0 / 9.0;
static Scene s_history[HISTORY], s_presented;
static unsigned s_serial, s_frames;
static uint8_t *s_spr_idx, *s_spr_flags;
static int s_capacity, s_wide, s_mismatch_frames;
static int s_camera, s_camera_y, s_left, s_origin;
static unsigned s_cells_matched, s_cells_total, s_lines_wide, s_lines_native;
/* Dialog boxes are drawn straight into plane B over the map. */
enum { OVERLAY_MIN_CELLS = 12 };
static int s_overlay;

static unsigned r16(const uint8_t *r, unsigned a)
{ return (r[a & 65535u] << 8) | r[(a + 1) & 65535u]; }
static unsigned r32(const uint8_t *r, unsigned a)
{ return (r16(r, a) << 16) | r16(r, a + 2); }
static unsigned read8(unsigned a)
{
    a &= 0xFFFFFFu;
    return a < 0x80000u ? g_rom[a] : a >= 0xFF0000u ? g_ram[a & 65535u] : 0;
}
static unsigned read16(unsigned a) { return (read8(a) << 8) | read8(a + 1); }
static int unwrap(int value, int reference)
{ return reference + ((value - reference + 512) & 1023) - 512; }

static int configure(const char *mode)
{
    if (!mode) return 0;
    int next;
    double ratio = s_ratio;
    if (!strcmp(mode, "off")) next = VIDEO_OFF;
    else if (!strcmp(mode, "fit") || !strcmp(mode, "adaptive")) next = VIDEO_FIT;
    else {
        char *end;
        double w = strtod(mode, &end);
        if (end == mode || *end != ':') return 0;
        const char *den = end + 1;
        double h = strtod(den, &end);
        if (end == den || *end || !(w > 0) || !(h > 0) ||
            !(w / h > 0) || w / h > (double)INT_MAX / 480.0) return 0;
        ratio = w / h; next = VIDEO_RATIO;
    }
    s_mode = next; s_ratio = ratio;
    return 1;
}
static int enabled(void) { return s_mode != VIDEO_OFF; }
static int width(int dw, int dh, int nw, int nh)
{
    if (!enabled()) return 0;
    double result = s_mode == VIDEO_RATIO ? nh * s_ratio :
                    dw > 0 && dh > 0 ? (double)nh * dw / dh : nw;
    if (result > INT_MAX - 1.0) result = INT_MAX - 1.0;
    int pixels = (int)(result + 0.5);
    /* H32 screens are presented at the H40 width, as on a real display. */
    s_requested_width = pixels < 320 ? 320 : pixels;
    return s_requested_width;
}
int goldenaxe_video_set_spawn(const char *mode)
{
    if (mode && !strcmp(mode, "expanded")) s_expanded = 1;
    else if (mode && !strcmp(mode, "original")) s_expanded = 0;
    else return 0;
    return 1;
}
const char *goldenaxe_video_spawn_mode(void) { return s_expanded ? "expanded" : "original"; }
void goldenaxe_video_geometry(GoldenAxeVideoGeometry *out)
{
    if (!out) return;
    out->enabled = enabled();
    out->wide = s_wide;
    out->width = s_requested_width;
    out->camera = s_camera;
    out->camera_y = s_camera_y;
    out->view_left = s_left;
    out->origin = s_origin;
    out->map_cells_matched = s_cells_matched;
    out->map_cells = s_cells_total;
    out->wide_lines = s_lines_wide;
    out->native_lines = s_lines_native;
    out->frames = s_frames;
    out->sprites = s_presented.count;
    out->spawn_mode = goldenaxe_video_spawn_mode();
}

void goldenaxe_video_reset(void)
{
    memset(s_history, 0, sizeof s_history);
    memset(&s_presented, 0, sizeof s_presented);
    s_serial = s_frames = 0;
    s_wide = s_mismatch_frames = 0;
}

/* ------------------------------------------------------------------ */
/* Host-only presentation interpolation (T-M5-6).                      */
/* Never reads or writes guest state: capture copies presented rows,   */
/* interpolate blends two owned snapshots, state is a compact POD.     */
/* Default OFF: enabled only by presentation_configure(rate != 0).     */
/* ------------------------------------------------------------------ */
enum {
    GAXP_MAGIC        = 0x47415850u, /* 'GAXP' */
    GAXP_VERSION      = 1u,
    GAXP_MAX_WIDTH    = 4096,
    GAXP_MAX_LINES    = 512,
    GAXP_CUT_LINE_DIFF = 24,  /* mean per-channel delta that marks a line */
    GAXP_CUT_FRACTION  = 60   /* percent of such lines to call a scene cut */
};

typedef struct {
    uint32_t magic, version, flags, size;
    int32_t width, height, stride;
    uint32_t frame, prev_valid, cur_valid, cut, checksum;
} GaxpStateHeader;

typedef struct {
    uint32_t *prev, *cur, *build;
    int width, lines;          /* allocated geometry of each buffer */
    int build_lines;           /* rows captured into build so far */
    int cur_lines;             /* rows valid in cur */
    int prev_valid, cur_valid, enabled;
    unsigned frame;
} GaxpPresentation;

static GaxpPresentation s_p;

static uint32_t ga_p_checksum(const void *p, size_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 16777619u; }
    return h;
}

static void ga_presentation_reset(void)
{
    s_p.prev_valid = s_p.cur_valid = 0;
    s_p.build_lines = 0;
    s_p.cur_lines = 0;
    s_p.frame = 0;
}

/* Make sure each buffer holds width x lines pixels. Any growth or width
 * change drops the history, because old snapshots are not comparable. */
static int ga_p_reserve(int width, int lines)
{
    if (width == s_p.width && lines <= s_p.lines && s_p.build) return 1;
    size_t n = (size_t)width * (size_t)lines;
    uint32_t *a = (uint32_t *)calloc(n, sizeof *a);
    uint32_t *b = (uint32_t *)calloc(n, sizeof *b);
    uint32_t *c = (uint32_t *)calloc(n, sizeof *c);
    if (!a || !b || !c) { free(a); free(b); free(c); return 0; }
    free(s_p.prev); free(s_p.cur); free(s_p.build);
    s_p.prev = a; s_p.cur = b; s_p.build = c;
    s_p.width = width; s_p.lines = lines;
    ga_presentation_reset();
    return 1;
}

/* Promote the finished build buffer: prev <- cur <- build. */
static void ga_p_close_frame(void)
{
    uint32_t *old_prev = s_p.prev;
    s_p.prev = s_p.cur;
    s_p.cur_lines = s_p.build_lines;
    s_p.cur = s_p.build;
    s_p.build = old_prev;
    s_p.prev_valid = s_p.cur_valid;
    s_p.cur_valid = 1;
    s_p.build_lines = 0;
    ++s_p.frame;
}

static int ga_p_scene_cut(const uint32_t *a, const uint32_t *b, int width, int height)
{
    int changed = 0;
    for (int y = 0; y < height; ++y) {
        unsigned long long sum = 0;
        for (int x = 0; x < width; ++x) {
            uint32_t p = a[(size_t)y * (size_t)width + (size_t)x];
            uint32_t q = b[(size_t)y * (size_t)width + (size_t)x];
            for (int s = 0; s < 32; s += 8) {
                unsigned d = (p >> s) & 0xFFu, e = (q >> s) & 0xFFu;
                sum += d > e ? d - e : e - d;
            }
        }
        changed += (int)(sum / (unsigned long long)width / 4u) >= GAXP_CUT_LINE_DIFF;
    }
    return changed * 100 >= GAXP_CUT_FRACTION * height;
}

static uint32_t ga_p_blend(uint32_t a, uint32_t b, int tq)
{
    int t = 256 - tq;
    uint32_t out = 0;
    for (int s = 0; s < 32; s += 8) {
        uint32_t ca = (a >> s) & 0xFFu, cb = (b >> s) & 0xFFu;
        out |= (((ca * (uint32_t)t + cb * (uint32_t)tq + 128u) >> 8) & 0xFFu) << s;
    }
    return out;
}

static void ga_p_presentation_configure(int on)
{
    s_p.enabled = on ? 1 : 0;
    ga_presentation_reset();
}

static void ga_p_presentation_capture(const struct GVDP *vdp, int line,
                                      const uint32_t *image, int width, int native_w,
                                      const struct GVDPRasterRow *raster)
{
    (void)vdp; (void)native_w; (void)raster; /* host-only: guest is never touched */
    if (!s_p.enabled || !image || width <= 0 || line < 0) return;
    if (width > GAXP_MAX_WIDTH || line >= GAXP_MAX_LINES) { ga_presentation_reset(); return; }
    if (line == 0 && s_p.build_lines > 0) ga_p_close_frame();
    if (width != s_p.width || line >= s_p.lines || !s_p.build) {
        int lines = s_p.lines > line + 1 ? s_p.lines : line + 1;
        if (lines < 224) lines = 224;
        if (!ga_p_reserve(width, lines)) return;
    }
    memcpy(s_p.build + (size_t)line * (size_t)s_p.width, image, (size_t)width * sizeof *image);
    if (line + 1 > s_p.build_lines) s_p.build_lines = line + 1;
}

/* stride is in PIXELS (main.c s_frame_stride), rows are stride apart. */
static int ga_p_interpolate(double phase, uint32_t *image, int stride, int height)
{
    if (!s_p.enabled || !image || stride <= 0 || height <= 0) return 0;
    if (!s_p.build || s_p.build_lines < height || height > s_p.lines) return 0;
    if (stride < s_p.width) return 0;
    /* The frame just presented is still in build until the next line 0. */
    if (!s_p.cur_valid) return 0;
    if (s_p.cur_lines < height) return 0; /* previous frame incomplete */
    if (phase >= 1.0) return 0; /* latest frame: runner keeps the ordinary image */
    if (ga_p_scene_cut(s_p.cur, s_p.build, s_p.width, height)) return 0;
    if (!(phase > 0.0)) {
        for (int y = 0; y < height; ++y)
            memcpy(image + (size_t)y * (size_t)stride,
                   s_p.cur + (size_t)y * (size_t)s_p.width,
                   (size_t)s_p.width * sizeof *image);
        return 1;
    }
    int tq = (int)(phase * 256.0);
    if (tq < 1) tq = 1;
    if (tq > 255) tq = 255;
    for (int y = 0; y < height; ++y) {
        const uint32_t *a = s_p.cur + (size_t)y * (size_t)s_p.width;
        const uint32_t *b = s_p.build + (size_t)y * (size_t)s_p.width;
        uint32_t *o = image + (size_t)y * (size_t)stride;
        for (int x = 0; x < s_p.width; ++x) o[x] = a[x] == b[x] ? a[x] : ga_p_blend(a[x], b[x], tq);
    }
    return 1;
}

static size_t ga_p_presentation_state_save(void *dst, size_t capacity)
{
    GaxpStateHeader st;
    memset(&st, 0, sizeof st);
    st.magic = GAXP_MAGIC; st.version = GAXP_VERSION; st.flags = 0;
    st.size = (int32_t)sizeof st;
    st.width = s_p.width; st.height = s_p.lines; st.stride = s_p.width;
    st.frame = s_p.frame;
    st.prev_valid = (uint32_t)s_p.prev_valid; st.cur_valid = (uint32_t)s_p.cur_valid; st.cut = 0;
    st.checksum = ga_p_checksum(&st, offsetof(GaxpStateHeader, checksum));
    if (!dst) return sizeof st;
    if (capacity < sizeof st) return 0;
    memcpy(dst, &st, sizeof st);
    return sizeof st;
}

/* Returns nonzero on success: local_states.c treats 0 as failure. */
static int ga_p_presentation_state_load(const void *src, size_t size, int apply)
{
    GaxpStateHeader st;
    if (!src || size < sizeof st) return 0;
    memcpy(&st, src, sizeof st);
    if (st.magic != GAXP_MAGIC || st.version != GAXP_VERSION) return 0;
    if ((size_t)st.size != sizeof st) return 0;
    if (st.checksum != ga_p_checksum(&st, offsetof(GaxpStateHeader, checksum))) return 0;
    if (st.width < 0 || st.width > GAXP_MAX_WIDTH) return 0;
    if (st.height < 0 || st.height > GAXP_MAX_LINES) return 0;
    if (!apply) return 1; /* validate only */
    /* Pixel history is dropped on purpose: the runner resets presentation
     * before apply=1, and the restored guest will present fresh frames. */
    ga_presentation_reset();
    s_p.frame = st.frame;
    return 1;
}
/* Rebuild AllocateEntitySprites' list without its X cull: same active and
 * visibility tests, the same Y cull, the same back-to-front baseY buckets.
 * Everything after the cull matches loc_B8C0's piece emission. */
static void capture_piece_list(Scene *s, unsigned e)
{
    unsigned map = r32(g_ram, e + 0x0A) & 0xFFFFFFu;
    if (!map) return;
    int ex = (int16_t)r16(g_ram, e + 0x1C), ey = (int16_t)r16(g_ram, e + 0x18);
    /* Bit 0 of $2(a0) opts out of map scrolling; the two players always
     * belong to the world even though they scroll themselves. */
    int fixed = e >= 0xD100u && (g_ram[e + 2] & 1);
    unsigned count = read8(map) + 1, p = map + 3;
    for (unsigned i = 0; i < count && s->count < MAX_SPRITES; ++i, p += 5) {
        unsigned low = read8(p + 3) + g_ram[e + 9];
        unsigned high = (read8(p + 2) + g_ram[e + 8] + (low >> 8)) | g_ram[e + 0x17];
        Sprite *out = &s->sprites[s->count++];
        out->y = (int16_t)(ey + (int8_t)read8(p));
        out->x = (int16_t)(ex + (int8_t)read8(p + 4));
        out->size = (uint8_t)read8(p + 1);
        out->attr = (uint16_t)((high & 255u) << 8 | (low & 255u));
        out->fixed = (uint8_t)fixed;
    }
}
static void capture_scene(void)
{
    Scene *s = &s_history[++s_serial % HISTORY];
    s->serial = s_serial; s->count = 0;
    memcpy(s->sat, g_ram + 0xCB00, SAT_BYTES);
    for (int bucket = 255; bucket >= 0; --bucket)
        for (unsigned i = 0; i < 64; ++i) {
            unsigned e = 0xD000u + i * 0x80u;
            if (!g_ram[e] || (g_ram[e + 2] & 0x80) ||
                (int)((r16(g_ram, e + 0x20) & 0x1FEu) >> 1) != bucket) continue;
            if ((uint16_t)(r16(g_ram, e + 0x18) - 0x70u) > 0x130u) continue;
            capture_piece_list(s, e);
        }
}
/* Enemies are placed just outside the native edges (sprite X ~$1D0-$200 or
 * ~$60-$70) and walk in. Move only those beyond the wider edge so they enter
 * from it. Width comes from session configuration, never from the display. */
static void shift_spawn(void)
{
    if (!enabled() || !s_expanded) return;
    int margin = (s_requested_width - 320) / 2;
    if (margin > MAX_SPAWN_SHIFT) margin = MAX_SPAWN_SHIFT;
    if (margin <= 0) return;
    unsigned a = (g_cpu.A[0] & 65535u) + 0x1C;
    int x = (int)r16(g_ram, a) - 128;
    if (x >= 0 && x < 320) return;
    unsigned moved = (unsigned)(x + 128 + (x < 0 ? -margin : margin)) & 65535u;
    g_ram[a] = (uint8_t)(moved >> 8); g_ram[a + 1] = (uint8_t)moved;
}
int goldenaxe_video_hook(uint32_t pc)
{
    if (pc == SITE_SPRITES_DONE && enabled()) capture_scene();
    else if (pc == SITE_SPAWN_PLACED) shift_spawn();
    return 0;
}

static int tiles(unsigned bits) { return bits == 1 ? 64 : bits == 3 ? 128 : 32; }
static uint16_t plane(const GVDP *v, unsigned base, int x, int y)
{
    int wt = tiles(v->reg[16] & 3), ht = tiles((v->reg[16] >> 4) & 3);
    unsigned cell = (((unsigned)y >> 3) & (ht - 1)) * wt + (((unsigned)x >> 3) & (wt - 1));
    return (uint16_t)r16(v->vram, base + cell * 2u);
}
static uint8_t pixel(const GVDP *v, unsigned attr, int x, int y)
{
    unsigned px = (unsigned)x & 7u, py = (unsigned)y & 7u;
    if (attr & 0x0800) px ^= 7;
    if (attr & 0x1000) py ^= 7;
    unsigned byte = v->vram[((attr & 2047u) * 32u + py * 4u + px / 2u) & 65535u];
    unsigned nibble = px & 1 ? byte & 15 : byte >> 4;
    return nibble ? (uint8_t)(((attr >> 9) & 48u) | nibble) : 0;
}
static int map_width(void) { return (int)r16(g_ram, 0xC228) + 320; }
/* UpdateMap's lookup ($100E/$1024) for one map pixel. */
static uint16_t terrain(int x, int y)
{
    unsigned block = g_ram[0x4000u + (((unsigned)y >> 4) & 31u) * 128u + (((unsigned)x >> 4) & 127u)];
    return (uint16_t)read16(r32(g_ram, 0xC214) + block * 8u +
                            (((unsigned)y >> 3) & 1u) * 4u + (((unsigned)x >> 3) & 1u) * 2u);
}
/* Past either map end, continue the outermost 16px block column. */
static int map_x(int wx, int map_w)
{
    if (wx < 0) return wx & 15;
    if (wx >= map_w) return map_w - 16 + (wx & 15);
    return wx;
}
static int view_left(int camera, int w, int map_w)
{
    if (map_w < w) return (map_w - w) / 2;
    int left = camera - (w - 320) / 2;
    if (left < 0) left = 0;
    if (left > map_w - w) left = map_w - w;
    return left;
}
/* The wide view only applies while the live plane B really shows the map:
 * title, menu and cutscene screens fail this and stay centered. A couple of
 * mismatching frames are tolerated so one stale column cannot flash bars. */
static void qualify_scene(const GVDP *v, int nw, int hb, int vb)
{
    unsigned base = (v->reg[4] & 7u) << 13, table = r32(g_ram, 0xC214) & 0xFFFFFFu;
    s_cells_matched = s_cells_total = 0;
    int ok = nw == 320 && (v->reg[1] & 64) && !(v->reg[12] & 14) && !(v->reg[11] & 7) &&
             map_width() >= 320 && map_width() <= 2048 &&
             ((table && table < 0x80000u) || table >= 0xFF0000u);
    if (ok)
        for (int cy = 0; cy < 28; ++cy)
            for (int cx = 0; cx < 40; ++cx) {
                uint16_t live = plane(v, base, cx * 8 - hb, cy * 8 + vb);
                uint16_t map = terrain(s_camera + cx * 8, s_camera_y + cy * 8);
                if (!live && !map) continue;
                ++s_cells_total;
                s_cells_matched += live == map;
            }
    ok = ok && s_cells_total >= 200 && s_cells_matched * 5 >= s_cells_total * 4;
    s_overlay = ok && s_cells_total - s_cells_matched >= OVERLAY_MIN_CELLS;
    if (ok) { s_wide = 1; s_mismatch_frames = 0; }
    else if (++s_mismatch_frames >= 3) s_wide = 0;
}
/* Present the newest captured actor list whose SAT is the one in VRAM, so
 * margin actors never run a frame ahead of the native picture. */
static void select_scene(const GVDP *v)
{
    unsigned sat = (v->reg[5] & 0x7Eu) << 9;
    if (sat + SAT_BYTES > 65536u) return;
    const Scene *best = NULL;
    for (int i = 0; i < HISTORY; ++i) {
        const Scene *s = &s_history[i];
        if (s->serial && (!best || s->serial > best->serial) &&
            !memcmp(s->sat, v->vram + sat, SAT_BYTES)) best = s;
    }
    if (best && best->serial != s_presented.serial) s_presented = *best;
}
static void draw_sprite(const GVDP *v, const Sprite *s, int line, int w, int origin, int center)
{
    int y = s->y - 128, h = (s->size & 3) + 1, cells = ((s->size >> 2) & 3) + 1;
    if (line < y || line >= y + h * 8) return;
    int left = (s->fixed ? center : origin) + s->x - 128;
    int row = line - y, vflip = s->attr & 0x1000, hflip = s->attr & 0x0800;
    if (vflip) row = h * 8 - 1 - row;
    for (int i = 0; i < cells * 8; ++i) {
        int px = left + i;
        if (px < 0 || px >= w || (s_spr_flags[px] & SPR_OPAQUE)) continue;
        int col = hflip ? cells * 8 - 1 - i : i;
        unsigned tile = (s->attr & 2047u) + (unsigned)(col >> 3) * (unsigned)h + (unsigned)(row >> 3);
        unsigned byte = v->vram[(tile * 32u + (row & 7u) * 4u + (col & 7u) / 2u) & 65535u];
        unsigned nibble = col & 1 ? byte & 15 : byte >> 4;
        if (!nibble) continue;
        s_spr_idx[px] = (uint8_t)(((s->attr >> 9) & 48u) | nibble);
        s_spr_flags[px] = (uint8_t)(SPR_OPAQUE | (s->attr & 0x8000 ? SPR_HIGH : 0));
    }
}
static void present_centered(const uint32_t *native, int nw, uint32_t *out, int w)
{
    for (int x = 0; x < w; ++x) out[x] = 0xFF000000u;
    if (nw < 320) {
        for (int x = 0; x < 320; ++x) out[(w - 320) / 2 + x] = native[x * nw / 320];
    } else memcpy(out + (w - nw) / 2, native, (size_t)nw * sizeof *out);
}
static void scanline(const GVDP *v, int line, const uint32_t *native, int nw,
                     uint32_t *out, int w)
{
    unsigned hs = (v->reg[13] & 63u) << 10;
    int ha = (int16_t)r16(v->vram, hs), hb = (int16_t)r16(v->vram, hs + 2);
    int va = v->vsram[0] & 1023, vb = v->vsram[1] & 1023;
    if (!line) {
        ++s_frames;
        s_lines_wide = s_lines_native = 0;
        if (w > s_capacity) {
            uint8_t *a = malloc((size_t)w), *b = malloc((size_t)w);
            if (a && b) { free(s_spr_idx); free(s_spr_flags); s_spr_idx = a; s_spr_flags = b; s_capacity = w; }
            else { free(a); free(b); }
        }
        s_camera = unwrap(-hb, (int)r16(g_ram, 0xC210));
        s_camera_y = unwrap(vb, (int)r16(g_ram, 0xC20C));
        qualify_scene(v, nw, hb, vb);
        select_scene(v);
        /* A blocking dialog never reaches the capture hook, so after a state
         * load nothing refills the list. Its RAM SAT can also be a frame ahead
         * of VRAM and never match, so a rebuilt list is presented directly. */
        if (s_wide && !s_presented.count) {
            capture_scene();
            s_presented = s_history[s_serial % HISTORY];
        }
        s_left = view_left(s_camera, w, map_width());
        s_origin = s_camera - s_left;
    }
    if (!s_wide || nw != 320 || w > s_capacity) {
        ++s_lines_native;
        present_centered(native, nw, out, w);
        return;
    }
    ++s_lines_wide;
    uint32_t palette[64];
    for (int i = 0; i < 64; ++i) palette[i] = genesis_dac_cram_to_argb(v->cram[i], GENESIS_DAC_NORMAL);
    unsigned backdrop = v->reg[7] & 63, ba = (v->reg[2] & 56u) << 10, bb = (v->reg[4] & 7u) << 13;
    int origin = s_origin, center = (w - nw) / 2, map_w = map_width(), wy = s_camera_y + line;
    int copy = origin == center;

    memset(s_spr_flags, 0, (size_t)w);
    for (unsigned i = 0; i < s_presented.count; ++i)
        draw_sprite(v, &s_presented.sprites[i], line, w, origin, center);

    for (int x = 0; x < w; ++x) {
        int nx = x - origin;
        if (copy && nx == 0) { x += nw - 1; continue; }
        int sx = x - center;
        uint16_t b = 0;
        uint8_t bp = 0;
        int overlay = 0;
        if (s_overlay && sx >= 0 && sx < nw) {
            /* A plane B dialog is screen space like its plane A text: keep
             * it centered and let the world show through where it was. */
            b = plane(v, bb, sx - hb, line + vb);
            overlay = b != terrain(s_camera + sx, wy);
            if (overlay) bp = pixel(v, b, sx - hb, line + vb);
        }
        if (overlay) {
        } else if (nx >= 0 && nx < nw && !s_overlay) {
            b = plane(v, bb, nx - hb, line + vb);
            bp = pixel(v, b, nx - hb, line + vb);
        } else {
            int tx = map_x(s_camera + nx, map_w);
            b = terrain(tx, wy);
            bp = pixel(v, b, tx, wy);
        }
        /* Plane A is screen space. Inside the native width it is exact; a
         * full-width fill reaching a native edge continues past that edge. */
        int ax = (sx < 0 ? sx & 7 : sx >= nw ? nw - 8 + (sx & 7) : sx) - ha;
        uint16_t a = plane(v, ba, ax, line + va);
        uint8_t ap = pixel(v, a, ax, line + va);
        int a_hi = ap && (a & 0x8000), b_hi = bp && (b & 0x8000);
        unsigned f = s_spr_flags[x], s_op = f & SPR_OPAQUE, s_hi = f & SPR_HIGH;
        unsigned idx = s_op && s_hi ? s_spr_idx[x] : a_hi ? ap : b_hi ? bp :
                       s_op ? s_spr_idx[x] : ap ? ap : bp ? bp : backdrop;
        out[x] = palette[idx];
    }
    if (copy) memcpy(out + origin, native, (size_t)nw * sizeof *out);
}
void goldenaxe_video_command(int id, const char *json)
{
    (void)json;
    GoldenAxeVideoGeometry g;
    goldenaxe_video_geometry(&g);
    char out[400];
    snprintf(out, sizeof out, "{\"id\":%d,\"enabled\":%d,\"wide\":%d,\"width\":%d,\"camera\":%d,"
        "\"camera_y\":%d,\"view_left\":%d,\"origin\":%d,\"map_cells_matched\":%u,\"map_cells\":%u,"
        "\"wide_lines\":%u,\"native_lines\":%u,\"frames\":%u,\"sprites\":%u,\"spawn_mode\":\"%s\"}",
        id, g.enabled, g.wide, g.width, g.camera, g.camera_y, g.view_left, g.origin,
        g.map_cells_matched, g.map_cells, g.wide_lines, g.native_lines, g.frames,
        g.sprites, g.spawn_mode);
    cmd_send_response(out);
}
/* Pure presentation overlay: never writes to g_ram/VRAM/CRAM.
 * w == 320: native 4:3 path.
 * w > 320 && !s_wide (or w > s_capacity): pillarbox centered [center, center+320).
 * w > 320 && s_wide: mirrors scanline() Plane B (dialog overlay / live plane B /
 * terrain margins), extended Plane A HUD guard, and opaque sprite guard. */
static void goldenaxe_hd_overlay_scanline(const GVDP *v, int line, uint32_t *out, int w)
{
    if (w < 320 || !goldenaxe_hd_pack_enabled()) return;
    uint32_t palette[64];
    for (int i = 0; i < 64; ++i)
        palette[i] = genesis_dac_cram_to_argb(v->cram[i], GENESIS_DAC_NORMAL);
    unsigned hs = (v->reg[13] & 63u) << 10;
    int ha = (int16_t)r16(v->vram, hs), hb = (int16_t)r16(v->vram, hs + 2);
    int va = v->vsram[0] & 1023, vb = v->vsram[1] & 1023;
    unsigned bb = (v->reg[4] & 7u) << 13;
    unsigned ba = (v->reg[2] & 56u) << 10;
    const int nw = 320;
    const int center = (w - nw) / 2;
    const int wide = w > nw && s_wide && w <= s_capacity;
    const int wy = s_camera_y + line;
    const int map_w = wide ? map_width() : 0;
    const int origin = s_origin;

    for (int x = 0; x < w; ++x) {
        int cx, cy = line + vb;
        uint16_t attr = 0;
        uint8_t bp = 0;
        if (wide) {
            if (s_spr_flags && (s_spr_flags[x] & SPR_OPAQUE)) continue;
            int nx = x - origin, sx = x - center;
            int overlay = 0;
            if (s_overlay && sx >= 0 && sx < nw) {
                cx = sx - hb;
                attr = plane(v, bb, cx, cy);
                overlay = attr != terrain(s_camera + sx, wy);
                if (overlay) bp = pixel(v, attr, cx, cy);
            }
            if (overlay) {
            } else if (nx >= 0 && nx < nw && !s_overlay) {
                cx = nx - hb;
                attr = plane(v, bb, cx, cy);
                bp = pixel(v, attr, cx, cy);
            } else {
                int tx = map_x(s_camera + nx, map_w);
                cx = tx;
                cy = wy;
                attr = terrain(tx, wy);
                bp = pixel(v, attr, tx, wy);
            }
            if (!bp) continue;
            int ax = (sx < 0 ? sx & 7 : sx >= nw ? nw - 8 + (sx & 7) : sx) - ha;
            if (pixel(v, plane(v, ba, ax, line + va), ax, line + va)) continue;
        } else {
            if (x < center || x >= center + nw) continue;
            int lx = x - center;
            cx = lx - hb;
            attr = plane(v, bb, cx, cy);
            bp = pixel(v, attr, cx, cy);
            if (!bp) continue;
            if (pixel(v, plane(v, ba, lx - ha, line + va), lx - ha, line + va)) continue;
        }
        unsigned off = ((attr & 2047u) * 32u) & 65535u;
        uint8_t orig[32];
        for (int i = 0; i < 32; ++i) orig[i] = v->vram[(off + (unsigned)i) & 65535u];
        uint8_t repl[32];
        if (!goldenaxe_hd_pack_find((uint16_t)(attr & 2047u), goldenaxe_hd_pack_crc32(orig, 32), repl)) continue;
        if ((out[x] & 0x00FFFFFFu) != (palette[bp] & 0x00FFFFFFu)) continue;
        unsigned px = (unsigned)cx & 7u, py = (unsigned)cy & 7u;
        if (attr & 0x0800) px ^= 7;
        if (attr & 0x1000) py ^= 7;
        unsigned byte = repl[py * 4u + px / 2u];
        unsigned nib = px & 1u ? byte & 15u : byte >> 4;
        if (!nib) continue;
        unsigned idx = ((attr >> 9) & 48u) | nib;
        out[x] = (out[x] & 0xFF000000u) | (palette[idx] & 0x00FFFFFFu);
    }
}

const GameVideo goldenaxe_video = {
    configure, enabled, width, scanline,
    goldenaxe_hd_overlay_scanline, NULL, NULL, NULL, NULL,
    ga_p_presentation_configure, ga_p_presentation_capture,
    ga_p_interpolate, ga_presentation_reset,
    ga_p_presentation_state_save, ga_p_presentation_state_load
};
