// BC7 (mode 6: one line of RGBA colours, 16 steps) with mip levels for tools/ui_upscale.py, which loads this as a DLL:
//   clang++ -std=c++20 -O3 -march=native -shared -o build/bc7pack.dll tools/bc7pack.cpp
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

const int kW[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

struct Bits {
    uint8_t* o;
    int at = 0;
    void Put(uint32_t v, int n) {
        for (int i = 0; i < n; i++, at++)
            if (v >> i & 1) o[at >> 3] |= uint8_t(1 << (at & 7));
    }
};

// an endpoint as 7 bits a channel and a shared lowest bit
void Quantize(const float* e, int* q, int& p) {
    float best = 1e30f;
    for (int b = 0; b < 2; b++) {
        int t[4];
        float err = 0;
        for (int c = 0; c < 4; c++) {
            t[c] = std::clamp(int(std::lround((e[c] - b) / 2)), 0, 127);
            const float d = float(t[c] * 2 + b) - e[c];
            err += d * d;
        }
        if (err < best) best = err, p = b, std::copy(t, t + 4, q);
    }
}

float Assign(const float px[16][4], const int q[2][4], const int p[2], int* idx) {
    float pal[16][4], total = 0;
    for (int i = 0; i < 16; i++)
        for (int c = 0; c < 4; c++)
            pal[i][c] = float(((64 - kW[i]) * (q[0][c] * 2 + p[0]) + kW[i] * (q[1][c] * 2 + p[1]) + 32) >> 6);
    for (int k = 0; k < 16; k++) {
        float best = 1e30f;
        for (int i = 0; i < 16; i++) {
            float e = 0;
            for (int c = 0; c < 4; c++) e += (px[k][c] - pal[i][c]) * (px[k][c] - pal[i][c]);
            if (e < best) best = e, idx[k] = i;
        }
        total += best;
    }
    return total;
}

void Block(const float px[16][4], uint8_t* out) {
    float mean[4] = {}, cov[4][4] = {}, axis[4] = {1, 1, 1, 1};
    for (int k = 0; k < 16; k++)
        for (int c = 0; c < 4; c++) mean[c] += px[k][c] / 16;
    for (int k = 0; k < 16; k++)
        for (int a = 0; a < 4; a++)
            for (int b = 0; b < 4; b++) cov[a][b] += (px[k][a] - mean[a]) * (px[k][b] - mean[b]);
    int big = 0;
    for (int c = 1; c < 4; c++)
        if (cov[c][c] > cov[big][big]) big = c;
    for (int c = 0; c < 4; c++) axis[c] = cov[big][c];  // never at right angles to the main direction
    for (int it = 0; it < 6; it++) {
        float n[4] = {}, l = 0;
        for (int a = 0; a < 4; a++)
            for (int b = 0; b < 4; b++) n[a] += cov[a][b] * axis[b];
        for (float v : n) l = std::max(l, std::fabs(v));
        if (l < 1e-6f) break;
        for (int c = 0; c < 4; c++) axis[c] = n[c] / l;
    }
    float len = 0;
    for (float v : axis) len += v * v;
    float lo = 0, hi = 0;
    if (len > 1e-9f) {
        lo = 1e30f, hi = -1e30f;
        for (int k = 0; k < 16; k++) {
            float t = 0;
            for (int c = 0; c < 4; c++) t += (px[k][c] - mean[c]) * axis[c];
            t /= len;
            lo = std::min(lo, t), hi = std::max(hi, t);
        }
    }
    float e[2][4];
    for (int c = 0; c < 4; c++) {
        e[0][c] = std::clamp(mean[c] + lo * axis[c], 0.0f, 255.0f);
        e[1][c] = std::clamp(mean[c] + hi * axis[c], 0.0f, 255.0f);
    }
    int q[2][4], p[2], idx[16];
    Quantize(e[0], q[0], p[0]), Quantize(e[1], q[1], p[1]);
    float err = Assign(px, q, p, idx);
    for (int it = 0; it < 2 && err > 0; it++) {  // the endpoints that fit these steps best
        float aa = 0, ab = 0, bb = 0, x[4] = {}, y[4] = {};
        for (int k = 0; k < 16; k++) {
            const float w = kW[idx[k]] / 64.0f, v = 1 - w;
            aa += v * v, ab += v * w, bb += w * w;
            for (int c = 0; c < 4; c++) x[c] += v * px[k][c], y[c] += w * px[k][c];
        }
        const float det = aa * bb - ab * ab;
        if (std::fabs(det) < 1e-4f) break;
        for (int c = 0; c < 4; c++) {
            e[0][c] = std::clamp((x[c] * bb - y[c] * ab) / det, 0.0f, 255.0f);
            e[1][c] = std::clamp((y[c] * aa - x[c] * ab) / det, 0.0f, 255.0f);
        }
        int q2[2][4], p2[2], i2[16];
        Quantize(e[0], q2[0], p2[0]), Quantize(e[1], q2[1], p2[1]);
        const float e2 = Assign(px, q2, p2, i2);
        if (e2 >= err) break;
        err = e2;
        std::memcpy(q, q2, sizeof q), std::memcpy(p, p2, sizeof p), std::memcpy(idx, i2, sizeof idx);
    }
    if (idx[0] > 7) {  // the first index has no top bit
        for (int c = 0; c < 4; c++) std::swap(q[0][c], q[1][c]);
        std::swap(p[0], p[1]);
        for (int& i : idx) i = 15 - i;
    }
    std::memset(out, 0, 16);
    Bits b{out};
    b.Put(1 << 6, 7);
    for (int c = 0; c < 4; c++) b.Put(uint32_t(q[0][c]), 7), b.Put(uint32_t(q[1][c]), 7);
    b.Put(uint32_t(p[0]), 1), b.Put(uint32_t(p[1]), 1);
    for (int k = 0; k < 16; k++) b.Put(uint32_t(idx[k]), k ? 4 : 3);
}

}  // namespace

// w x h RGBA into levels of BC7, one after another; returns the bytes written
extern "C" __declspec(dllexport) int64_t Pack(const uint8_t* rgba, int w, int h, int levels, uint8_t* out) {
    std::vector<uint8_t> cur(rgba, rgba + size_t(w) * h * 4), next;
    uint8_t* o = out;
    for (int l = 0; l < levels; l++) {
        for (int y = 0; y < h; y += 4)
            for (int x = 0; x < w; x += 4, o += 16) {
                float px[16][4];
                for (int k = 0; k < 16; k++) {
                    const uint8_t* s = &cur[(size_t(std::min(y + k / 4, h - 1)) * w + std::min(x + k % 4, w - 1)) * 4];
                    for (int c = 0; c < 4; c++) px[k][c] = s[c];
                }
                Block(px, o);
            }
        const int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
        next.resize(size_t(nw) * nh * 4);
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++)
                for (int c = 0; c < 4; c++) {
                    auto at = [&](int i, int j) { return int(cur[(size_t(std::min(j, h - 1)) * w + std::min(i, w - 1)) * 4 + c]); };
                    next[(size_t(y) * nw + x) * 4 + c] =
                        uint8_t((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1) + 2) / 4);
                }
        cur.swap(next);
        w = nw, h = nh;
    }
    return o - out;
}
