// SettingsUi.h - jendela pengaturan BeatLockLink (portabel, tanpa Windows API).
// Menu samping (Audio, Link, Tampilan), dropdown sumber audio, meter level, slider, toggle,
// stepper, dan pilihan warna. Semua koordinat logis 720 x 460; host menskalakan lewat ScaledCanvas.
// Event mouse masuk lewat mouseDown/mouseMove/mouseUp/wheel dan mengembalikan true bila
// pengaturan berubah.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "Settings.h"
#include "UiRender.h"

namespace pulse {
namespace sui {

using ui::Canvas;
using ui::Color;
using ui::mixColor;
using ui::Pt;

constexpr float kW = 720.f, kH = 460.f;

struct DeviceItem {
    int         kind = 0;  // 0 = audio sistem (loopback), 1 = input
    std::string id;        // kosong = default
    std::string label;
};

struct Live {
    float  level = 0.f;  // 0..1, untuk meter
    size_t peers = 0;
    double linkTempo = 0.0;
};

struct Rect {
    float x, y, w, h;
    bool has(float px, float py) const { return px >= x && px <= x + w && py >= y && py <= y + h; }
};

// Kanvas yang menskalakan koordinat logis ke piksel.
class ScaledCanvas : public Canvas {
public:
    ScaledCanvas(Canvas& c, float scale) : c_(c), s_(scale) {}
    void fillPoly(const Pt* p, int n, Color col) override {
        std::vector<Pt> v(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) v[static_cast<size_t>(i)] = Pt{ p[i].x * s_, p[i].y * s_ };
        c_.fillPoly(v.data(), n, col);
    }
    void fillCircle(float cx, float cy, float r, Color col) override { c_.fillCircle(cx * s_, cy * s_, r * s_, col); }
    void textAligned(const char* t, float x, float y, float w, float h, float px, Color col, bool bold,
                     int align) override {
        c_.textAligned(t, x * s_, y * s_, w * s_, h * s_, px * s_, col, bold, align);
    }

private:
    Canvas& c_;
    float s_;
};

enum Page { PageAudio = 0, PageLink, PageDisplay, PageCount };
enum Wid { W_SOURCE, W_METER, W_GAIN, W_LINK_EN, W_PEERS, W_TEMPO, W_PHASE, W_OFFSET, W_QUANTUM,
           W_BEATS, W_EDGE_ON, W_COLOR, W_TOPMOST };
enum Kind { K_DROPDOWN, K_METER, K_SLIDER, K_TOGGLE, K_STEPPER, K_SWATCH, K_INFO };

struct Widget {
    Wid         id;
    Kind        kind;
    Rect        r;
    const char* label;
};

constexpr int kNumColors = 6;
constexpr Color kSwatch[kNumColors] = { 0x19D3F3, 0xFF3DCB, 0x3DFF7A, 0xFF9A1F, 0xFF3B3B, 0xFFFFFF };
constexpr float kSideW = 190.f;
constexpr float kRowH = 30.f;
constexpr int kMaxRows = 7;

class SettingsUi {
public:
    explicit SettingsUi(Settings* s) : s_(s) {}

    std::vector<DeviceItem> devices;
    Live live;
    int  page = PageAudio;

