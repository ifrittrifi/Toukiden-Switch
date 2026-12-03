/* Pemuat OBJ sederhana dan rasterizer CPU. Tidak bergantung pada libnx. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH 1280
#define HEIGHT 720

typedef struct { float x, y, z; } Vec;
typedef struct { Vec *v; int (*f)[3]; int nv, nf; } Model;

static float depth[WIDTH * HEIGHT];

static void model_free(Model *m)
{
    free(m->v);
    free(m->f);
    memset(m, 0, sizeof *m);
}

/* Pusatkan model dan skalakan ke kisaran -1..1. */
static void model_normalize(Model *m)
{
    Vec lo = m->v[0], hi = m->v[0];
    for (int i = 1; i < m->nv; i++) {
        Vec p = m->v[i];
        lo.x = fminf(lo.x, p.x); lo.y = fminf(lo.y, p.y); lo.z = fminf(lo.z, p.z);
        hi.x = fmaxf(hi.x, p.x); hi.y = fmaxf(hi.y, p.y); hi.z = fmaxf(hi.z, p.z);
    }
    float half = fmaxf(hi.x - lo.x, fmaxf(hi.y - lo.y, hi.z - lo.z)) / 2;
    if (half <= 0) half = 1;
    for (int i = 0; i < m->nv; i++) {
        m->v[i].x = (m->v[i].x - (lo.x + hi.x) / 2) / half;
        m->v[i].y = (m->v[i].y - (lo.y + hi.y) / 2) / half;
        m->v[i].z = (m->v[i].z - (lo.z + hi.z) / 2) / half;
    }
}

/* Hanya baris "v x y z" dan "f a b c". Kembalikan 1 jika berhasil. */
static int model_load(Model *m, const char *path)
{
    char line[256];
    int nv = 0, nf = 0, a, b, c;
    FILE *fp = fopen(path, "r");
    memset(m, 0, sizeof *m);
    if (!fp) return 0;
    while (fgets(line, sizeof line, fp)) {
        if (line[0] == 'v' && line[1] == ' ') nv++;
        else if (line[0] == 'f' && line[1] == ' ') nf++;
    }
    if (nv && nf) {
        m->v = malloc(sizeof *m->v * nv);
        m->f = malloc(sizeof *m->f * nf);
    }
    if (!m->v || !m->f) { fclose(fp); model_free(m); return 0; }
    rewind(fp);
    while (fgets(line, sizeof line, fp)) {
        Vec p;
        if (m->nv < nv && sscanf(line, "v %f %f %f", &p.x, &p.y, &p.z) == 3) {
            m->v[m->nv++] = p;
        } else if (m->nf < nf && sscanf(line, "f %d %d %d", &a, &b, &c) == 3) {
            if (a < 1 || b < 1 || c < 1 || a > nv || b > nv || c > nv) continue;
            m->f[m->nf][0] = a - 1;
            m->f[m->nf][1] = b - 1;
            m->f[m->nf][2] = c - 1;
            m->nf++;
        }
    }
    fclose(fp);
    if (m->nv != nv || !m->nf) { model_free(m); return 0; }
    model_normalize(m);
    return 1;
}

/* Piksel RGBA8: R di byte terendah. stride dalam piksel. */
static uint32_t rgb(int r, int g, int b)
{
    return 0xff000000u | (uint32_t)b << 16 | (uint32_t)g << 8 | (uint32_t)r;
}

static Vec project(Vec p, float yaw, float pitch, float zoom)
{
    float x = p.x * cosf(yaw) + p.z * sinf(yaw);
    float z = -p.x * sinf(yaw) + p.z * cosf(yaw);
    float y = p.y * cosf(pitch) - z * sinf(pitch);
    z = p.y * sinf(pitch) + z * cosf(pitch);
    float s = HEIGHT * 0.45f * zoom;
    Vec out = { WIDTH / 2 + x * s, HEIGHT / 2 - y * s, z * s };
    return out;
}

static void render(const Model *m, uint32_t *buf, int stride,
                   float yaw, float pitch, float zoom)
{
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            buf[y * stride + x] = rgb(32, 32, 48);
            depth[y * WIDTH + x] = -1e30f;
        }
    for (int i = 0; i < m->nf; i++) {
        Vec p = project(m->v[m->f[i][0]], yaw, pitch, zoom);
        Vec q = project(m->v[m->f[i][1]], yaw, pitch, zoom);
        Vec r = project(m->v[m->f[i][2]], yaw, pitch, zoom);
        float area = (q.x - p.x) * (r.y - p.y) - (r.x - p.x) * (q.y - p.y);
        if (fabsf(area) < 1e-6f) continue;
        float ax = q.x - p.x, ay = q.y - p.y, az = q.z - p.z;
        float bx = r.x - p.x, by = r.y - p.y, bz = r.z - p.z;
        float nx = ay * bz - az * by, ny = az * bx - ax * bz;
        float len = sqrtf(nx * nx + ny * ny + area * area);
        int s = 50 + (int)(200 * fabsf(area) / len);
        uint32_t color = rgb(s, s, s);
        int x0 = (int)fmaxf(0, fminf(p.x, fminf(q.x, r.x)));
        int y0 = (int)fmaxf(0, fminf(p.y, fminf(q.y, r.y)));
        int x1 = (int)fminf(WIDTH - 1, fmaxf(p.x, fmaxf(q.x, r.x)));
        int y1 = (int)fminf(HEIGHT - 1, fmaxf(p.y, fmaxf(q.y, r.y)));
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                float px = x + 0.5f, py = y + 0.5f;
                float a = ((q.x - px) * (r.y - py) - (r.x - px) * (q.y - py)) / area;
                float b = ((r.x - px) * (p.y - py) - (p.x - px) * (r.y - py)) / area;
                float c = 1 - a - b;
                if (a < 0 || b < 0 || c < 0) continue;
                float z = a * p.z + b * q.z + c * r.z;
                if (z > depth[y * WIDTH + x]) {
                    depth[y * WIDTH + x] = z;
                    buf[y * stride + x] = color;
                }
            }
    }
}
