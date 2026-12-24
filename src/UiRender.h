// UiRender.h - tampilan BeatLockLink (portabel, tanpa Windows API).
// Semua koordinat dihitung dalam "unit" 0..1000 pada kotak persegi di tengah jendela, lalu
// diskalakan. Gambar lewat antarmuka Canvas kecil: di Windows diimplementasikan dengan GDI+,
// di tests/test_ui.cpp dengan SVG untuk pratinjau.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace pulse {
namespace ui {

typedef uint32_t Color;  // 0xRRGGBB

struct Pt { float x, y; };

inline Color mixColor(Color a, Color b, float t) {
    t = std::max(0.f, std::min(1.f, t));
    auto ch = [&](int sh) {
        float x = float((a >> sh) & 255) * (1.f - t) + float((b >> sh) & 255) * t;
        return uint32_t(x + 0.5f) & 255u;
    };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

class Canvas {
public:
    virtual ~Canvas() {}
    virtual void fillPoly(const Pt* p, int n, Color c) = 0;
    virtual void fillCircle(float cx, float cy, float r, Color c) = 0;
    // Teks dalam kotak (x, y, w, h), rata vertikal di tengah; px = tinggi huruf dalam piksel.
    // align: 0 = kiri, 1 = tengah, 2 = kanan.
    virtual void textAligned(const char* s, float x, float y, float w, float h, float px, Color c,
                             bool bold, int align) = 0;

    // Primitif tambahan ber-alpha, sudut membulat, garis, dan gradien (dengan fallback portabel).
    virtual void fillPolyAlpha(const Pt* p, int n, Color c, uint8_t alpha) {
        if (alpha >= 128) fillPoly(p, n, c);
    }
    virtual void fillCircleAlpha(float cx, float cy, float r, Color c, uint8_t alpha) {
        if (alpha >= 128) fillCircle(cx, cy, r, c);
    }
    virtual void fillRoundRect(float x, float y, float w, float h, float r, Color c, uint8_t alpha = 255) {
        if (w <= 0.f || h <= 0.f || alpha == 0) return;
        r = std::max(0.f, std::min(r, std::min(w, h) * 0.5f));
        if (r <= 0.25f) {
            Pt p[4] = { {x, y}, {x + w, y}, {x + w, y + h}, {x, y + h} };
            fillPolyAlpha(p, 4, c, alpha);
            return;
        }
        std::vector<Pt> p;
        p.reserve(24);
        const float PI = 3.14159265f;
        auto arc = [&](float cx, float cy, float a0) {
            for (int i = 0; i <= 5; ++i) {
                float a = a0 + float(i) * (PI * 0.5f) / 5.f;
                p.push_back(Pt{ cx + r * std::cos(a), cy + r * std::sin(a) });
            }
        };
        arc(x + w - r, y + r, -PI * 0.5f);
        arc(x + w - r, y + h - r, 0.f);
        arc(x + r, y + h - r, PI * 0.5f);
        arc(x + r, y + r, PI);
        fillPolyAlpha(p.data(), int(p.size()), c, alpha);
    }
    virtual void strokeRoundRect(float, float, float, float, float, float, Color, uint8_t = 255) {}
    virtual void fillLinearGrad(float x, float y, float w, float h, float r,
                                Color topC, uint8_t topA, Color botC, uint8_t botA) {
        uint8_t a = uint8_t((int(topA) + int(botA)) / 2);
        fillRoundRect(x, y, w, h, r, mixColor(topC, botC, 0.5f), a);
    }
    virtual void drawLine(float x0, float y0, float x1, float y1, float strokeW, Color c, uint8_t alpha = 255) {
        float dx = x1 - x0, dy = y1 - y0;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.001f) return;
        float nx = -dy / len * strokeW * 0.5f;
        float ny = dx / len * strokeW * 0.5f;
        Pt p[4] = { {x0 + nx, y0 + ny}, {x1 + nx, y1 + ny}, {x1 - nx, y1 - ny}, {x0 - nx, y0 - ny} };
        fillPolyAlpha(p, 4, c, alpha);
    }

    void text(const char* s, float x, float y, float w, float h, float px, Color c, bool bold) {
        textAligned(s, x, y, w, h, px, c, bold, 1);
    }
};

enum Hit { HitNone = -1, HitHalf = 0, HitTap = 1, HitDouble = 2, HitSettings = 3 };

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
    // Status tambahan (opsional; nilai default aman untuk tes lama)
    bool   linkEnabled = true;
    int    linkPeers = 0;
    bool   phaseSync = false;
    float  audioLevel = 0.f;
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

// Posisi tombol utama dan tombol Pengaturan dalam unit 0..1000.
constexpr float kBtnX0 = 104.f, kBtnX1 = 896.f, kBtnY0 = 720.f, kBtnY1 = 888.f;
constexpr float kSetX0 = 804.f, kSetX1 = 890.f, kSetY0 = 112.f, kSetY1 = 192.f;

inline int hitTest(const Layout& l, float px, float py) {
    float u = (px - l.ox) * 1000.f / l.s;
    float v = (py - l.oy) * 1000.f / l.s;
    if (u >= kSetX0 && u <= kSetX1 && v >= kSetY0 && v <= kSetY1) return HitSettings;
    if (v < kBtnY0 || v > kBtnY1 || u < kBtnX0 || u > kBtnX1) return HitNone;
    int i = int((u - kBtnX0) / ((kBtnX1 - kBtnX0) / 3.f));
    return std::max(0, std::min(2, i));
}

namespace detail {

struct T {
    Canvas& c;
    Layout L;
    void poly(const Pt* u, int n, Color col, uint8_t alpha = 255) {
        Pt p[8];
        for (int i = 0; i < n && i < 8; ++i) p[i] = Pt{ L.X(u[i].x), L.Y(u[i].y) };
        if (alpha == 255) c.fillPoly(p, n, col);
        else c.fillPolyAlpha(p, n, col, alpha);
    }
    void rect(float x, float y, float w, float h, Color col, uint8_t alpha = 255) {
        Pt u[4] = { {x, y}, {x + w, y}, {x + w, y + h}, {x, y + h} };
        poly(u, 4, col, alpha);
    }
    void rrect(float x, float y, float w, float h, float r, Color col, uint8_t alpha = 255) {
        c.fillRoundRect(L.X(x), L.Y(y), L.L(w), L.L(h), L.L(r), col, alpha);
    }
    void srect(float x, float y, float w, float h, float r, float sw, Color col, uint8_t alpha = 255) {
        c.strokeRoundRect(L.X(x), L.Y(y), L.L(w), L.L(h), L.L(r), std::max(1.f, L.L(sw)), col, alpha);
    }
    void grad(float x, float y, float w, float h, float r, Color topC, uint8_t topA, Color botC, uint8_t botA) {
        c.fillLinearGrad(L.X(x), L.Y(y), L.L(w), L.L(h), L.L(r), topC, topA, botC, botA);
    }
    void circle(float cx, float cy, float r, Color col, uint8_t alpha = 255) {
        if (alpha == 255) c.fillCircle(L.X(cx), L.Y(cy), L.L(r), col);
        else c.fillCircleAlpha(L.X(cx), L.Y(cy), L.L(r), col, alpha);
    }
    void line(float x0, float y0, float x1, float y1, float sw, Color col, uint8_t alpha = 255) {
        c.drawLine(L.X(x0), L.Y(y0), L.X(x1), L.Y(y1), std::max(1.f, L.L(sw)), col, alpha);
    }
};

// Bit: a=1 b=2 c=4 d=8 e=16 f=32 g=64
inline int digitMask(int d) {
    static const int M[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
    return (d >= 0 && d <= 9) ? M[d] : 0;
}

// Satu digit tujuh segmen ramping dengan ujung runcing dan glow halus saat menyala.
inline void sevenSeg(T& t, float x, float y, float w, float h, float th, float skew,
                     int mask, Color on, Color off, Color glowCol, bool useGlow) {
    const float g = th * 0.14f;
    const float yRef = y + h;
    auto sk = [&](float px, float py) { return Pt{ px + (yRef - py) * skew, py }; };

    const float yTop = y + th * 0.5f, yMid = y + h * 0.5f, yBot = y + h - th * 0.5f;
    const float xL = x + th * 0.5f, xR = x + w - th * 0.5f;

    auto drawH = [&](float yc, int bit, float pad, Color col, uint8_t alpha) {
        float x0 = xL + g - pad, x1 = xR - g + pad, q = th * 0.5f + pad;
        Pt p[6] = { sk(x0, yc), sk(x0 + q, yc - q), sk(x1 - q, yc - q),
                    sk(x1, yc), sk(x1 - q, yc + q), sk(x0 + q, yc + q) };
        t.poly(p, 6, col, alpha);
    };
    auto drawV = [&](float xc, float y0, float y1, int bit, float pad, Color col, uint8_t alpha) {
        (void)bit;
        float q = th * 0.5f + pad;
        float ya = y0 - pad, yb = y1 + pad;
        Pt p[6] = { sk(xc, ya), sk(xc + q, ya + q), sk(xc + q, yb - q),
                    sk(xc, yb), sk(xc - q, yb - q), sk(xc - q, ya + q) };
        t.poly(p, 6, col, alpha);
    };

    // Layer 1: soft LED phosphor glow di belakang segmen aktif
    if (useGlow && mask != 0) {
        auto gh = [&](float yc, int bit) {
            if (mask & bit) drawH(yc, bit, th * 0.42f, glowCol, 34);
        };
        auto gv = [&](float xc, float y0, float y1, int bit) {
            if (mask & bit) drawV(xc, y0, y1, bit, th * 0.42f, glowCol, 34);
        };
        gh(yTop, 1);
        gv(xR, yTop + g, yMid - g, 2);
        gv(xR, yMid + g, yBot - g, 4);
        gh(yBot, 8);
        gv(xL, yMid + g, yBot - g, 16);
        gv(xL, yTop + g, yMid - g, 32);
        gh(yMid, 64);
    }

    // Layer 2: segmen utama (menyala / redup)
    auto hseg = [&](float yc, int bit) {
        drawH(yc, bit, 0.f, (mask & bit) ? on : off, 255);
    };
    auto vseg = [&](float xc, float y0, float y1, int bit) {
        drawV(xc, y0, y1, bit, 0.f, (mask & bit) ? on : off, 255);
    };

    hseg(yTop, 1);                          // a
    vseg(xR, yTop + g, yMid - g, 2);        // b
    vseg(xR, yMid + g, yBot - g, 4);        // c
    hseg(yBot, 8);                          // d
    vseg(xL, yMid + g, yBot - g, 16);       // e
    vseg(xL, yTop + g, yMid - g, 32);       // f
    hseg(yMid, 64);                         // g
}

// Empat bilah LED tepian (atas, kanan, bawah, kiri) menyala bergantian mengikuti bar.
inline void drawEdgeBars(T& t, const Model& m) {
    struct Bar { float x, y, w, h; };
    const Bar bars[4] = {
        { 120.f,  23.f, 760.f,  20.f },  // atas  (beat 1)
        { 957.f, 120.f,  20.f, 760.f },  // kanan (beat 2)
        { 120.f, 957.f, 760.f,  20.f },  // bawah (beat 3)
        {  23.f, 120.f,  20.f, 760.f },  // kiri  (beat 4)
    };
    const int beats = std::max(2, std::min(8, m.beats));
    const float ph = float(std::max(0.0, std::min(1.0, m.beatPhase)));
    int active = -1;
    if (m.locked && m.edgeOn) {
        float prog = (float(m.beatInBar) + ph) / float(beats);
        active = std::max(0, std::min(3, int(prog * 4.f)));
    }
    const float env = std::exp(-3.6f * ph);
    const bool down = m.locked && m.beatInBar == 0;

    for (int i = 0; i < 4; ++i) {
        const Bar& b = bars[i];
        const float rad = 10.f;
        // Kanal LED gelap
        t.rrect(b.x - 3.f, b.y - 3.f, b.w + 6.f, b.h + 6.f, rad + 3.f, 0x07090C);
        if (!m.edgeOn) {
            t.rrect(b.x, b.y, b.w, b.h, rad, 0x161A22);
            t.srect(b.x, b.y, b.w, b.h, rad, 3.f, 0x222834, 150);
            continue;
        }
        if (i == active) {
            // Bloom glow bertingkat (aman dari tepi kanvas 0..1000)
            float g2 = 12.f + 7.f * env;
            float g1 = 6.f + 4.f * env;
            uint8_t a2 = uint8_t(28.f + 44.f * env);
            uint8_t a1 = uint8_t(65.f + 75.f * env);
            t.rrect(b.x - g2, b.y - g2, b.w + g2 * 2.f, b.h + g2 * 2.f, rad + g2, m.edgeColor, a2);
            t.rrect(b.x - g1, b.y - g1, b.w + g1 * 2.f, b.h + g1 * 2.f, rad + g1, m.edgeColor, a1);
            // Bilah inti
            float k = 0.55f + 0.45f * env;
            Color core = mixColor(mixColor(0x1B2029, m.edgeColor, k), 0xFFFFFF, down ? 0.45f * env : 0.14f * env);
            t.rrect(b.x, b.y, b.w, b.h, rad, core);
            // Kilau tipis di tengah bilah aktif
            if (b.w > b.h) t.rrect(b.x + 18.f, b.y + 5.f, b.w - 36.f, 5.f, 2.5f, 0xFFFFFF, uint8_t(60.f + 130.f * env));
            else           t.rrect(b.x + 5.f, b.y + 18.f, 5.f, b.h - 36.f, 2.5f, 0xFFFFFF, uint8_t(60.f + 130.f * env));
        } else {
            Color idle = mixColor(0x191D26, m.edgeColor, 0.14f);
            t.rrect(b.x, b.y, b.w, b.h, rad, idle);
            t.srect(b.x, b.y, b.w, b.h, rad, 2.5f, mixColor(0x252B37, m.edgeColor, 0.20f), 170);
        }
    }
}

// Ikon gir minimalis (tombol Pengaturan) di pojok kanan atas layar.
inline void drawGearIcon(T& t, float cx, float cy, float r, Color col) {
    const float PI = 3.14159265f;
    for (int i = 0; i < 6; ++i) {
        float a = float(i) * (PI / 3.f);
        t.line(cx - std::cos(a) * r, cy - std::sin(a) * r,
               cx + std::cos(a) * r, cy + std::sin(a) * r, 7.f, col, 240);
    }
    t.circle(cx, cy, r * 0.68f, col);
    t.circle(cx, cy, r * 0.34f, 0x0C0F14);
}

}  // namespace detail

inline void draw(Canvas& cv, const Model& m, float w, float h) {
    using namespace detail;
    T t{ cv, layoutFor(w, h) };
    const Color accent = m.edgeColor;

    // ---- 1. Housing luar & 4 bilah LED tepian ----
    t.rect(0, 0, 1000, 1000, 0x0B0D11);
    drawEdgeBars(t, m);

    // ---- 2. Sasis utama (card obsidian dengan gradien halus) ----
    t.grad(68, 68, 864, 864, 44, 0x181C24, 255, 0x11141B, 255);
    t.srect(68, 68, 864, 864, 44, 4.f, 0x29303E, 220);
    // Garis kilau tipis di tepi atas sasis
    t.line(120, 72, 880, 72, 3.f, 0xFFFFFF, 26);

    // ---- 3. Modul layar OLED BPM ----
    t.grad(104, 104, 792, 436, 30, 0x080A0E, 255, 0x0E1118, 255);
    t.srect(104, 104, 792, 436, 30, 3.5f, 0x242A36, 220);

    // Header status di bagian atas layar
    {
        // Pill status kiri: TAP / LOCKED / WAIT
        const char* stTxt = m.tapOn ? "TAP" : (m.locked ? "LOCK" : "WAIT");
        Color stCol = m.tapOn ? accent : (m.locked ? 0x34D399 : 0x64748B);
        t.rrect(130, 126, 174, 48, 24, mixColor(0x131720, stCol, 0.16f));
        t.srect(130, 126, 174, 48, 24, 3.f, stCol, m.locked || m.tapOn ? 140 : 70);
        if (m.locked || m.tapOn) t.circle(158, 150, 14, stCol, 55);
        t.circle(158, 150, 8.5f, stCol);
        cv.textAligned(stTxt, t.L.X(178), t.L.Y(126), t.L.L(116), t.L.L(48),
                       std::max(8.5f, t.L.L(26.f)), m.locked || m.tapOn ? 0xF1F5F9 : 0x94A3B8, true, 0);

        // Badge PHASE bila aktif
        if (m.phaseSync) {
            t.rrect(316, 126, 154, 48, 24, mixColor(0x131720, accent, 0.14f));
            t.srect(316, 126, 154, 48, 24, 2.5f, accent, 110);
            cv.textAligned("PHASE", t.L.X(316), t.L.Y(126), t.L.L(154), t.L.L(48),
                           std::max(8.f, t.L.L(23.f)), mixColor(0xE2E8F0, accent, 0.55f), true, 1);
        }

        // Info Link di sisi kanan sebelum tombol Pengaturan
        char linkBuf[32];
        if (!m.linkEnabled) std::snprintf(linkBuf, sizeof linkBuf, "LINK OFF");
        else if (m.linkPeers > 0) std::snprintf(linkBuf, sizeof linkBuf, "LINK %d", m.linkPeers);
        else std::snprintf(linkBuf, sizeof linkBuf, "LINK");
        Color linkCol = !m.linkEnabled ? 0x4E5768 : (m.linkPeers > 0 ? accent : 0x7D8799);
        cv.textAligned(linkBuf, t.L.X(570), t.L.Y(126), t.L.L(222), t.L.L(48),
                       std::max(8.5f, t.L.L(25.f)), linkCol, m.linkPeers > 0, 2);

        // Tombol ikon Pengaturan (pojok kanan atas)
        bool setHov = (m.hover == HitSettings);
        bool setPrs = (m.pressed == HitSettings);
        Color setBg = setPrs ? 0x262D3B : (setHov ? 0x1D232E : 0x131720);
        t.rrect(814, 124, 56, 52, 16, setBg);
        t.srect(814, 124, 56, 52, 16, 3.f, setHov ? accent : 0x29303E, setHov ? 180 : 140);
        drawGearIcon(t, 842.f, 150.f, 15.f, setHov ? 0xF8FAFC : 0x8B95A7);

        // Garis pemisah header
        t.line(130, 192, 870, 192, 2.5f, 0x1D222D, 220);
    }

    // ---- Angka BPM tujuh segmen presisi ----
    const Color kGhost = 0x161B24, kLit = 0xF8FAFC, kDim = 0x4E5869;
    double bpm = std::max(0.0, std::min(999.9, m.bpm));
    int v = int(std::floor(bpm * 10.0 + 0.5));
    const float yBase = 458.f;
    const float bigW = 122.f, bigH = 224.f, bigT = 24.f, pitch = 148.f, skew = 0.085f;
    const float smW = 78.f, smH = 140.f, smT = 16.f;
    const float x0 = 214.f;

    for (int i = 0; i < 3; ++i) {
        int d = (i == 0) ? (v / 1000) % 10 : (i == 1 ? (v / 100) % 10 : (v / 10) % 10);
        int mask;
        Color on = kLit;
        if (!m.locked) { mask = 0x40; on = kDim; }
        else if (i == 0 && d == 0) mask = 0;
        else mask = digitMask(d);
        sevenSeg(t, x0 + i * pitch, yBase - bigH, bigW, bigH, bigT, skew, mask, on, kGhost, accent, m.locked);
    }

    // Titik desimal LED bulat dengan glow halus
    float xDot = x0 + 3 * pitch - 14.f;
    {
        Color dc = m.locked ? kLit : kDim;
        if (m.locked) t.circle(xDot + 14.f, yBase - 14.f, 20.f, accent, 42);
        t.circle(xDot + 14.f, yBase - 14.f, 12.f, dc);
    }

    // Label kecil "BPM" rapi tepat di atas digit desimal
    float xSm = xDot + 44.f;
    cv.textAligned("BPM", t.L.X(xSm - 2.f), t.L.Y(236.f), t.L.L(smW + 22.f), t.L.L(44.f),
                   std::max(8.5f, t.L.L(27.f)), 0x64748B, true, 0);

    // Digit pecahan (.x)
    {
        int mask = m.locked ? digitMask(v % 10) : 0x40;
        Color on = m.locked ? mixColor(kLit, accent, 0.20f) : kDim;
        sevenSeg(t, xSm, yBase - smH, smW, smH, smT, skew, mask, on, kGhost, accent, m.locked);
    }

    // ---- Bilah progres fase beat di bagian bawah layar ----
    {
        const float px0 = 136.f, py0 = 498.f, pw = 728.f, phBar = 14.f;
        t.rrect(px0, py0, pw, phBar, 7.f, 0x161B24);
        if (m.locked) {
            float ph = float(std::max(0.0, std::min(1.0, m.beatPhase)));
            float fillW = std::max(14.f, pw * ph);
            t.rrect(px0, py0 - 3.f, fillW, phBar + 6.f, 9.f, accent, 55);
            t.rrect(px0, py0, fillW, phBar, 7.f, mixColor(accent, 0xFFFFFF, 0.25f * (1.f - ph)));
        }
    }

    // ---- 4. Panel indikator beat (recessed studio strip) ----
    t.rrect(104, 564, 792, 132, 26, 0x0E1117);
    t.srect(104, 564, 792, 132, 26, 3.f, 0x222834, 210);
    {
        int n = std::max(2, std::min(8, m.beats));
        float sp = std::min(128.f, 640.f / float(n));
        float xs = 500.f - sp * float(n - 1) * 0.5f;
        float env = float(std::exp(-4.5 * std::max(0.0, std::min(1.0, m.beatPhase))));
        float cy = 630.f;
        for (int i = 0; i < n; ++i) {
            float cx = xs + sp * float(i);
            bool isDown = (i == 0);
            bool isActive = m.locked && (i == m.beatInBar);
            if (isActive) {
                float baseR = isDown ? 24.f : 20.f;
                float r = baseR + 6.f * env;
                Color cCore = isDown ? mixColor(accent, 0xFFFFFF, 0.55f + 0.45f * env)
                                     : mixColor(accent, 0xFFFFFF, 0.20f + 0.45f * env);
                // Glow halo radial bertingkat
                t.circle(cx, cy, r * 2.3f, accent, uint8_t(28.f + 36.f * env));
                t.circle(cx, cy, r * 1.55f, accent, uint8_t(65.f + 75.f * env));
                t.circle(cx, cy, r, cCore);
            } else {
                float r = isDown ? 14.f : 11.f;
                // Rim redup + inti gelap
                Color rim = isDown ? mixColor(0x2A3140, accent, 0.35f) : 0x2A3140;
                t.circle(cx, cy, r + 4.f, rim);
                t.circle(cx, cy, r, isDown ? mixColor(0x161B24, accent, 0.14f) : 0x161B24);
            }
        }
    }

    // ---- 5. Tombol taktil: HALF / TAP / DOUBLE ----
    {
        const char* labels[3] = { "HALF", "TAP", "DOUBLE" };
        const float gap = 18.f;
        const float bw = (kBtnX1 - kBtnX0 - gap * 2.f) / 3.f;
        const float bh = kBtnY1 - kBtnY0;
        for (int i = 0; i < 3; ++i) {
            bool isTap = (i == HitTap);
            bool on = (i == HitHalf && m.halfOn) || (i == HitDouble && m.doubleOn) || (isTap && m.tapOn);
            bool hov = (m.hover == i);
            bool prs = (m.pressed == i);

            float x = kBtnX0 + (bw + gap) * float(i);
            float y = kBtnY0 + (prs ? 5.f : 0.f);
            float hBtn = bh - (prs ? 5.f : 0.f);

            // Bayangan bawah keycap
            if (!prs) t.rrect(x, y + 6.f, bw, hBtn, 24.f, 0x05070A, 180);

            Color topC = isTap ? 0x262C38 : 0x1E232D;
            Color botC = isTap ? 0x1B2029 : 0x151921;
            Color brdC = isTap ? 0x3B4456 : 0x2E3544;

            if (on) {
                topC = mixColor(topC, accent, 0.24f);
                botC = mixColor(botC, accent, 0.14f);
                brdC = mixColor(0x3B4456, accent, 0.72f);
            }
            if (hov && !prs) {
                topC = mixColor(topC, 0xFFFFFF, 0.08f);
                botC = mixColor(botC, 0xFFFFFF, 0.05f);
                brdC = mixColor(brdC, 0xFFFFFF, 0.18f);
            }
            if (prs) {
                topC = mixColor(botC, 0x000000, 0.18f);
                botC = mixColor(botC, 0x000000, 0.10f);
            }
            if (isTap && m.tapFlash > 0.01f) {
                topC = mixColor(topC, accent, m.tapFlash * 0.70f);
                botC = mixColor(botC, accent, m.tapFlash * 0.45f);
                brdC = mixColor(brdC, 0xFFFFFF, m.tapFlash * 0.60f);
            }

            // Badan keycap + border
            t.grad(x, y, bw, hBtn, 24.f, topC, 255, botC, 255);
            t.srect(x, y, bw, hBtn, 24.f, 3.5f, brdC, 235);
            // Kilau halus tepi atas keycap
            if (!prs) t.line(x + 26.f, y + 5.f, x + bw - 26.f, y + 5.f, 2.5f, 0xFFFFFF, on ? 55 : 28);

            // Indikator LED kecil di atas tombol saat aktif (HALF / DOUBLE / TAP manual)
            if (on || (isTap && m.tapFlash > 0.05f)) {
                float indW = 58.f;
                float indX = x + (bw - indW) * 0.5f;
                t.rrect(indX - 6.f, y + 18.f, indW + 12.f, 16.f, 8.f, accent, 65);
                t.rrect(indX, y + 21.f, indW, 10.f, 5.f, mixColor(accent, 0xFFFFFF, 0.35f));
            }

            Color tc = isTap ? 0xF8FAFC : (on ? 0xFFFFFF : (hov ? 0xDCE3EE : 0x9AA5B8));
            float textY = (on || (isTap && m.tapFlash > 0.05f)) ? y + 10.f : y;
            cv.text(labels[i], t.L.X(x), t.L.Y(textY), t.L.L(bw), t.L.L(hBtn),
                    std::max(10.5f, t.L.L(42.f)), tc, isTap || on);
        }
    }
}

}  // namespace ui
}  // namespace pulse