    // ---------------------------------------------------------------- gambar
    void draw(Canvas& c) const {
        const Color accent = s_->edgeColor;
        rect(c, 0, 0, kW, kH, 0x232323);
        rect(c, 0, 0, kSideW, kH, 0x1E1E1E);

        static const char* names[PageCount] = { "Audio", "Link", "Tampilan" };
        for (int i = 0; i < PageCount; ++i) {
            Color f = (i == page) ? mixColor(0x3A3A3A, accent, 0.55f) : 0x3A3A3A;
            if (i != page && hoverSide_ == i) f = 0x444444;
            rect(c, 0, 44.f + 58.f * float(i), kSideW, 54.f, f);
            c.textAligned(names[i], 26, 44.f + 58.f * float(i), kSideW - 26, 54, 22, 0xF0F0F0, false, 0);
        }
        c.textAligned("BeatLock Link", 26, kH - 50, kSideW - 26, 24, 14, 0x777777, false, 0);

        std::vector<Widget> ws = widgets();
        for (const Widget& w : ws) {
            if (w.label)
                c.textAligned(w.label, 230, w.r.y, 160, w.r.h, 17, 0xDCDCDC, false, 0);
            drawWidget(c, w);
        }
        drawHelp(c);

        // daftar dropdown di atas segalanya
        if (dropOpen_) {
            Rect lr = listRect();
            rect(c, lr.x - 1, lr.y - 1, lr.w + 2, lr.h + 2, 0x555555);
            rect(c, lr.x, lr.y, lr.w, lr.h, 0x2E2E2E);
            int sel = selectedDevice();
            int n = int(devices.size());
            for (int r = 0; r < kMaxRows && scroll_ + r < n; ++r) {
                int idx = scroll_ + r;
                float ry = lr.y + kRowH * float(r);
                if (idx == hoverItem_) rect(c, lr.x, ry, lr.w, kRowH, 0x444444);
                c.textAligned(ellipsize(devices[size_t(idx)].label, 40).c_str(), lr.x + 10, ry, lr.w - 20, kRowH, 14,
                              idx == sel ? mixColor(0xE0E0E0, accent, 0.8f) : 0xE0E0E0, idx == sel, 0);
            }
            if (n > kMaxRows) {  // bilah gulir
                float th = lr.h * float(kMaxRows) / float(n);
                float ty = lr.y + (lr.h - th) * float(scroll_) / float(n - kMaxRows);
                rect(c, lr.x + lr.w - 6, ty, 4, th, 0x777777);
            }
        }
    }

    // ----------------------------------------------------------------- input
    bool mouseDown(float x, float y) {
        if (dropOpen_) {
            Rect lr = listRect();
            if (lr.has(x, y)) {
                int idx = scroll_ + int((y - lr.y) / kRowH);
                if (idx >= 0 && idx < int(devices.size())) {
                    s_->sourceKind = devices[size_t(idx)].kind;
                    s_->deviceId = devices[size_t(idx)].id;
                    dropOpen_ = false;
                    return true;
                }
                return false;
            }
            dropOpen_ = false;
            Rect br = widgetRect(W_SOURCE);
            if (br.has(x, y)) return false;  // klik pada kotaknya: hanya menutup
        }
        for (int i = 0; i < PageCount; ++i)
            if (Rect{ 0, 44.f + 58.f * float(i), kSideW, 54.f }.has(x, y)) { page = i; return false; }

        for (const Widget& w : widgets()) {
            if (!w.r.has(x, y)) continue;
            switch (w.kind) {
                case K_DROPDOWN: dropOpen_ = true; scroll_ = scrollToSelection(); return false;
                case K_TOGGLE: return toggle(w.id);
                case K_SLIDER: {
                    Rect tr = sliderTrack(w.r);
                    if (x >= tr.x - 10) { drag_ = w.id; return setSlider(w.id, x); }
                    return false;
                }
                case K_STEPPER: return stepper(w, x);
                case K_SWATCH: {
                    for (int i = 0; i < kNumColors; ++i) {
                        float cx = w.r.x + 15.f + 44.f * float(i), cy = w.r.y + w.r.h * 0.5f;
                        if (std::fabs(x - cx) <= 18 && std::fabs(y - cy) <= 18) {
                            s_->edgeColor = kSwatch[i];
                            return true;
                        }
                    }
                    return false;
                }
                default: return false;
            }
        }
        return false;
    }

    bool mouseMove(float x, float y) {
        hoverSide_ = -1;
        for (int i = 0; i < PageCount; ++i)
            if (Rect{ 0, 44.f + 58.f * float(i), kSideW, 54.f }.has(x, y)) hoverSide_ = i;
        hoverItem_ = -1;
        if (dropOpen_) {
            Rect lr = listRect();
            if (lr.has(x, y)) hoverItem_ = scroll_ + int((y - lr.y) / kRowH);
        }
        if (drag_ >= 0) return setSlider(Wid(drag_), x);
        return false;
    }

    // Mengembalikan true bila sebuah drag slider baru saja selesai (host menyimpan pengaturan).
    bool mouseUp(float, float) {
        bool was = drag_ >= 0;
        drag_ = -1;
        return was;
    }
    bool dragging() const { return drag_ >= 0; }
    bool dropdownOpen() const { return dropOpen_; }

