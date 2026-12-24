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
    void fillCircle(float cx, float cy, float r, Color col) override {
        c_.fillCircle(cx * s_, cy * s_, r * s_, col);
    }
    void textAligned(const char* t, float x, float y, float w, float h, float px, Color col, bool bold,
                     int align) override {
        c_.textAligned(t, x * s_, y * s_, w * s_, h * s_, px * s_, col, bold, align);
    }
    void fillPolyAlpha(const Pt* p, int n, Color col, uint8_t alpha) override {
        std::vector<Pt> v(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) v[static_cast<size_t>(i)] = Pt{ p[i].x * s_, p[i].y * s_ };
        c_.fillPolyAlpha(v.data(), n, col, alpha);
    }
    void fillCircleAlpha(float cx, float cy, float r, Color col, uint8_t alpha) override {
        c_.fillCircleAlpha(cx * s_, cy * s_, r * s_, col, alpha);
    }
    void fillRoundRect(float x, float y, float w, float h, float r, Color col, uint8_t alpha = 255) override {
        c_.fillRoundRect(x * s_, y * s_, w * s_, h * s_, r * s_, col, alpha);
    }
    void strokeRoundRect(float x, float y, float w, float h, float r, float sw, Color col, uint8_t alpha = 255) override {
        c_.strokeRoundRect(x * s_, y * s_, w * s_, h * s_, r * s_, std::max(1.f, sw * s_), col, alpha);
    }
    void fillLinearGrad(float x, float y, float w, float h, float r,
                        Color topC, uint8_t topA, Color botC, uint8_t botA) override {
        c_.fillLinearGrad(x * s_, y * s_, w * s_, h * s_, r * s_, topC, topA, botC, botA);
    }
    void drawLine(float x0, float y0, float x1, float y1, float sw, Color col, uint8_t alpha = 255) override {
        c_.drawLine(x0 * s_, y0 * s_, x1 * s_, y1 * s_, std::max(1.f, sw * s_), col, alpha);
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

        // Latar utama & sidebar obsidian
        c.fillRoundRect(0, 0, kW, kH, 0, 0x0E1015);
        c.fillRoundRect(0, 0, kSideW, kH, 0, 0x13161D);
        c.drawLine(kSideW, 0, kSideW, kH, 1.f, 0x232836, 255);

        // Brand kecil di puncak sidebar
        c.fillCircleAlpha(26.f, 22.f, 8.f, accent, 55);
        c.fillCircle(26.f, 22.f, 4.f, accent);
        c.textAligned("BEATLOCK", 40, 10, 136, 24, 12, 0x94A3B8, true, 0);

        // Navigasi sidebar bergaya pill
        static const char* names[PageCount] = { "Audio", "Link", "Tampilan" };
        for (int i = 0; i < PageCount; ++i) {
            Rect nr = navRect(i);
            bool active = (i == page);
            bool hov = (!active && hoverSide_ == i);
            if (active) {
                c.fillRoundRect(nr.x, nr.y, nr.w, nr.h, 10.f, mixColor(0x1B202B, accent, 0.16f));
                c.strokeRoundRect(nr.x, nr.y, nr.w, nr.h, 10.f, 1.f, accent, 95);
                // Bilah indikator aktif kiri
                c.fillRoundRect(nr.x + 4.f, nr.y + 12.f, 3.5f, nr.h - 24.f, 2.f, accent);
            } else if (hov) {
                c.fillRoundRect(nr.x, nr.y, nr.w, nr.h, 10.f, 0x1B1F29);
                c.strokeRoundRect(nr.x, nr.y, nr.w, nr.h, 10.f, 1.f, 0x29303E, 180);
            }
            Color iconCol = active ? accent : (hov ? 0xCBD5E1 : 0x64748B);
            drawNavIcon(c, i, nr.x + 24.f, nr.y + nr.h * 0.5f, iconCol);
            c.textAligned(names[i], nr.x + 44.f, nr.y, nr.w - 50.f, nr.h, 15,
                          active ? 0xF8FAFC : (hov ? 0xE2E8F0 : 0x94A3B8), active, 0);
        }

        // Kartu status Link di bawah sidebar
        {
            const float sx = 14.f, sy = kH - 66.f, sw = kSideW - 28.f, sh = 50.f;
            c.fillRoundRect(sx, sy, sw, sh, 10.f, 0x181C25);
            c.strokeRoundRect(sx, sy, sw, sh, 10.f, 1.f, 0x262C3A, 220);
            Color dotC = !s_->linkEnabled ? 0x64748B : (live.peers > 0 ? 0x34D399 : accent);
            if (s_->linkEnabled) c.fillCircleAlpha(sx + 16.f, sy + 18.f, 6.5f, dotC, 65);
            c.fillCircle(sx + 16.f, sy + 18.f, 3.5f, dotC);
            c.textAligned("Ableton Link", sx + 28.f, sy + 8.f, sw - 34.f, 20.f, 12, 0xE2E8F0, true, 0);
            char st[40];
            if (!s_->linkEnabled) std::snprintf(st, sizeof st, "Nonaktif");
            else if (live.peers == 1) std::snprintf(st, sizeof st, "1 peer terhubung");
            else if (live.peers > 1) std::snprintf(st, sizeof st, "%zu peer terhubung", live.peers);
            else std::snprintf(st, sizeof st, "Menunggu peer...");
            c.textAligned(st, sx + 14.f, sy + 28.f, sw - 22.f, 16.f, 11, 0x8B95A7, false, 0);
        }

        // Header halaman & kartu konten
        drawPageChrome(c, accent);

        // Semua widget
        std::vector<Widget> ws = widgets();
        for (const Widget& w : ws) {
            if (w.label) {
                c.textAligned(w.label, 234, w.r.y, 152, w.r.h, 14, 0xCBD5E1, false, 0);
            }
            drawWidget(c, w);
        }
        drawHelp(c, accent);

        // Daftar dropdown mengambang di atas segalanya
        if (dropOpen_) {
            Rect lr = listRect();
            // Bayangan lembut popover
            c.fillRoundRect(lr.x - 3, lr.y + 4, lr.w + 6, lr.h + 8, 12.f, 0x040508, 130);
            c.fillRoundRect(lr.x, lr.y, lr.w, lr.h, 10.f, 0x171B24);
            c.strokeRoundRect(lr.x, lr.y, lr.w, lr.h, 10.f, 1.f, 0x333B4D, 255);
            int sel = selectedDevice();
            int n = int(devices.size());
            for (int r = 0; r < kMaxRows && scroll_ + r < n; ++r) {
                int idx = scroll_ + r;
                float ry = lr.y + kRowH * float(r);
                bool isSel = (idx == sel);
                bool isHov = (idx == hoverItem_);
                if (isHov) {
                    c.fillRoundRect(lr.x + 4, ry + 2, lr.w - (n > kMaxRows ? 14.f : 8.f), kRowH - 4, 6.f, 0x252B38);
                } else if (isSel) {
                    c.fillRoundRect(lr.x + 4, ry + 2, lr.w - (n > kMaxRows ? 14.f : 8.f), kRowH - 4, 6.f,
                                    mixColor(0x1B202C, accent, 0.14f));
                }
                if (isSel) {
                    c.fillCircle(lr.x + 14.f, ry + kRowH * 0.5f, 3.f, accent);
                }
                c.textAligned(ellipsize(devices[size_t(idx)].label, 35).c_str(),
                              lr.x + (isSel ? 24.f : 12.f), ry, lr.w - (isSel ? 38.f : 24.f), kRowH, 13,
                              isSel ? mixColor(0xF8FAFC, accent, 0.45f) : (isHov ? 0xF8FAFC : 0xCBD5E1),
                              isSel, 0);
            }
            if (n > kMaxRows) {  // bilah gulir tipis membulat
                float trackH = lr.h - 10.f;
                float th = std::max(24.f, trackH * float(kMaxRows) / float(n));
                float ty = lr.y + 5.f + (trackH - th) * float(scroll_) / float(n - kMaxRows);
                c.fillRoundRect(lr.x + lr.w - 7.f, ty, 4.f, th, 2.f, 0x4B5568);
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
            if (navRect(i).has(x, y)) { page = i; return false; }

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
        hoverX_ = x;
        hoverY_ = y;
        hoverSide_ = -1;
        for (int i = 0; i < PageCount; ++i)
            if (navRect(i).has(x, y)) hoverSide_ = i;
        hoverItem_ = -1;
        hoverWid_ = -1;
        if (dropOpen_) {
            Rect lr = listRect();
            if (lr.has(x, y)) hoverItem_ = scroll_ + int((y - lr.y) / kRowH);
        } else {
            for (const Widget& w : widgets()) {
                if (w.r.has(x, y)) { hoverWid_ = int(w.id); break; }
            }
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
    bool  dropOpen_ = false;
    int   scroll_ = 0, hoverSide_ = -1, hoverItem_ = -1, hoverWid_ = -1, drag_ = -1;
    float hoverX_ = -1.f, hoverY_ = -1.f;

    static Rect navRect(int i) { return Rect{ 14.f, 44.f + 58.f * float(i), kSideW - 28.f, 48.f }; }

    static std::string ellipsize(const std::string& s, size_t n) {
        return s.size() <= n ? s : s.substr(0, n - 3) + "...";
    }

    static void drawNavIcon(Canvas& c, int pageIdx, float cx, float cy, Color col) {
        if (pageIdx == PageAudio) {
            // Ikon bar equalizer audio (3 bilah)
            c.fillRoundRect(cx - 7.f, cy - 3.f, 3.f, 10.f, 1.5f, col);
            c.fillRoundRect(cx - 1.5f, cy - 8.f, 3.f, 15.f, 1.5f, col);
            c.fillRoundRect(cx + 4.f, cy - 5.f, 3.f, 12.f, 1.5f, col);
        } else if (pageIdx == PageLink) {
            // Ikon dua node terhubung (Link)
            c.strokeRoundRect(cx - 8.f, cy - 4.f, 9.f, 8.f, 4.f, 1.8f, col);
            c.strokeRoundRect(cx - 1.f, cy - 4.f, 9.f, 8.f, 4.f, 1.8f, col);
        } else {
            // Ikon grid / bingkai tampilan
            c.strokeRoundRect(cx - 7.f, cy - 7.f, 14.f, 14.f, 3.5f, 1.8f, col);
            c.fillCircle(cx, cy, 2.5f, col);
        }
    }

    void drawPageChrome(Canvas& c, Color accent) const {
        static const char* titles[PageCount] = { "Audio", "Ableton Link", "Tampilan" };
        static const char* subs[PageCount] = {
            "Sumber tangkapan audio dan level gain untuk deteksi BPM",
            "Sinkronisasi tempo dan fase bar ke Resolume atau DAW lain",
            "Kustomisasi beat per bar, bilah LED tepian, dan jendela"
        };
        c.textAligned(titles[page], 216, 18, 480, 26, 20, 0xF8FAFC, true, 0);
        c.textAligned(subs[page], 216, 44, 480, 18, 12, 0x7D8799, false, 0);

        if (page == PageAudio) {
            // Kartu utama Audio
            c.fillRoundRect(216, 72, 482, 166, 12.f, 0x151821);
            c.strokeRoundRect(216, 72, 482, 166, 12.f, 1.f, 0x242A37, 230);
            c.drawLine(232, 173, 682, 173, 1.f, 0x1E2330, 220);
        } else if (page == PageLink) {
            // Kartu 1: Status & Koneksi
            c.fillRoundRect(216, 70, 482, 124, 12.f, 0x151821);
            c.strokeRoundRect(216, 70, 482, 124, 12.f, 1.f, 0x242A37, 230);
            c.drawLine(232, 114, 682, 114, 1.f, 0x1E2330, 220);
            // Kartu 2: Timing & Fase
            c.fillRoundRect(216, 206, 482, 148, 12.f, 0x151821);
            c.strokeRoundRect(216, 206, 482, 148, 12.f, 1.f, 0x242A37, 230);
            c.drawLine(232, 254, 682, 254, 1.f, 0x1E2330, 220);
            c.drawLine(232, 302, 682, 302, 1.f, 0x1E2330, 220);
        } else {
            // Kartu Tampilan
            c.fillRoundRect(216, 70, 482, 202, 12.f, 0x151821);
            c.strokeRoundRect(216, 70, 482, 202, 12.f, 1.f, 0x242A37, 230);
            c.drawLine(232, 122, 682, 122, 1.f, 0x1E2330, 220);
            c.drawLine(232, 168, 682, 168, 1.f, 0x1E2330, 220);
            c.drawLine(232, 218, 682, 218, 1.f, 0x1E2330, 220);
            (void)accent;
        }
    }

    std::vector<Widget> widgets() const {
        std::vector<Widget> w;
        switch (page) {
            case PageAudio:
                w.push_back({ W_SOURCE, K_DROPDOWN, { 396, 86, 286, 34 }, "Sumber audio" });
                w.push_back({ W_METER,  K_METER,    { 396, 132, 286, 26 }, "Level sinyal" });
                w.push_back({ W_GAIN,   K_SLIDER,   { 396, 190, 286, 30 }, "Gain input" });
                break;
            case PageLink:
                w.push_back({ W_LINK_EN, K_TOGGLE,  { 396, 80, 52, 26 },  "Ableton Link" });
                w.push_back({ W_PEERS,   K_INFO,    { 396, 124, 286, 26 }, "Peer terhubung" });
                w.push_back({ W_TEMPO,   K_INFO,    { 396, 158, 286, 26 }, "Tempo Link" });
                w.push_back({ W_PHASE,   K_TOGGLE,  { 396, 218, 52, 26 },  "Sinkron fase bar" });
                w.push_back({ W_OFFSET,  K_SLIDER,  { 396, 264, 286, 30 }, "Offset latensi" });
                w.push_back({ W_QUANTUM, K_STEPPER, { 396, 312, 160, 30 }, "Quantum" });
                break;
            default:
                w.push_back({ W_BEATS,   K_STEPPER, { 396, 82, 160, 30 },  "Beat per bar" });
                w.push_back({ W_EDGE_ON, K_TOGGLE,  { 396, 132, 52, 26 },  "Tepian berwarna" });
                w.push_back({ W_COLOR,   K_SWATCH,  { 396, 178, 286, 32 }, "Warna tepian" });
                w.push_back({ W_TOPMOST, K_TOGGLE,  { 396, 230, 52, 26 },  "Selalu di atas" });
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
        const bool hov = (hoverWid_ == int(w.id));
        char buf[64];
        switch (w.kind) {
            case K_DROPDOWN: {
                int sel = selectedDevice();
                std::string t = sel >= 0 ? devices[size_t(sel)].label : "(tidak ada perangkat)";
                c.fillRoundRect(r.x, r.y, r.w, r.h, 8.f, dropOpen_ ? 0x1F2532 : (hov ? 0x202633 : 0x1A1E28));
                c.strokeRoundRect(r.x, r.y, r.w, r.h, 8.f, 1.f,
                                  dropOpen_ ? accent : (hov ? 0x3D4659 : 0x2B3242), dropOpen_ ? 210 : 255);
                c.textAligned(ellipsize(t, 34).c_str(), r.x + 12, r.y, r.w - 38, r.h, 13, 0xF1F5F9, false, 0);
                // Chevron bersih
                float cx = r.x + r.w - 17.f, cy = r.y + r.h * 0.5f;
                if (dropOpen_) {
                    c.drawLine(cx - 4.5f, cy + 2.f, cx, cy - 2.5f, 1.8f, accent);
                    c.drawLine(cx, cy - 2.5f, cx + 4.5f, cy + 2.f, 1.8f, accent);
                } else {
                    c.drawLine(cx - 4.5f, cy - 2.f, cx, cy + 2.5f, 1.8f, 0x94A3B8);
                    c.drawLine(cx, cy + 2.5f, cx + 4.5f, cy - 2.f, 1.8f, 0x94A3B8);
                }
                break;
            }
            case K_METER: {
                // Tray VU meter gelap dengan gradasi pro-audio (accent -> amber -> merah)
                c.fillRoundRect(r.x, r.y, r.w, r.h, 7.f, 0x0B0D12);
                c.strokeRoundRect(r.x, r.y, r.w, r.h, 7.f, 1.f, 0x222836, 230);
                const int bars = 44;
                const float padX = 6.f, padY = 5.f;
                const float innerW = r.w - padX * 2.f;
                const float bw = innerW / float(bars);
                const int lit = int(std::max(0.f, std::min(1.f, live.level)) * float(bars) + 0.5f);
                for (int i = 0; i < bars; ++i) {
                    float frac = float(i) / float(bars - 1);
                    Color segOn = frac > 0.88f ? 0xEF4444
                                : (frac > 0.70f ? 0xF59E0B : accent);
                    Color segOff = mixColor(0x181C25, segOn, 0.10f);
                    c.fillRoundRect(r.x + padX + bw * float(i), r.y + padY, bw * 0.68f, r.h - padY * 2.f,
                                    1.8f, i < lit ? segOn : segOff);
                }
                break;
            }
            case K_SLIDER: {
                double v = sliderValue(w.id);
                if (w.id == W_GAIN) std::snprintf(buf, sizeof buf, "%.1f dB", v);
                else std::snprintf(buf, sizeof buf, "%+d ms", int(v));
                // Pil nilai rapi tanpa border putih mencolok
                c.fillRoundRect(r.x, r.y + 1, 74, r.h - 2, 7.f, 0x0F1219);
                c.strokeRoundRect(r.x, r.y + 1, 74, r.h - 2, 7.f, 1.f,
                                  drag_ == int(w.id) ? accent : 0x2B3242, 235);
                c.textAligned(buf, r.x, r.y, 74, r.h, 12.5f, 0xF1F5F9, true, 1);

                Rect tr = sliderTrack(r);
                double lo, hi;
                sliderRange(w.id, lo, hi);
                float f = float((v - lo) / (hi - lo));
                float cy = r.y + r.h * 0.5f;

                // Titik nol (detent 0 dB / 0 ms)
                float fZero = float((0.0 - lo) / (hi - lo));
                float zx = tr.x + tr.w * fZero;
                c.drawLine(zx, cy - 8.f, zx, cy + 8.f, 1.2f, 0x394254, 210);

                // Rel slider membulat
                c.fillRoundRect(tr.x, cy - 3.f, tr.w, 6.f, 3.f, 0x222836);
                float fillW = std::max(0.f, tr.w * f);
                if (fillW > 2.f) c.fillRoundRect(tr.x, cy - 3.f, fillW, 6.f, 3.f, accent);

                // Knob taktil dengan halo halus
                float kx = tr.x + tr.w * f;
                bool active = (drag_ == int(w.id) || hov);
                if (active) c.fillCircleAlpha(kx, cy, 13.f, accent, 55);
                c.fillCircle(kx, cy, 8.5f, accent);
                c.fillCircle(kx, cy, 5.5f, 0xF8FAFC);
                break;
            }
            case K_TOGGLE: {
                bool on = w.id == W_LINK_EN ? s_->linkEnabled
                        : w.id == W_PHASE   ? s_->syncPhase
                        : w.id == W_EDGE_ON ? s_->edgeOn
                                            : s_->topmost;
                Color bg = on ? accent : (hov ? 0x2C3344 : 0x232937);
                c.fillRoundRect(r.x, r.y, r.w, r.h, r.h * 0.5f, bg);
                if (!on) c.strokeRoundRect(r.x, r.y, r.w, r.h, r.h * 0.5f, 1.f, 0x363F52, 230);
                else c.fillRoundRect(r.x - 2, r.y - 2, r.w + 4, r.h + 4, r.h * 0.5f + 2.f, accent, 38);

                float cx = on ? r.x + r.w - r.h * 0.5f : r.x + r.h * 0.5f;
                c.fillCircleAlpha(cx, r.y + r.h * 0.5f + 1.f, r.h * 0.5f - 2.5f, 0x05070A, 90);
                c.fillCircle(cx, r.y + r.h * 0.5f, r.h * 0.5f - 3.2f, 0xFFFFFF);
                c.textAligned(on ? "Aktif" : "Mati", r.x + r.w + 14, r.y, 76, r.h, 13,
                              on ? 0xE2E8F0 : 0x64748B, on, 0);
                break;
            }
            case K_STEPPER: {
                int v = w.id == W_BEATS ? s_->beats : s_->quantum;
                if (w.id == W_QUANTUM && v == 0) std::snprintf(buf, sizeof buf, "Auto");
                else std::snprintf(buf, sizeof buf, "%d", v);
                bool hovL = hov && hoverX_ <= r.x + 32.f;
                bool hovR = hov && hoverX_ >= r.x + r.w - 32.f;

                c.fillRoundRect(r.x, r.y, r.w, r.h, 8.f, 0x0F1219);
                c.strokeRoundRect(r.x, r.y, r.w, r.h, 8.f, 1.f, 0x2B3242, 240);
                // Tombol - dan +
                c.fillRoundRect(r.x + 2, r.y + 2, 30, r.h - 4, 6.f, hovL ? 0x2A3242 : 0x1C212D);
                c.fillRoundRect(r.x + r.w - 32, r.y + 2, 30, r.h - 4, 6.f, hovR ? 0x2A3242 : 0x1C212D);
                c.textAligned("-", r.x + 2, r.y, 30, r.h, 17, hovL ? 0xFFFFFF : 0xCBD5E1, true, 1);
                c.textAligned("+", r.x + r.w - 32, r.y, 30, r.h, 17, hovR ? 0xFFFFFF : 0xCBD5E1, true, 1);
                c.textAligned(buf, r.x + 34, r.y, r.w - 68, r.h, 14, 0xF8FAFC, true, 1);
                break;
            }
            case K_SWATCH: {
                for (int i = 0; i < kNumColors; ++i) {
                    float cx = r.x + 15.f + 44.f * float(i), cy = r.y + r.h * 0.5f;
                    bool sel = (kSwatch[i] == s_->edgeColor);
                    bool sHov = hov && std::fabs(hoverX_ - cx) <= 18.f;
                    if (sel) {
                        c.fillCircleAlpha(cx, cy, 17.5f, kSwatch[i], 55);
                        c.fillCircle(cx, cy, 15.5f, 0xF8FAFC);
                        c.fillCircle(cx, cy, 13.5f, 0x151821);
                        c.fillCircle(cx, cy, 11.f, kSwatch[i]);
                    } else {
                        if (sHov) c.fillCircle(cx, cy, 15.f, 0x3D4659);
                        c.fillCircle(cx, cy, 12.5f, kSwatch[i]);
                    }
                }
                break;
            }
            case K_INFO: {
                bool activeBadge = false;
                if (w.id == W_PEERS) {
                    activeBadge = (s_->linkEnabled && live.peers > 0);
                    if (live.peers == 0) std::snprintf(buf, sizeof buf, "0 peer");
                    else std::snprintf(buf, sizeof buf, "%d terhubung", int(live.peers));
                } else if (s_->linkEnabled) {
                    activeBadge = true;
                    std::snprintf(buf, sizeof buf, "%.1f BPM", live.linkTempo);
                } else {
                    std::snprintf(buf, sizeof buf, "Nonaktif");
                }
                float badgeW = 118.f;
                Color dotC = (w.id == W_PEERS) ? (activeBadge ? 0x34D399 : 0x64748B)
                                               : (activeBadge ? accent : 0x64748B);
                c.fillRoundRect(r.x, r.y + 1, badgeW, r.h - 2, 12.f, 0x0F1219);
                c.strokeRoundRect(r.x, r.y + 1, badgeW, r.h - 2, 12.f, 1.f,
                                  activeBadge ? mixColor(0x2B3242, dotC, 0.45f) : 0x252C3A, 220);
                c.fillCircle(r.x + 13.f, r.y + r.h * 0.5f, 3.5f, dotC);
                c.textAligned(buf, r.x + 24.f, r.y, badgeW - 30.f, r.h, 12.5f,
                              activeBadge ? 0xF1F5F9 : 0x8B95A7, activeBadge, 0);
                break;
            }
        }
    }

    void drawHelp(Canvas& c, Color accent) const {
        const Color dim = 0x8B95A7;
        if (page == PageAudio) {
            // Callout tips bergaya shadcn
            c.fillRoundRect(216, 254, 482, 74, 10.f, 0x131720);
            c.strokeRoundRect(216, 254, 482, 74, 10.f, 1.f, 0x222836, 210);
            c.fillRoundRect(224, 266, 3.5f, 50.f, 2.f, accent, 190);
            c.textAligned("Tips sumber audio", 240, 263, 440, 18, 12.5f, 0xE2E8F0, true, 0);
            c.textAligned("Audio sistem menangkap apa pun yang diputar komputer (layer Resolume,", 240, 283, 446, 18, 12, dim, false, 0);
            c.textAligned("media player). Input memakai mic atau line in.", 240, 301, 446, 18, 12, dim, false, 0);
        } else if (page == PageLink) {
            c.fillRoundRect(216, 366, 482, 76, 10.f, 0x131720);
            c.strokeRoundRect(216, 366, 482, 76, 10.f, 1.f, 0x222836, 210);
            c.fillRoundRect(224, 376, 3.5f, 56.f, 2.f, accent, 190);
            c.textAligned("Aktifkan Ableton Link di Resolume agar tempo mengikuti audio.", 240, 373, 446, 18, 12, dim, false, 0);
            c.textAligned("Sinkron fase memindahkan grid beat semua peer; nyalakan bila perlu.", 240, 393, 446, 18, 12, dim, false, 0);
            c.textAligned("Quantum Auto = sama dengan beat per bar.", 240, 413, 446, 18, 12, dim, false, 0);
        } else {
            // Kartu Pintasan Keyboard di bagian bawah halaman Tampilan
            c.fillRoundRect(216, 286, 482, 152, 12.f, 0x131720);
            c.strokeRoundRect(216, 286, 482, 152, 12.f, 1.f, 0x222836, 210);
            c.textAligned("PINTASAN KEYBOARD", 234, 298, 220, 18, 11, 0x64748B, true, 0);

            struct KeyTip { const char* key; const char* desc; };
            static const KeyTip tips[8] = {
                { "T", "Tap tempo" },       { "R", "Resync bar" },
                { "A", "Mode auto" },       { "H / D", "Half / Double" },
                { "P", "Sinkron fase" },    { "I", "Audio / Input" },
                { "S", "Pengaturan" },      { "+ / -", "Beat per bar" },
            };
            for (int i = 0; i < 8; ++i) {
                int col = i % 2, row = i / 2;
                float bx = 234.f + float(col) * 232.f;
                float by = 322.f + float(row) * 27.f;
                float kw = (i == 3 || i == 7) ? 46.f : 28.f;
                c.fillRoundRect(bx, by, kw, 21.f, 5.f, 0x1D222E);
                c.strokeRoundRect(bx, by, kw, 21.f, 5.f, 1.f, 0x333B4D, 230);
                c.textAligned(tips[i].key, bx, by, kw, 21.f, 11, 0xE2E8F0, true, 1);
                c.textAligned(tips[i].desc, bx + kw + 10.f, by, 150.f, 21.f, 12, 0x94A3B8, false, 0);
            }
        }
    }
};

}  // namespace sui
}  // namespace pulse
