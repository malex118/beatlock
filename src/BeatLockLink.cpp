// BeatLockLink.cpp - aplikasi jendela Windows: dengar audio, cari BPM dan downbeat, kirim ke
// sesi Ableton Link. Resolume (Link aktif) mengikuti tempo, dan bila "Sinkron fase" aktif,
// juga posisi bar.
//
// Jendela utama: layar BPM, titik beat, tombol HALF / TAP / DOUBLE, bingkai berwarna yang
// menyala bergantian mengikuti beat. Klik kanan atau tombol S membuka Pengaturan (sumber
// audio, gain, Link, tampilan). Pengaturan tersimpan di %APPDATA%\BeatLock\settings.ini.
//
// Opsi baris perintah (menimpa pengaturan tersimpan untuk sesi ini):
//   --input  --phase  --beats N  --quantum N  --offset MS  --color HEX  --noedge
//
// Tombol: T tap | R resync | A auto | H half | D double | P phase | I input/loopback |
//         S pengaturan | + / - beat per bar

// Header Windows harus masuk lebih dulu (winsock2 sebelum windows.h) dan tanpa
// WIN32_LEAN_AND_MEAN / NOUSER.
#ifdef WIN32_LEAN_AND_MEAN
#undef WIN32_LEAN_AND_MEAN
#endif
#ifdef NOUSER
#undef NOUSER
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

#include <algorithm>
using std::min;
using std::max;
#include <gdiplus.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "AudioDevices.h"
#include "BeatEngine.h"
#include "LinkBridge.h"
#include "Settings.h"
#include "SettingsUi.h"
#include "UiRender.h"
#include "WasapiCapture.h"

using namespace pulse;