    void wheel(float x, float y, int delta) {  // delta > 0 = ke atas
        if (!dropOpen_ || !listRect().has(x, y)) return;
        int n = int(devices.size());
        scroll_ = std::max(0, std::min(std::max(0, n - kMaxRows), scroll_ + (delta > 0 ? -1 : 1)));
    }

    // Posisi widget (untuk tes).
    Rect widgetRect(Wid id) const {
        for (const Widget& w : widgets())
            if (w.id == id) return w.r;
        return Rect{ 0, 0, 0, 0 };
    }

    int selectedDevice() const {
        for (size_t i = 0; i < devices.size(); ++i)
            if (devices[i].kind == s_->sourceKind && devices[i].id == s_->deviceId) return int(i);
        for (size_t i = 0; i < devices.size(); ++i)  // perangkat hilang: pakai default jenis yang sama
            if (devices[i].kind == s_->sourceKind && devices[i].id.empty()) return int(i);
        return devices.empty() ? -1 : 0;
    }

private:
    Settings* s_;
    bool dropOpen_ = false;
    int  scroll_ = 0, hoverSide_ = -1, hoverItem_ = -1, drag_ = -1;

    static void rect(Canvas& c, float x, float y, float w, float h, Color col) {
        Pt p[4] = { {x, y}, {x + w, y}, {x + w, y + h}, {x, y + h} };
        c.fillPoly(p, 4, col);
    }
    static void rrect(Canvas& c, float x, float y, float w, float h, float r, Color col) {
        r = std::min(r, std::min(w, h) * 0.5f);
        std::vector<Pt> p;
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
        c.fillPoly(p.data(), int(p.size()), col);
    }
    static std::string ellipsize(const std::string& s, size_t n) {
        return s.size() <= n ? s : s.substr(0, n - 3) + "...";
    }

    std::vector<Widget> widgets() const {
        std::vector<Widget> w;
        switch (page) {
            case PageAudio:
                w.push_back({ W_SOURCE, K_DROPDOWN, { 400, 40, 290, 34 }, "Sumber audio" });
                w.push_back({ W_METER, K_METER, { 400, 86, 290, 26 }, nullptr });
                w.push_back({ W_GAIN, K_SLIDER, { 400, 130, 290, 30 }, "Gain input" });
                break;
            case PageLink:
                w.push_back({ W_LINK_EN, K_TOGGLE, { 400, 40, 52, 26 }, "Ableton Link" });
                w.push_back({ W_PEERS, K_INFO, { 400, 92, 290, 26 }, "Peer terhubung" });
                w.push_back({ W_TEMPO, K_INFO, { 400, 130, 290, 26 }, "Tempo Link" });
                w.push_back({ W_PHASE, K_TOGGLE, { 400, 178, 52, 26 }, "Sinkron fase bar" });
                w.push_back({ W_OFFSET, K_SLIDER, { 400, 226, 290, 30 }, "Offset latensi" });
                w.push_back({ W_QUANTUM, K_STEPPER, { 400, 274, 160, 30 }, "Quantum" });
                break;
            default:
                w.push_back({ W_BEATS, K_STEPPER, { 400, 40, 160, 30 }, "Beat per bar" });
                w.push_back({ W_EDGE_ON, K_TOGGLE, { 400, 92, 52, 26 }, "Tepian berwarna" });
                w.push_back({ W_COLOR, K_SWATCH, { 400, 138, 290, 30 }, "Warna tepian" });
                w.push_back({ W_TOPMOST, K_TOGGLE, { 400, 186, 52, 26 }, "Selalu di atas" });
                break;
        }
        return w;
    }

    Rect listRect() const {
        Rect b = widgetRect(W_SOURCE);
        int rows = std::min(kMaxRows, int(devices.size()));
        return Rect{ b.x, b.y + b.h + 2, b.w, kRowH * float(rows) };
    }
    int scrollToSelection() const {
        int sel = std::max(0, selectedDevice());
        int n = int(devices.size());
        return std::max(0, std::min(std::max(0, n - kMaxRows), sel - kMaxRows / 2));
    }

    static Rect sliderTrack(const Rect& r) { return Rect{ r.x + 90.f, r.y, r.w - 100.f, r.h }; }

