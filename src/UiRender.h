// UiRender.h - tampilan BeatLockLink (portabel, tanpa Windows API).
// Semua koordinat dihitung dalam "unit" 0..1000 pada kotak persegi di tengah jendela, lalu
// diskalakan. Gambar lewat antarmuka Canvas kecil: di Windows diimplementasikan dengan GDI+,
// di tests/test_ui.cpp dengan SVG untuk pratinjau.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pulse {
namespace ui {

typedef uint32_t Color;  // 0xRRGGBB

struct Pt { float x, y; };

class Canvas {
public:
    virtual ~Canvas() {}
    virtual void fillPoly(const Pt* p, int n, Color c) = 0;
    virtual void fillCircle(float cx, float cy, float r, Color c) = 0;
    // Teks dalam kotak (x, y, w, h), rata vertikal di tengah; px = tinggi huruf dalam piksel.
    // align: 0 = kiri, 1 = tengah, 2 = kanan.
    virtual void textAligned(const char* s, float x, float y, float w, float h, float px, Color c,
                             bool bold, int align) = 0;
    void text(const char* s, float x, float y, float w, float h, float px, Color c, bool bold) {
        textAligned(s, x, y, w, h, px, c, bold, 1);
    }
};

enum Hit { HitNone = -1, HitHalf = 0, HitTap = 1, HitDouble = 2 };

struct Model {
    bool   locked = false;
    double bpm = 0.0;
    int    beats = 4;
    int    beatInBar = 0;
    double beatPhase = 0.0;
    bool   halfOn = false, doubleOn = false, tapOn = false;
    int    hover = HitNone, pressed = HitNone;
    float  tapFlash = 0.f;  // 1 saat baru di-tap, turun ke 0
    bool   edgeOn = true;   // tepian berwarna yang berlari mengikuti beat
    Color  edgeColor = 0x19D3F3;
};

struct Layout {
    float ox, oy, s;
    float X(float u) const { return ox + u * s / 1000.f; }
    float Y(float u) const { return oy + u * s / 1000.f; }
    float L(float u) const { return u * s / 1000.f; }
};

inline Layout layoutFor(float w, float h) {
    float s = std::max(1.f, std::min(w, h));
    Layout l = { (w - s) * 0.5f, (h - s) * 0.5f, s };
    return l;
}

// Posisi tombol dalam unit.
constexpr float kBtnX0 = 160.f, kBtnX1 = 840.f, kBtnY0 = 714.f, kBtnY1 = 840.f;

inline int hitTest(const Layout& l, float px, float py) {
    float u = (px - l.ox) * 1000.f / l.s;
    float v = (py - l.oy) * 1000.f / l.s;
    if (v < kBtnY0 || v > kBtnY1 || u < kBtnX0 || u > kBtnX1) return HitNone;
    int i = int((u - kBtnX0) / ((kBtnX1 - kBtnX0) / 3.f));
    return std::max(0, std::min(2, i));
}

inline Color mixColor(Color a, Color b, float t) {
    t = std::max(0.f, std::min(1.f, t));
    auto ch = [&](int sh) {
        float x = float((a >> sh) & 255) * (1.f - t) + float((b >> sh) & 255) * t;
        return uint32_t(x + 0.5f) & 255u;
    };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

namespace detail {

struct T {
    Canvas& c;
    Layout L;
    void poly(const Pt* u, int n, Color col) {
        Pt p[8];
        for (int i = 0; i < n && i < 8; ++i) p[i] = Pt{ L.X(u[i].x), L.Y(u[i].y) };
        c.fillPoly(p, n, col);
    }
    void rect(float x, float y, float w, float h, Color col) {
        Pt u[4] = { {x, y}, {x + w, y}, {x + w, y + h}, {x, y + h} };
        poly(u, 4, col);
    }
};

// Bit: a=1 b=2 c=4 d=8 e=16 f=32 g=64
inline int digitMask(int d) {
    static const int M[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
    return (d >= 0 && d <= 9) ? M[d] : 0;
}

// Satu digit tujuh segmen miring. (x, y, w, h) kotak digit, th tebal segmen.
inline void sevenSeg(T& t, float x, float y, float w, float h, float th, float skew,
                     int mask, Color on, Color off) {
    const float g = th * 0.10f;
    const float yRef = y + h;
    auto sk = [&](float px, float py) { return Pt{ px + (yRef - py) * skew, py }; };

    const float yTop = y + th * 0.5f, yMid = y + h * 0.5f, yBot = y + h - th * 0.5f;
    const float xL = x + th * 0.5f, xR = x + w - th * 0.5f;

    // Segmen berbentuk segi enam dengan ujung runcing yang bertemu di sudut.
    auto hseg = [&](float yc, int bit) {
        float x0 = xL + g, x1 = xR - g, q = th * 0.5f;
        Pt p[6] = { sk(x0, yc), sk(x0 + q, yc - q), sk(x1 - q, yc - q),
                    sk(x1, yc), sk(x1 - q, yc + q), sk(x0 + q, yc + q) };
        t.poly(p, 6, (mask & bit) ? on : off);
    };
    auto vseg = [&](float xc, float y0, float y1, int bit) {
        float q = th * 0.5f;
        Pt p[6] = { sk(xc, y0), sk(xc + q, y0 + q), sk(xc + q, y1 - q),
                    sk(xc, y1), sk(xc - q, y1 - q), sk(xc - q, y0 + q) };
        t.poly(p, 6, (mask & bit) ? on : off);
    };

    hseg(yTop, 1);                          // a
    vseg(xR, yTop + g, yMid - g, 2);        // b
    vseg(xR, yMid + g, yBot - g, 4);        // c
    hseg(yBot, 8);                          // d
    vseg(xL, yMid + g, yBot - g, 16);       // e
    vseg(xL, yTop + g, yMid - g, 32);       // f
    hseg(yMid, 64);                         // g
}

// Empat blok bingkai miring (atas, kanan, bawah, kiri) menyala bergantian, satu blok penuh
// pada satu waktu. Dengan 4 beat per bar: beat 1 = atas, 2 = kanan, 3 = bawah, 4 = kiri.
// Untuk jumlah beat lain, bar dibagi rata ke empat blok. Tiap beat blok aktif berkedip lalu
// meredup; downbeat berkedip paling terang.
inline void drawEdge(T& t, const Model& m) {
    struct Face { Pt p[4]; Color gray; };
    const Face faces[4] = {
        { { {0, 0}, {1000, 0}, {840, 160}, {160, 160} },       0x232323 },  // atas
        { { {1000, 0}, {1000, 1000}, {840, 840}, {840, 160} }, 0x383838 },  // kanan
        { { {1000, 1000}, {0, 1000}, {160, 840}, {840, 840} }, 0x2B2B2B },  // bawah
        { { {0, 1000}, {0, 0}, {160, 160}, {160, 840} },       0x2E2E2E },  // kiri
    };
    const int beats = std::max(2, std::min(8, m.beats));
    const float ph = float(std::max(0.0, std::min(1.0, m.beatPhase)));
    int active = -1;
    if (m.locked) {
        float prog = (float(m.beatInBar) + ph) / float(beats);  // 0..1 di dalam bar
        active = std::max(0, std::min(3, int(prog * 4.f)));
    }
    const float env = std::exp(-4.f * ph);
    const bool down = m.locked && m.beatInBar == 0;

    for (int i = 0; i < 4; ++i) {
        Color c;
        if (i == active) {
            float k = 0.40f + 0.60f * env;          // menyala saat beat, lalu meredup
            c = mixColor(mixColor(faces[i].gray, m.edgeColor, k), 0xFFFFFF, down ? 0.30f * env : 0.f);
        } else {
            c = mixColor(faces[i].gray, m.edgeColor, 0.10f);
        }
        t.poly(faces[i].p, 4, c);
    }
}

}  // namespace detail

inline void draw(Canvas& cv, const Model& m, float w, float h) {
    using namespace detail;
    T t{ cv, layoutFor(w, h) };

    // ---- bingkai miring (bevel) ----
    t.rect(0, 0, 1000, 1000, 0x2A2A2A);
    { Pt p[4] = { {0, 0}, {1000, 0}, {840, 160}, {160, 160} };    t.poly(p, 4, 0x232323); }
    { Pt p[4] = { {0, 0}, {160, 160}, {160, 840}, {0, 1000} };    t.poly(p, 4, 0x2E2E2E); }
    { Pt p[4] = { {1000, 0}, {1000, 1000}, {840, 840}, {840, 160} }; t.poly(p, 4, 0x383838); }
    { Pt p[4] = { {0, 1000}, {1000, 1000}, {840, 840}, {160, 840} }; t.poly(p, 4, 0x2B2B2B); }

    if (m.edgeOn) detail::drawEdge(t, m);

    // ---- layar ----
    const Color kScreen = 0x1C1C1C, kGhost = 0x262626, kLit = 0xF4F4F4;
    t.rect(160, 160, 680, 332, kScreen);

    double bpm = std::max(0.0, std::min(999.9, m.bpm));
    int v = int(std::floor(bpm * 10.0 + 0.5));
    const float yBase = 470.f;
    const float bigW = 112.f, bigH = 215.f, bigT = 36.f, pitch = 140.f, skew = 0.10f;
    const float smW = 70.f, smH = 135.f, smT = 22.f, dotW = 46.f;
    float totalW = 3 * pitch + dotW + smW;
    float x0 = 500.f - totalW * 0.5f + 20.f;

    for (int i = 0; i < 3; ++i) {
        int d = (i == 0) ? (v / 1000) % 10 : (i == 1 ? (v / 100) % 10 : (v / 10) % 10);
        int mask;
        Color on = kLit;
        if (!m.locked) { mask = 0x40; on = 0x6A6A6A; }
        else if (i == 0 && d == 0) mask = 0;  // sembunyikan nol di depan
        else mask = digitMask(d);
        sevenSeg(t, x0 + i * pitch, yBase - bigH, bigW, bigH, bigT, skew, mask, on, kGhost);
    }
    float xDot = x0 + 3 * pitch - 8.f;
    {
        float s = bigT * 0.9f;
        Color c = m.locked ? kLit : 0x6A6A6A;
        t.rect(xDot + 6, yBase - s, s, s, c);
    }
    {
        int mask = m.locked ? digitMask(v % 10) : 0x40;
        Color on = m.locked ? kLit : 0x6A6A6A;
        sevenSeg(t, xDot + dotW, yBase - smH, smW, smH, smT, skew, mask, on, kGhost);
    }

    // ---- panel titik beat ----
    t.rect(160, 506, 680, 194, 0x4A4A4A);
    t.rect(160, 506, 680, 8, 0x5E5E5E);
    {
        int n = std::max(2, std::min(8, m.beats));
        float sp = std::min(96.f, 560.f / float(n));
        float xs = 500.f - sp * float(n - 1) * 0.5f;
        float env = float(std::exp(-5.0 * std::max(0.0, std::min(1.0, m.beatPhase))));
        for (int i = 0; i < n; ++i) {
            float cx = xs + sp * float(i), cy = 612.f;
            if (m.locked && i == m.beatInBar) {
                float r = 15.f + 5.f * env;
                cv.fillCircle(t.L.X(cx), t.L.Y(cy), t.L.L(r), mixColor(0xD0D0D0, 0xFFFFFF, env));
            } else {
                float r = (i == 0) ? 7.5f : 6.f;
                cv.fillCircle(t.L.X(cx), t.L.Y(cy), t.L.L(r), 0xB4B4B4);
            }
        }
    }

    // ---- tombol ----
    {
        const char* labels[3] = { "HALF", "TAP", "DOUBLE" };
        float bw = (kBtnX1 - kBtnX0) / 3.f;
        for (int i = 0; i < 3; ++i) {
            bool on = (i == HitHalf && m.halfOn) || (i == HitDouble && m.doubleOn) || (i == HitTap && m.tapOn);
            Color base = on ? 0x585858 : 0x4F4F4F;
            if (m.hover == i) base = mixColor(base, 0xFFFFFF, 0.08f);
            if (m.pressed == i) base = mixColor(base, 0x000000, 0.22f);
            if (i == HitTap) base = mixColor(base, 0x8A8A8A, m.tapFlash * 0.6f);
            float x = kBtnX0 + bw * float(i);
            t.rect(x, kBtnY0, bw, kBtnY1 - kBtnY0, base);
            t.rect(x, kBtnY0, bw, 5, mixColor(base, 0xFFFFFF, 0.12f));
            if (i > 0) t.rect(x - 1.5f, kBtnY0, 3.f, kBtnY1 - kBtnY0, 0x383838);
            Color tc = (i == HitTap) ? 0xF2F2F2 : (on ? 0xFFFFFF : 0x9E9E9E);
            cv.text(labels[i], t.L.X(x), t.L.Y(kBtnY0), t.L.L(bw), t.L.L(kBtnY1 - kBtnY0),
                    std::max(10.f, t.L.L(38.f)), tc, i == HitTap);  // tetap terbaca di jendela mini
        }
    }
}

}  // namespace ui
}  // namespace pulse