namespace {

// ---- canvas GDI+ -------------------------------------------------------------------------
Gdiplus::Color gc(ui::Color c, uint8_t a = 255) {
    return Gdiplus::Color(a, BYTE((c >> 16) & 255), BYTE((c >> 8) & 255), BYTE(c & 255));
}

void addRoundRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    r = std::max(0.f, std::min(r, std::min(w, h) * 0.5f));
    if (r <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    float d = r * 2.f;
    path.AddArc(x, y, d, d, 180.f, 90.f);
    path.AddArc(x + w - d, y, d, d, 270.f, 90.f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.f, 90.f);
    path.AddArc(x, y + h - d, d, d, 90.f, 90.f);
    path.CloseFigure();
}

// Aktifkan titlebar gelap Windows 10/11 secara dinamis tanpa ketergantungan link dwmapi.lib.
void enableDarkTitleBar(HWND hwnd) {
    if (!hwnd) return;
    HMODULE dwm = LoadLibraryA("dwmapi.dll");
    if (!dwm) return;
    typedef HRESULT(WINAPI* FnDwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = reinterpret_cast<FnDwmSetWindowAttribute>(GetProcAddress(dwm, "DwmSetWindowAttribute"));
    if (fn) {
        BOOL dark = TRUE;
        fn(hwnd, 20, &dark, sizeof(dark));  // DWMWA_USE_IMMERSIVE_DARK_MODE (Win11 / Win10 2004+)
        fn(hwnd, 19, &dark, sizeof(dark));  // fallback Win10 1809-1909
        COLORREF caption = RGB(11, 13, 17); // #0B0D11 senada bingkai luar
        COLORREF border  = RGB(35, 40, 54);
        COLORREF text    = RGB(241, 245, 249);
        fn(hwnd, 35, &caption, sizeof(caption));  // DWMWA_CAPTION_COLOR (Win11)
        fn(hwnd, 34, &border, sizeof(border));    // DWMWA_BORDER_COLOR (Win11)
        fn(hwnd, 36, &text, sizeof(text));        // DWMWA_TEXT_COLOR (Win11)
    }
    FreeLibrary(dwm);
}

class GdiCanvas : public ui::Canvas {
public:
    explicit GdiCanvas(Gdiplus::Graphics& g) : g_(g) {
        g_.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g_.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g_.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    }
    void fillPoly(const ui::Pt* p, int n, ui::Color c) override { fillPolyAlpha(p, n, c, 255); }
    void fillPolyAlpha(const ui::Pt* p, int n, ui::Color c, uint8_t alpha) override {
        if (n <= 0 || alpha == 0) return;
        Gdiplus::SolidBrush b(gc(c, alpha));
        std::vector<Gdiplus::PointF> v(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) v[size_t(i)] = Gdiplus::PointF(p[i].x, p[i].y);
        g_.FillPolygon(&b, v.data(), n);
    }
    void fillCircle(float cx, float cy, float r, ui::Color c) override { fillCircleAlpha(cx, cy, r, c, 255); }
    void fillCircleAlpha(float cx, float cy, float r, ui::Color c, uint8_t alpha) override {
        if (r <= 0.f || alpha == 0) return;
        Gdiplus::SolidBrush b(gc(c, alpha));
        g_.FillEllipse(&b, cx - r, cy - r, 2.f * r, 2.f * r);
    }
    void fillRoundRect(float x, float y, float w, float h, float r, ui::Color c, uint8_t alpha = 255) override {
        if (w <= 0.5f || h <= 0.5f || alpha == 0) return;
        Gdiplus::SolidBrush b(gc(c, alpha));
        if (r <= 0.5f) {
            g_.FillRectangle(&b, x, y, w, h);
            return;
        }
        Gdiplus::GraphicsPath path;
        addRoundRectPath(path, x, y, w, h, r);
        g_.FillPath(&b, &path);
    }
    void strokeRoundRect(float x, float y, float w, float h, float r, float strokeW, ui::Color c,
                         uint8_t alpha = 255) override {
        if (w <= 0.5f || h <= 0.5f || alpha == 0 || strokeW <= 0.f) return;
        Gdiplus::Pen pen(gc(c, alpha), strokeW);
        if (r <= 0.5f) {
            g_.DrawRectangle(&pen, x, y, w, h);
            return;
        }
        Gdiplus::GraphicsPath path;
        addRoundRectPath(path, x, y, w, h, r);
        g_.DrawPath(&pen, &path);
    }
    void fillLinearGrad(float x, float y, float w, float h, float r,
                        ui::Color topC, uint8_t topA, ui::Color botC, uint8_t botA) override {
        if (w <= 0.5f || h <= 0.5f) return;
        Gdiplus::LinearGradientBrush br(Gdiplus::PointF(x, y), Gdiplus::PointF(x, y + h),
                                        gc(topC, topA), gc(botC, botA));
        br.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        if (r <= 0.5f) {
            g_.FillRectangle(&br, x, y, w, h);
            return;
        }
        Gdiplus::GraphicsPath path;
        addRoundRectPath(path, x, y, w, h, r);
        g_.FillPath(&br, &path);
    }
    void drawLine(float x0, float y0, float x1, float y1, float strokeW, ui::Color c, uint8_t alpha = 255) override {
        if (alpha == 0 || strokeW <= 0.f) return;
        Gdiplus::Pen pen(gc(c, alpha), strokeW);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        g_.DrawLine(&pen, x0, y0, x1, y1);
    }
    void textAligned(const char* s, float x, float y, float w, float h, float px, ui::Color c, bool bold,
                     int align) override {
        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font font(&ff, px, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sf(Gdiplus::StringFormatFlagsNoWrap);
        sf.SetAlignment(align == 0 ? Gdiplus::StringAlignmentNear
                                   : (align == 2 ? Gdiplus::StringAlignmentFar : Gdiplus::StringAlignmentCenter));
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::SolidBrush b(gc(c));
        std::wstring ws = widenAscii(s);
        g_.DrawString(ws.c_str(), -1, &font, Gdiplus::RectF(x, y, w, h), &sf, &b);
    }

private:
    // Teks UI berupa UTF-8 (nama perangkat bisa berisi karakter non-ASCII).
    static std::wstring widenAscii(const char* s) {
        int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
        if (n <= 1) return std::wstring();
        std::wstring w(static_cast<size_t>(n - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
        return w;
    }
    Gdiplus::Graphics& g_;
};

std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return std::wstring();
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

std::string settingsPath() {
    const char* ap = std::getenv("APPDATA");
    std::string dir = ap ? std::string(ap) + "\\BeatLock" : std::string(".");
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\settings.ini";
}

// ---- aplikasi ----------------------------------------------------------------------------
struct App {
    WasapiCapture capture;
    std::mutex mx;
    std::shared_ptr<BeatEngine> engine;
    std::unique_ptr<LinkBridge> bridge;
    Settings set;
    std::unique_ptr<sui::SettingsUi> settingsUi;
    double octave = 1.0;
    float  scale = 1.f;
    HWND   mainWnd = nullptr, setWnd = nullptr;

    std::atomic<float> gainLin{ 1.f };
    std::atomic<float> levelPeak{ 0.f };

    // UI utama
    int   hover = ui::HitNone, pressed = ui::HitNone;
    ULONGLONG tapAt = 0, lastTitle = 0;
    bool  tracking = false;
    BeatState state;

    std::shared_ptr<BeatEngine> get() {
        std::lock_guard<std::mutex> lk(mx);
        return engine;
    }

    void startCapture() {
        capture.start(
            set.sourceKind == 0, widen(set.deviceId),
            [this](double rate) {
                auto e = std::make_shared<BeatEngine>(rate);
                e->setBeatsPerBar(set.beats);
                e->setOctave(octave);
                std::lock_guard<std::mutex> lk(mx);
                engine = e;
            },
            [this](const float* mono, size_t n) {
                auto e = get();
                if (!e) return;
                thread_local std::vector<float> tmp;
                tmp.assign(mono, mono + n);
                const float gn = gainLin.load();
                float pk = 0.f;
                for (float& v : tmp) {
                    v *= gn;
                    float a = std::fabs(v);
                    if (a > pk) pk = a;
                }
                float db = 20.f * std::log10(pk + 1e-9f);
                float fr = std::max(0.f, std::min(1.f, (db + 60.f) / 60.f));
                float cur = levelPeak.load();
                while (fr > cur && !levelPeak.compare_exchange_weak(cur, fr)) {}
                e->process(tmp.data(), n);
            });
    }
    void stopCapture() {
        capture.stop();
        std::lock_guard<std::mutex> lk(mx);
        engine.reset();
    }
};

App g;

enum Cmd : int {
    C_TAP = 1, C_RESYNC, C_AUTO, C_HALF, C_DOUBLE, C_PHASE, C_INPUT, C_TOP, C_EXIT, C_EDGE, C_SETTINGS,
    C_BEATS_BASE = 100, C_COLOR_BASE = 200
};

constexpr float kMiniSize = 248.f;  // sisi jendela utama (piksel logis, sebelum skala DPI)

const char* kColorNames[sui::kNumColors] = { "Cyan", "Magenta", "Hijau", "Oranye", "Merah", "Putih" };

// Terapkan pengaturan yang berubah (old = nilai sebelumnya) ke mesin, Link, dan jendela.
void applySettings(const Settings& old, bool first, bool persist) {
    Settings& s = g.set;
    if (first || old.sourceKind != s.sourceKind || old.deviceId != s.deviceId) {
        g.stopCapture();
        g.startCapture();
    }
    g.gainLin = float(std::pow(10.0, s.gainDb / 20.0));
    g.bridge->setEnabled(s.linkEnabled);
    LinkBridge::Config& c = g.bridge->config();
    c.syncPhase = s.syncPhase;
    c.offsetMs = s.offsetMs;
    c.quantum = double(s.quantum);
    if (first || old.beats != s.beats) {
        if (auto e = g.get()) e->setBeatsPerBar(s.beats);
    }
    if (g.mainWnd && (first || old.topmost != s.topmost))
        SetWindowPos(g.mainWnd, s.topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (persist && !first) s.save(settingsPath());
}

template <class F>
void change(F f) {
    Settings old = g.set;
    f(g.set);
    g.set.clamp();
    applySettings(old, false, true);
    if (g.setWnd) InvalidateRect(g.setWnd, nullptr, FALSE);
}

void refreshDevices() {
    std::vector<sui::DeviceItem> d;
    d.push_back({ 0, std::string(), "Audio sistem (default)" });
    for (const AudioDeviceInfo& x : listAudioDevices(true))
        d.push_back({ 0, narrow(x.id), "Audio sistem: " + narrow(x.name) });
    d.push_back({ 1, std::string(), "Input (default)" });
    for (const AudioDeviceInfo& x : listAudioDevices(false))
        d.push_back({ 1, narrow(x.id), "Input: " + narrow(x.name) });
    g.settingsUi->devices = d;
}

// ---- jendela pengaturan ------------------------------------------------------------------
LRESULT CALLBACK setProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

void openSettings() {
    refreshDevices();
    if (!g.setWnd) {
        RECT r = { 0, 0, int(sui::kW * g.scale + 0.5f), int(sui::kH * g.scale + 0.5f) };
        const DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        AdjustWindowRect(&r, style, FALSE);
        g.setWnd = CreateWindowA("BeatLockSettingsWnd", "BeatLock Link - Pengaturan", style, CW_USEDEFAULT,
                                 CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, g.mainWnd, nullptr,
                                 GetModuleHandle(nullptr), nullptr);
        enableDarkTitleBar(g.setWnd);
    }
    if (!g.setWnd) return;
    ShowWindow(g.setWnd, SW_SHOW);
    SetForegroundWindow(g.setWnd);
    InvalidateRect(g.setWnd, nullptr, FALSE);
}

LRESULT CALLBACK setProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    sui::SettingsUi& ui = *g.settingsUi;
    auto lx = [&](LPARAM l) { return float(GET_X_LPARAM(l)) / g.scale; };
    auto ly = [&](LPARAM l) { return float(GET_Y_LPARAM(l)) / g.scale; };
    switch (msg) {
        case WM_CREATE:
            SetTimer(hwnd, 2, 33, nullptr);
            return 0;
        case WM_TIMER: {
            if (!IsWindowVisible(hwnd)) return 0;
            float peak = g.levelPeak.exchange(0.f);
            ui.live.level = std::max(peak, ui.live.level - 0.04f);
            ui.live.peers = g.bridge->peers();
            ui.live.linkTempo = g.bridge->linkTempo();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left, h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                HDC mem = CreateCompatibleDC(hdc);
                HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ old = SelectObject(mem, bmp);
                {
                    Gdiplus::Graphics gr(mem);
                    GdiCanvas cv(gr);
                    sui::ScaledCanvas sc(cv, float(w) / sui::kW);
                    ui.draw(sc);
                }
                BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old);
                DeleteObject(bmp);
                DeleteDC(mem);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            Settings old = g.set;
            bool ch = ui.mouseDown(lx(lp), ly(lp));
            if (ui.dragging()) SetCapture(hwnd);
            if (ch) applySettings(old, false, !ui.dragging());
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            Settings old = g.set;
            bool ch = ui.mouseMove(lx(lp), ly(lp));
            if (ch) applySettings(old, false, false);  // simpan setelah mouse dilepas
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            bool ended = ui.mouseUp(lx(lp), ly(lp));
            if (GetCapture() == hwnd) ReleaseCapture();
            if (ended) g.set.save(settingsPath());
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &p);
            ui.wheel(float(p.x) / g.scale, float(p.y) / g.scale, GET_WHEEL_DELTA_WPARAM(wp));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);  // jangan hancurkan; buka lagi lewat menu atau tombol S
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, 2);
            return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

// ---- jendela utama -----------------------------------------------------------------------
void applyOctave() {
    if (auto e = g.get()) e->setOctave(g.octave);
}

void doCommand(HWND hwnd, int id) {
    auto e = g.get();
    switch (id) {
        case C_TAP:
            if (e) e->tap();
            g.tapAt = GetTickCount64();
            break;
        case C_RESYNC:
            if (e) e->resync();
            g.bridge->requestPhaseAlign();
            break;
        case C_AUTO:
            if (e) e->releaseManual();
            g.octave = 1.0;
            applyOctave();
            break;
        case C_HALF:
            g.octave = g.octave == 0.5 ? 1.0 : 0.5;
            applyOctave();
            break;
        case C_DOUBLE:
            g.octave = g.octave == 2.0 ? 1.0 : 2.0;
            applyOctave();
            break;
        case C_PHASE: change([](Settings& s) { s.syncPhase = !s.syncPhase; }); break;
        case C_INPUT:
            change([](Settings& s) {
                s.sourceKind = s.sourceKind == 0 ? 1 : 0;
                s.deviceId.clear();
            });
            break;
        case C_TOP: change([](Settings& s) { s.topmost = !s.topmost; }); break;
        case C_EDGE: change([](Settings& s) { s.edgeOn = !s.edgeOn; }); break;
        case C_SETTINGS: openSettings(); break;
        case C_EXIT:
            DestroyWindow(hwnd);
            return;
        default:
            if (id >= C_COLOR_BASE && id < C_COLOR_BASE + sui::kNumColors) {
                const int i = id - C_COLOR_BASE;
                change([i](Settings& s) { s.edgeColor = sui::kSwatch[i]; s.edgeOn = true; });
            } else if (id >= C_BEATS_BASE && id <= C_BEATS_BASE + 8) {
                const int n = id - C_BEATS_BASE;
                change([n](Settings& s) { s.beats = n; });
            }
            break;
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void showMenu(HWND hwnd, int x, int y) {
    const Settings& st = g.set;
    HMENU m = CreatePopupMenu();
    HMENU sub = CreatePopupMenu();
    for (int n = 2; n <= 8; ++n) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%d beat", n);
        AppendMenuA(sub, MF_STRING | (st.beats == n ? MF_CHECKED : 0), UINT_PTR(C_BEATS_BASE + n), buf);
    }
    HMENU col = CreatePopupMenu();
    for (int i = 0; i < sui::kNumColors; ++i)
        AppendMenuA(col, MF_STRING | (st.edgeColor == sui::kSwatch[i] ? MF_CHECKED : 0),
                    UINT_PTR(C_COLOR_BASE + i), kColorNames[i]);
    AppendMenuA(m, MF_STRING, C_SETTINGS, "Pengaturan... (S)");
    AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuA(m, MF_STRING | (st.syncPhase ? MF_CHECKED : 0), C_PHASE, "Sinkron fase bar (P)");
    AppendMenuA(m, MF_STRING, C_RESYNC, "Resync bar sekarang (R)");
    AppendMenuA(m, MF_STRING, C_AUTO, "Auto, lepas tap dan half/double (A)");
    AppendMenuA(m, MF_POPUP, UINT_PTR(sub), "Beat per bar");
    AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuA(m, MF_STRING | (st.edgeOn ? MF_CHECKED : 0), C_EDGE, "Bingkai berwarna");
    AppendMenuA(m, MF_POPUP, UINT_PTR(col), "Warna bingkai");
    AppendMenuA(m, MF_STRING | (st.sourceKind == 1 ? MF_CHECKED : 0), C_INPUT, "Pakai input mic / line in (I)");
    AppendMenuA(m, MF_STRING | (st.topmost ? MF_CHECKED : 0), C_TOP, "Selalu di atas");
    AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuA(m, MF_STRING, C_EXIT, "Keluar");
    POINT pt = { x, y };
    ClientToScreen(hwnd, &pt);
    SetForegroundWindow(hwnd);
    int cmd = int(TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr));
    DestroyMenu(m);  // submenu ikut dihapus
    if (cmd) doCommand(hwnd, cmd);
}

void updateTitle(HWND hwnd) {
    // Judul pendek karena jendelanya mini.
    char t[64];
    if (g.set.linkEnabled) std::snprintf(t, sizeof t, "BeatLock - Link %zu", g.bridge->peers());
    else std::snprintf(t, sizeof t, "BeatLock - Link mati");
    SetWindowTextA(hwnd, t);
}

ui::Model makeModel() {
    const BeatState& s = g.state;
    ui::Model m;
    m.locked = s.locked;
    m.bpm = s.bpm;
    m.beats = g.set.beats;
    m.beatInBar = s.beatInBar;
    m.beatPhase = s.beatPhase;
    m.halfOn = g.octave == 0.5;
    m.doubleOn = g.octave == 2.0;
    m.tapOn = s.manualTempo;
    m.edgeOn = g.set.edgeOn;
    m.edgeColor = g.set.edgeColor;
    m.linkEnabled = g.set.linkEnabled;
    m.linkPeers = int(g.bridge->peers());
    m.phaseSync = g.set.syncPhase;
    m.hover = g.hover;
    m.pressed = g.pressed;
    ULONGLONG dt = GetTickCount64() - g.tapAt;
    m.tapFlash = (g.tapAt && dt < 180) ? 1.f - float(dt) / 180.f : 0.f;
    return m;
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            SetTimer(hwnd, 1, 16, nullptr);
            return 0;

        case WM_TIMER: {
            BeatState s;
            if (auto e = g.get()) s = e->state();
            g.state = s;
            g.bridge->update(s);
            ULONGLONG now = GetTickCount64();
            if (now - g.lastTitle > 500) {
                g.lastTitle = now;
                updateTitle(hwnd);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left, h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                HDC mem = CreateCompatibleDC(hdc);
                HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ old = SelectObject(mem, bmp);
                {
                    Gdiplus::Graphics gr(mem);
                    Gdiplus::SolidBrush bg(Gdiplus::Color(255, 11, 13, 17));
                    gr.FillRectangle(&bg, 0, 0, w, h);
                    GdiCanvas cv(gr);
                    ui::draw(cv, makeModel(), float(w), float(h));
                }
                BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old);
                DeleteObject(bmp);
                DeleteDC(mem);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            RECT rc;
            GetClientRect(hwnd, &rc);
            auto l = ui::layoutFor(float(rc.right), float(rc.bottom));
            g.hover = ui::hitTest(l, float(GET_X_LPARAM(lp)), float(GET_Y_LPARAM(lp)));
            if (!g.tracking) {
                TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&t);
                g.tracking = true;
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g.tracking = false;
            g.hover = ui::HitNone;
            return 0;

        case WM_LBUTTONDOWN: {
            RECT rc;
            GetClientRect(hwnd, &rc);
            auto l = ui::layoutFor(float(rc.right), float(rc.bottom));
            g.pressed = ui::hitTest(l, float(GET_X_LPARAM(lp)), float(GET_Y_LPARAM(lp)));
            if (g.pressed != ui::HitNone) SetCapture(hwnd);
            if (g.pressed == ui::HitTap) doCommand(hwnd, C_TAP);  // tap langsung saat ditekan
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursor(nullptr, g.hover != ui::HitNone ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_LBUTTONUP: {
            RECT rc;
            GetClientRect(hwnd, &rc);
            auto l = ui::layoutFor(float(rc.right), float(rc.bottom));
            int up = ui::hitTest(l, float(GET_X_LPARAM(lp)), float(GET_Y_LPARAM(lp)));
            int was = g.pressed;
            g.pressed = ui::HitNone;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (was == up) {
                if (was == ui::HitHalf) doCommand(hwnd, C_HALF);
                else if (was == ui::HitDouble) doCommand(hwnd, C_DOUBLE);
                else if (was == ui::HitSettings) doCommand(hwnd, C_SETTINGS);
            }
            return 0;
        }

        case WM_RBUTTONUP:
            showMenu(hwnd, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_KEYDOWN: {
            if (lp & (1 << 30)) return 0;  // abaikan auto-repeat
            switch (wp) {
                case 'T': doCommand(hwnd, C_TAP); break;
                case 'R': doCommand(hwnd, C_RESYNC); break;
                case 'A': doCommand(hwnd, C_AUTO); break;
                case 'H': doCommand(hwnd, C_HALF); break;
                case 'D': doCommand(hwnd, C_DOUBLE); break;
                case 'P': doCommand(hwnd, C_PHASE); break;
                case 'I': doCommand(hwnd, C_INPUT); break;
                case 'S': doCommand(hwnd, C_SETTINGS); break;
                case VK_ADD: case VK_OEM_PLUS:
                    doCommand(hwnd, C_BEATS_BASE + std::min(8, g.set.beats + 1)); break;
                case VK_SUBTRACT: case VK_OEM_MINUS:
                    doCommand(hwnd, C_BEATS_BASE + std::max(2, g.set.beats - 1)); break;
                default: break;
            }
            return 0;
        }

        case WM_DESTROY:
            KillTimer(hwnd, 1);
            if (g.setWnd) DestroyWindow(g.setWnd);
            g.setWnd = nullptr;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nShow) {
    SetProcessDPIAware();  // tajam di layar dengan skala tampilan > 100%
    {
        HDC dc = GetDC(nullptr);
        g.scale = float(GetDeviceCaps(dc, LOGPIXELSX)) / 96.f;
        ReleaseDC(nullptr, dc);
        if (g.scale < 1.f) g.scale = 1.f;
    }

    g.bridge.reset(new LinkBridge(120.0));
    g.settingsUi.reset(new sui::SettingsUi(&g.set));
    g.set.load(settingsPath());

    for (int i = 1; i < __argc; ++i) {
        std::string a = __argv[i];
        auto next = [&](double def) { return i + 1 < __argc ? std::atof(__argv[++i]) : def; };
        if (a == "--input") { g.set.sourceKind = 1; g.set.deviceId.clear(); }
        else if (a == "--phase") g.set.syncPhase = true;
        else if (a == "--beats") g.set.beats = int(next(4));
        else if (a == "--quantum") g.set.quantum = int(next(0));
        else if (a == "--offset") g.set.offsetMs = next(0);
        else if (a == "--color" && i + 1 < __argc) g.set.edgeColor = uint32_t(std::strtoul(__argv[++i], nullptr, 16) & 0xFFFFFF);
        else if (a == "--noedge") g.set.edgeOn = false;
        else if (a == "--help" || a == "-h" || a == "/?") {
            MessageBoxA(nullptr,
                        "BeatLockLink.exe [--input] [--phase] [--beats N] [--quantum N] [--offset MS] "
                        "[--color HEX] [--noedge]\n\n"
                        "Klik kanan atau tombol S membuka Pengaturan. Tombol: T tap, R resync, A auto, "
                        "H half, D double, P phase, I input, + / - beat per bar.",
                        "BeatLock Link", MB_OK);
            return 0;
        }
    }
    g.set.clamp();

    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gsi, nullptr);

    WNDCLASSA wc = {};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.lpszClassName = "BeatLockLinkWnd";
    RegisterClassA(&wc);

    WNDCLASSA sw = {};
    sw.lpfnWndProc = setProc;
    sw.hInstance = hInst;
    sw.hCursor = LoadCursor(nullptr, IDC_ARROW);
    sw.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    sw.lpszClassName = "BeatLockSettingsWnd";
    RegisterClassA(&sw);

    // Jendela mini berukuran tetap (tidak bisa diubah ukurannya), sekecil jendela Pulse.
    const int sz = int(kMiniSize * g.scale + 0.5f);
    const DWORD mainStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = { 0, 0, sz, sz };
    AdjustWindowRect(&r, mainStyle, FALSE);
    g.mainWnd = CreateWindowA("BeatLockLinkWnd", "BeatLock", mainStyle, CW_USEDEFAULT,
                              CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, hInst, nullptr);
    if (!g.mainWnd) return 1;
    enableDarkTitleBar(g.mainWnd);

    applySettings(Settings(), true, false);  // mulai tangkap audio dan terapkan pengaturan awal
    ShowWindow(g.mainWnd, nShow);
    UpdateWindow(g.mainWnd);

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    g.stopCapture();
    g.bridge.reset();  // keluar dari sesi Link dengan rapi
    Gdiplus::GdiplusShutdown(gdiToken);
    return 0;
}