    void sliderRange(Wid id, double& lo, double& hi) const {
        if (id == W_GAIN) { lo = -20.0; hi = 30.0; }
        else { lo = -200.0; hi = 200.0; }
    }
    double sliderValue(Wid id) const { return id == W_GAIN ? s_->gainDb : s_->offsetMs; }

    bool setSlider(Wid id, float x) {
        Rect tr = sliderTrack(widgetRect(id));
        double lo, hi;
        sliderRange(id, lo, hi);
        double f = std::max(0.0, std::min(1.0, double(x - tr.x) / double(tr.w)));
        double v = lo + (hi - lo) * f;
        v = id == W_GAIN ? std::floor(v * 10.0 + 0.5) / 10.0 : std::floor(v + 0.5);
        double& dst = id == W_GAIN ? s_->gainDb : s_->offsetMs;
        bool changed = dst != v;
        dst = v;
        return changed;
    }

    bool toggle(Wid id) {
        switch (id) {
            case W_LINK_EN: s_->linkEnabled = !s_->linkEnabled; return true;
            case W_PHASE: s_->syncPhase = !s_->syncPhase; return true;
            case W_EDGE_ON: s_->edgeOn = !s_->edgeOn; return true;
            case W_TOPMOST: s_->topmost = !s_->topmost; return true;
            default: return false;
        }
    }

    bool stepper(const Widget& w, float x) {
        int d = 0;
        if (x <= w.r.x + 32.f) d = -1;
        else if (x >= w.r.x + w.r.w - 32.f) d = 1;
        if (!d) return false;
        int& v = (w.id == W_BEATS) ? s_->beats : s_->quantum;
        int lo = (w.id == W_BEATS) ? 2 : 0, hi = (w.id == W_BEATS) ? 8 : 16;
        int nv = std::max(lo, std::min(hi, v + d));
        bool changed = nv != v;
        v = nv;
        return changed;
    }

    void drawWidget(Canvas& c, const Widget& w) const {
        const Color accent = s_->edgeColor;
        const Rect& r = w.r;
        char buf[64];
        switch (w.kind) {
            case K_DROPDOWN: {
                int sel = selectedDevice();
                std::string t = sel >= 0 ? devices[size_t(sel)].label : "(tidak ada perangkat)";
                rect(c, r.x, r.y, r.w, r.h, 0x3A3A3A);
                c.textAligned(ellipsize(t, 38).c_str(), r.x + 10, r.y, r.w - 40, r.h, 15, 0xF0F0F0, false, 0);
                Pt tri[3] = { {r.x + r.w - 26, r.y + 13}, {r.x + r.w - 10, r.y + 13}, {r.x + r.w - 18, r.y + 22} };
                c.fillPoly(tri, 3, 0xF0F0F0);
                break;
            }
            case K_METER: {
                const int bars = 64;
                float bw = r.w / float(bars);
                int lit = int(std::max(0.f, std::min(1.f, live.level)) * float(bars) + 0.5f);
                for (int i = 0; i < bars; ++i) {
                    Color col = i < lit ? mixColor(accent, 0xFFFFFF, i > bars * 0.85 ? 0.5f : 0.f)
                                        : mixColor(0x2E2E2E, accent, 0.18f);
                    rect(c, r.x + bw * float(i), r.y, bw * 0.55f, r.h, col);
                }
                break;
            }
            case K_SLIDER: {
                double v = sliderValue(w.id);
                if (w.id == W_GAIN) std::snprintf(buf, sizeof buf, "%.1f dB", v);
                else std::snprintf(buf, sizeof buf, "%+d ms", int(v));
                rect(c, r.x, r.y, 72, r.h, 0x2E2E2E);
                rect(c, r.x, r.y, 72, 1.5f, 0xDCDCDC); rect(c, r.x, r.y + r.h - 1.5f, 72, 1.5f, 0xDCDCDC);
                rect(c, r.x, r.y, 1.5f, r.h, 0xDCDCDC); rect(c, r.x + 70.5f, r.y, 1.5f, r.h, 0xDCDCDC);
                c.textAligned(buf, r.x, r.y, 72, r.h, 14, 0xF0F0F0, false, 1);
                Rect tr = sliderTrack(r);
                double lo, hi;
                sliderRange(w.id, lo, hi);
                float f = float((v - lo) / (hi - lo));
                float cy = r.y + r.h * 0.5f;
                rect(c, tr.x, cy - 2, tr.w, 4, 0x3A3A3A);
                rect(c, tr.x, cy - 2, tr.w * f, 4, mixColor(0x3A3A3A, accent, 0.85f));
                c.fillCircle(tr.x + tr.w * f, cy, 9, mixColor(0x888888, accent, 0.9f));
                break;
            }
            case K_TOGGLE: {
                bool on = w.id == W_LINK_EN ? s_->linkEnabled
                        : w.id == W_PHASE   ? s_->syncPhase
                        : w.id == W_EDGE_ON ? s_->edgeOn
                                            : s_->topmost;
                rrect(c, r.x, r.y, r.w, r.h, r.h * 0.5f, on ? mixColor(0x3A3A3A, accent, 0.85f) : 0x4A4A4A);
                float cx = on ? r.x + r.w - r.h * 0.5f : r.x + r.h * 0.5f;
                c.fillCircle(cx, r.y + r.h * 0.5f, r.h * 0.5f - 3.f, 0xF4F4F4);
                c.textAligned(on ? "Aktif" : "Mati", r.x + r.w + 14, r.y, 80, r.h, 14, 0x9A9A9A, false, 0);
                break;
            }
            case K_STEPPER: {
                int v = w.id == W_BEATS ? s_->beats : s_->quantum;
                if (w.id == W_QUANTUM && v == 0) std::snprintf(buf, sizeof buf, "Auto");
                else std::snprintf(buf, sizeof buf, "%d", v);
                rect(c, r.x, r.y, 32, r.h, 0x3A3A3A);
                rect(c, r.x + r.w - 32, r.y, 32, r.h, 0x3A3A3A);
                rect(c, r.x + 36, r.y, r.w - 72, r.h, 0x2E2E2E);
                c.textAligned("-", r.x, r.y, 32, r.h, 20, 0xF0F0F0, true, 1);
                c.textAligned("+", r.x + r.w - 32, r.y, 32, r.h, 20, 0xF0F0F0, true, 1);
                c.textAligned(buf, r.x + 36, r.y, r.w - 72, r.h, 15, 0xF0F0F0, false, 1);
                break;
            }
            case K_SWATCH: {
                for (int i = 0; i < kNumColors; ++i) {
                    float cx = r.x + 15.f + 44.f * float(i), cy = r.y + r.h * 0.5f;
                    if (kSwatch[i] == s_->edgeColor) c.fillCircle(cx, cy, 17, 0xF4F4F4);
                    c.fillCircle(cx, cy, kSwatch[i] == s_->edgeColor ? 13.f : 14.f, kSwatch[i]);
                }
                break;
            }
            case K_INFO: {
                if (w.id == W_PEERS) std::snprintf(buf, sizeof buf, "%d", int(live.peers));
                else if (s_->linkEnabled) std::snprintf(buf, sizeof buf, "%.1f BPM", live.linkTempo);
                else std::snprintf(buf, sizeof buf, "-");
                c.textAligned(buf, r.x, r.y, r.w, r.h, 16, 0xF0F0F0, false, 0);
                break;
            }
        }
    }

    void drawHelp(Canvas& c) const {
        const Color dim = 0x8A8A8A;
        if (page == PageAudio) {
            c.textAligned("Audio sistem menangkap apa pun yang diputar komputer (layer Resolume,", 230, 200, 460, 20, 13, dim, false, 0);
            c.textAligned("media player). Input memakai mic atau line in.", 230, 220, 460, 20, 13, dim, false, 0);
        } else if (page == PageLink) {
            c.textAligned("Aktifkan Ableton Link di Resolume agar tempo mengikuti audio.", 230, 340, 460, 20, 13, dim, false, 0);
            c.textAligned("Sinkron fase memindahkan grid beat semua peer; nyalakan bila perlu.", 230, 360, 460, 20, 13, dim, false, 0);
            c.textAligned("Quantum Auto = sama dengan beat per bar.", 230, 380, 460, 20, 13, dim, false, 0);
        }
    }
};

}  // namespace sui
}  // namespace pulse
