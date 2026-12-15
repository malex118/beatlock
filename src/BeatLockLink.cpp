// BeatLockLink.cpp - aplikasi Windows (GUI): dengar audio, cari BPM dan downbeat, kirim ke
// sesi Ableton Link. Tampilan: panel tempo gaya LCD tujuh segmen dengan tombol HALF / TAP / DOUBLE.
//
// Pemakaian:  BeatLockLink.exe [--input] [--phase] [--beats N] [--quantum N] [--offset MS]
//   --input     pakai mic / line in (default: audio sistem / loopback)
//   --phase     paksa fase bar Link mengikuti downbeat audio (default: hanya tempo)
//   --beats N   beat per bar, 2..8 (default 4)
//   --quantum N quantum Link (default: sama dengan beat per bar)
//   --offset MS kompensasi latensi, positif = Link dimajukan (default 0)
//
// Mouse : klik HALF / TAP / DOUBLE | klik kanan = menu (Resync, Auto, Phase, Input, Beat per bar ...)
// Tombol: T atau Spasi tap | H half | D double | A auto | R resync bar | P phase on/off |
//         I input/loopback | + / - beat per bar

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
#include <mmdeviceapi.h>
#include <audioclient.h>

#include <algorithm>
using std::min;  // gdiplus.h memakai min/max, sedangkan NOMINMAX mematikan makronya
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

#include "BeatEngine.h"
#include "LinkBridge.h"
#include "WasapiCapture.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace gp = Gdiplus;
using namespace pulse;

namespace {

// Tampilkan baris status redup di atas angka (SYS/MIC, jumlah peer Link, PHASE).
// Ubah ke false bila ingin tampilan persis polos.
constexpr bool kShowStatus = true;

constexpr float kDesign = 354.f;  // ukuran desain (piksel) sebelum skala DPI
constexpr UINT_PTR kTimerId = 1;

// ---------------------------------------------------------------- audio + engine
struct App {
    WasapiCapture capture;
    std::mutex mx;
    std::shared_ptr<BeatEngine> engine;
    bool   useInput = false;
    int    beats = 4;
    double octave = 1.0;

    std::shared_ptr<BeatEngine> get() {
        std::lock_guard<std::mutex> lk(mx);
        return engine;
    }

    void start() {
        capture.start(
            useInput,
            [this](double rate) {
                auto e = std::make_shared<BeatEngine>(rate);
                e->setBeatsPerBar(beats);
                e->setOctave(octave);
                std::lock_guard<std::mutex> lk(mx);
                engine = e;
            },
            [this](const float* mono, size_t n) {
                auto e = get();
                if (e) e->process(mono, n);
            });
    }
    void stop() {
        capture.stop();
        std::lock_guard<std::mutex> lk(mx);
        engine.reset();
    }
};

App*        g_app = nullptr;
LinkBridge* g_bridge = nullptr;
float       g_scale = 1.f;
int         g_hover = -1;    // tombol di bawah kursor (0 HALF, 1 TAP, 2 DOUBLE)
int         g_pressed = -1;
DWORD       g_tapFlashAt = 0;
bool        g_tracking = false;

// ---------------------------------------------------------------- aksi
void actTap()    { if (auto e = g_app->get()) e->tap(); g_tapFlashAt = GetTickCount(); }
void actHalf()   { g_app->octave = g_app->octave == 0.5 ? 1.0 : 0.5; if (auto e = g_app->get()) e->setOctave(g_app->octave); }
void actDouble() { g_app->octave = g_app->octave == 2.0 ? 1.0 : 2.0; if (auto e = g_app->get()) e->setOctave(g_app->octave); }
void actAuto()   { if (auto e = g_app->get()) { e->releaseManual(); e->setOctave(1.0); } g_app->octave = 1.0; }
void actResync() { if (auto e = g_app->get()) e->resync(); g_bridge->requestPhaseAlign(); }
void actPhase()  { g_bridge->config().syncPhase = !g_bridge->config().syncPhase; }
void actInput()  { g_app->stop(); g_app->useInput = !g_app->useInput; g_app->start(); }
void actBeats(int n) {
    g_app->beats = std::max(2, std::min(8, n));
    if (auto e = g_app->get()) e->setBeatsPerBar(g_app->beats);
}

// ---------------------------------------------------------------- tata letak (satuan desain)
const gp::RectF kLcd   (55.f,  55.f, 244.f, 117.f);
const gp::RectF kBeats (59.f, 177.f, 234.f,  70.f);
const gp::RectF kBtn[3] = {
    gp::RectF( 59.f, 255.f,  71.f, 40.f),   // HALF
    gp::RectF(130.f, 255.f,  92.f, 40.f),   // TAP
    gp::RectF(222.f, 255.f,  71.f, 40.f),   // DOUBLE
};
const wchar_t* kBtnText[3] = { L"HALF", L"TAP", L"DOUBLE" };

int hitButton(int px, int py) {
    const float x = px / g_scale, y = py / g_scale;
    for (int i = 0; i < 3; ++i)
        if (x >= kBtn[i].X && x < kBtn[i].X + kBtn[i].Width && y >= kBtn[i].Y && y < kBtn[i].Y + kBtn[i].Height)
            return i;
    return -1;
}

// ---------------------------------------------------------------- LCD tujuh segmen
// bit: a=0 atas, b=1 kanan atas, c=2 kanan bawah, d=3 bawah, e=4 kiri bawah, f=5 kiri atas, g=6 tengah
const unsigned char kDigitMask[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
};

void drawSegment(gp::Graphics& g, gp::SolidBrush& br, int seg, float x, float y, float W, float H, float T,
                 float shear) {
    const float h = T / 2.f, gap = T * 0.12f;
    const float yTop = y + h, yMid = y + H / 2.f, yBot = y + H - h, xL = x + h, xR = x + W - h;
    const float yRef = y + H;  // dasar digit tetap lurus; bagian atas miring ke kanan
    auto P = [&](float px, float py) { return gp::PointF(px + (yRef - py) * shear, py); };

    gp::PointF pts[6];
    if (seg == 0 || seg == 6 || seg == 3) {  // horizontal
        const float yc = seg == 0 ? yTop : seg == 6 ? yMid : yBot;
        const float x0 = xL + gap, x1 = xR - gap;
        pts[0] = P(x0, yc);         pts[1] = P(x0 + h, yc - h); pts[2] = P(x1 - h, yc - h);
        pts[3] = P(x1, yc);         pts[4] = P(x1 - h, yc + h); pts[5] = P(x0 + h, yc + h);
    } else {                                  // vertikal
        const float xc = (seg == 1 || seg == 2) ? xR : xL;
        const bool upper = (seg == 1 || seg == 5);
        const float y0 = (upper ? yTop : yMid) + gap, y1 = (upper ? yMid : yBot) - gap;
        pts[0] = P(xc, y0);         pts[1] = P(xc + h, y0 + h); pts[2] = P(xc + h, y1 - h);
        pts[3] = P(xc, y1);         pts[4] = P(xc - h, y1 - h); pts[5] = P(xc - h, y0 + h);
    }
    g.FillPolygon(&br, pts, 6);
}

// d: 0..9, atau -1 = kosong, -2 = strip (---)
void drawDigit(gp::Graphics& g, gp::SolidBrush& br, int d, float x, float y, float W, float H, float T,
               float shear) {
    unsigned mask = 0;
    if (d >= 0 && d <= 9) mask = kDigitMask[d];
    else if (d == -2) mask = 0x40;
    for (int s = 0; s < 7; ++s)
        if (mask & (1u << s)) drawSegment(g, br, s, x, y, W, H, T, shear);
}

void drawBpm(gp::Graphics& g, const BeatState& s) {
    gp::SolidBrush br(gp::Color(255, 244, 244, 244));
    const float shear = 0.09f;
    const float top = 88.f;
    const float bigW = 44.f, bigH = 78.f, bigT = 9.5f, pitch = 54.f, x0 = 86.f;
    const float smW = 22.f, smH = 38.f, smT = 5.f;

    int dig[3] = { -2, -2, -2 };
    int dec = -2;
    if (s.locked && s.bpm >= 20.0) {
        int tenths = int(std::lround(std::min(999.9, s.bpm) * 10.0));
        const int ints = tenths / 10;
        dec = tenths % 10;
        dig[0] = ints >= 100 ? ints / 100 : -1;
        dig[1] = ints >= 10 ? (ints / 10) % 10 : -1;
        dig[2] = ints % 10;
    }
    for (int i = 0; i < 3; ++i) drawDigit(g, br, dig[i], x0 + pitch * i, top, bigW, bigH, bigT, shear);

    const float dotX = x0 + pitch * 2 + bigW + 6.f;   // titik desimal
    g.FillRectangle(&br, dotX, top + bigH - 9.f, 9.f, 9.f);
    drawDigit(g, br, dec, dotX + 14.f, top + bigH - smH, smW, smH, smT, shear);
}

void drawBeatDots(gp::Graphics& g, const BeatState& s) {
    const int n = std::max(2, std::min(8, s.beatsPerBar));
    const float spacing = 17.7f, cy = kBeats.Y + kBeats.Height / 2.f;
    const float cx0 = kBeats.X + kBeats.Width / 2.f - spacing * (n - 1) / 2.f;
    gp::SolidBrush dim(gp::Color(255, 176, 176, 176)), hot(gp::Color(255, 250, 250, 250));
    for (int i = 0; i < n; ++i) {
        const float cx = cx0 + spacing * i;
        const bool on = s.locked && i == s.beatInBar;
        float r = 1.9f;
        if (on) r = 4.6f + 1.8f * float(1.0 - std::min(1.0, std::max(0.0, s.beatPhase)));
        g.FillEllipse(on ? &hot : &dim, cx - r, cy - r, 2 * r, 2 * r);
    }
}

void drawButtons(gp::Graphics& g) {
    gp::FontFamily fam(L"Segoe UI");
    gp::Font font(&fam, 11.5f, gp::FontStyleRegular, gp::UnitPixel);
    gp::StringFormat fmt;
    fmt.SetAlignment(gp::StringAlignmentCenter);
    fmt.SetLineAlignment(gp::StringAlignmentCenter);

    const bool flash = GetTickCount() - g_tapFlashAt < 120;
    for (int i = 0; i < 3; ++i) {
        int base = 72;
        if (i == g_hover) base += 9;
        if (i == g_pressed || (i == 1 && flash)) base -= 12;
        const bool active = (i == 0 && g_app->octave == 0.5) || (i == 2 && g_app->octave == 2.0);
        if (active) base += 10;
        gp::SolidBrush bg(gp::Color(255, base, base, base));
        g.FillRectangle(&bg, kBtn[i]);
        gp::SolidBrush edge(gp::Color(255, 90, 90, 90));
        g.FillRectangle(&edge, kBtn[i].X, kBtn[i].Y, kBtn[i].Width, 1.f);

        const int tc = (i == 1 || active) ? 240 : 140;
        gp::SolidBrush tx(gp::Color(255, tc, tc, tc));
        g.DrawString(kBtnText[i], -1, &font, kBtn[i], &fmt, &tx);
        if (i > 0) {
            gp::SolidBrush sep(gp::Color(255, 58, 58, 58));
            g.FillRectangle(&sep, kBtn[i].X, kBtn[i].Y + 1.f, 1.f, kBtn[i].Height - 1.f);
        }
    }
}

void drawStatus(gp::Graphics& g) {
    gp::FontFamily fam(L"Segoe UI");
    gp::Font font(&fam, 9.f, gp::FontStyleRegular, gp::UnitPixel);
    gp::SolidBrush br(gp::Color(255, 96, 96, 96));
    wchar_t left[64];
    std::swprintf(left, 64, L"%s  \u00B7  LINK %u", g_app->useInput ? L"MIC" : L"SYS", unsigned(g_bridge->peers()));
    g.DrawString(left, -1, &font, gp::PointF(kLcd.X + 10.f, kLcd.Y + 7.f), &br);
    if (g_bridge->config().syncPhase) {
        gp::StringFormat right;
        right.SetAlignment(gp::StringAlignmentFar);
        g.DrawString(g_bridge->phaseAligned() ? L"PHASE \u00B7 SEJAJAR" : L"PHASE", -1, &font,
                     gp::RectF(kLcd.X, kLcd.Y + 7.f, kLcd.Width - 10.f, 14.f), &right, &br);
    }
}

void paintAll(HDC hdc, int w, int h) {
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        gp::Graphics g(mem);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform(g_scale, g_scale);

        BeatState s;
        if (auto e = g_app->get()) s = e->state();

        // dasar + bevel
        gp::SolidBrush base(gp::Color(255, 46, 46, 46));
        g.FillRectangle(&base, -1.f, -1.f, kDesign + 2.f, kDesign + 2.f);
        const float o = 0.f, O = kDesign, i0 = 48.f, i1 = kDesign - 48.f;
        gp::SolidBrush top(gp::Color(255, 52, 52, 52)), left(gp::Color(255, 40, 40, 40)),
                       right(gp::Color(255, 64, 64, 64)), bottom(gp::Color(255, 33, 33, 33));
        gp::PointF pt[4] = { {o, o}, {O, o}, {i1, i0}, {i0, i0} };            g.FillPolygon(&top, pt, 4);
        gp::PointF pl[4] = { {o, o}, {i0, i0}, {i0, i1}, {o, O} };            g.FillPolygon(&left, pl, 4);
        gp::PointF pr[4] = { {O, o}, {O, O}, {i1, i1}, {i1, i0} };            g.FillPolygon(&right, pr, 4);
        gp::PointF pb[4] = { {o, O}, {i0, i1}, {i1, i1}, {O, O} };            g.FillPolygon(&bottom, pb, 4);

        // layar LCD
        gp::SolidBrush lcd(gp::Color(255, 28, 28, 28));
        g.FillRectangle(&lcd, kLcd);
        if (kShowStatus) drawStatus(g);
        drawBpm(g, s);

        // panel beat
        gp::SolidBrush panel(gp::Color(255, 62, 62, 62)), lip(gp::Color(255, 96, 96, 96));
        g.FillRectangle(&panel, kBeats);
        g.FillRectangle(&lip, kBeats.X, kBeats.Y, kBeats.Width, 3.f);
        drawBeatDots(g, s);

        drawButtons(g);
    }
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

// ---------------------------------------------------------------- menu klik kanan
enum { ID_RESYNC = 1, ID_AUTO, ID_PHASE, ID_INPUT, ID_TOP, ID_QUIT, ID_BEATS = 100 };

void showMenu(HWND hwnd, int sx, int sy) {
    HMENU m = CreatePopupMenu();
    HMENU beats = CreatePopupMenu();
    for (int n = 2; n <= 8; ++n) {
        wchar_t t[16];
        std::swprintf(t, 16, L"%d beat", n);
        AppendMenuW(beats, MF_STRING | (g_app->beats == n ? MF_CHECKED : 0), ID_BEATS + n, t);
    }
    AppendMenuW(m, MF_STRING, ID_RESYNC, L"Resync bar\tR");
    AppendMenuW(m, MF_STRING, ID_AUTO, L"Auto (lepas tap, resync, half/double)\tA");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_bridge->config().syncPhase ? MF_CHECKED : 0), ID_PHASE, L"Sinkron fase bar ke Link\tP");
    AppendMenuW(m, MF_STRING | (g_app->useInput ? MF_CHECKED : 0), ID_INPUT, L"Pakai mic / line in\tI");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)beats, L"Beat per bar");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    const bool topmost = (GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    AppendMenuW(m, MF_STRING | (topmost ? MF_CHECKED : 0), ID_TOP, L"Selalu di atas");
    AppendMenuW(m, MF_STRING, ID_QUIT, L"Keluar");

    const int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, sx, sy, 0, hwnd, nullptr);
    DestroyMenu(m);  // submenu ikut dihapus
    switch (cmd) {
        case ID_RESYNC: actResync(); break;
        case ID_AUTO:   actAuto(); break;
        case ID_PHASE:  actPhase(); break;
        case ID_INPUT:  actInput(); break;
        case ID_TOP:
            SetWindowPos(hwnd, topmost ? HWND_NOTOPMOST : HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            break;
        case ID_QUIT:   DestroyWindow(hwnd); break;
        default:
            if (cmd > ID_BEATS + 1 && cmd <= ID_BEATS + 8) actBeats(cmd - ID_BEATS);
            break;
    }
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            SetTimer(hwnd, kTimerId, 16, nullptr);
            return 0;

        case WM_TIMER: {
            BeatState s;
            if (auto e = g_app->get()) s = e->state();
            g_bridge->update(s);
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
            paintAll(hdc, rc.right, rc.bottom);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!g_tracking) {
                TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&t);
                g_tracking = true;
            }
            g_hover = hitButton(int(short(LOWORD(lp))), int(short(HIWORD(lp))));
            return 0;
        }
        case WM_MOUSELEAVE:
            g_tracking = false;
            g_hover = -1;
            return 0;

        case WM_LBUTTONDOWN:
            g_pressed = hitButton(int(short(LOWORD(lp))), int(short(HIWORD(lp))));
            if (g_pressed >= 0) SetCapture(hwnd);
            return 0;

        case WM_LBUTTONUP: {
            const int hit = hitButton(int(short(LOWORD(lp))), int(short(HIWORD(lp))));
            const int was = g_pressed;
            g_pressed = -1;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (was >= 0 && hit == was) {
                if (was == 0) actHalf();
                else if (was == 1) actTap();
                else actDouble();
            }
            return 0;
        }

        case WM_RBUTTONUP: {
            POINT p = { int(short(LOWORD(lp))), int(short(HIWORD(lp))) };
            ClientToScreen(hwnd, &p);
            showMenu(hwnd, p.x, p.y);
            return 0;
        }

        case WM_KEYDOWN:
            if (lp & (1 << 30)) return 0;  // abaikan auto-repeat
            switch (wp) {
                case 'T': case VK_SPACE: actTap(); break;
                case 'H': actHalf(); break;
                case 'D': actDouble(); break;
                case 'A': actAuto(); break;
                case 'R': actResync(); break;
                case 'P': actPhase(); break;
                case 'I': actInput(); break;
                case VK_ADD: case VK_OEM_PLUS:  actBeats(g_app->beats + 1); break;
                case VK_SUBTRACT: case VK_OEM_MINUS: actBeats(g_app->beats - 1); break;
                default: break;
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTimerId);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    SetProcessDPIAware();

    App app;
    LinkBridge bridge(120.0);
    g_app = &app;
    g_bridge = &bridge;

    for (int i = 1; i < __argc; ++i) {
        std::string a = __argv[i];
        auto next = [&](double def) { return i + 1 < __argc ? std::atof(__argv[++i]) : def; };
        if (a == "--input") app.useInput = true;
        else if (a == "--phase") bridge.config().syncPhase = true;
        else if (a == "--beats") app.beats = std::max(2, std::min(8, int(next(4))));
        else if (a == "--quantum") bridge.config().quantum = next(0);
        else if (a == "--offset") bridge.config().offsetMs = next(0);
    }

    gp::GdiplusStartupInput gin;
    ULONG_PTR gtoken = 0;
    gp::GdiplusStartup(&gtoken, &gin, nullptr);

    HDC screen = GetDC(nullptr);
    g_scale = std::max(1.f, GetDeviceCaps(screen, LOGPIXELSX) / 96.f);
    ReleaseDC(nullptr, screen);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"BeatLockLinkWnd";
    RegisterClassW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const int side = int(std::lround(kDesign * g_scale));
    RECT rc = { 0, 0, side, side };
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"BeatLock", style, CW_USEDEFAULT, CW_USEDEFAULT,
                                rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;

    // title bar gelap (Windows 10 20H1+ / 11); diabaikan bila tidak tersedia
    if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll")) {
        using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        if (auto fn = reinterpret_cast<SetAttr>(GetProcAddress(dwm, "DwmSetWindowAttribute"))) {
            BOOL on = TRUE;
            fn(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &on, sizeof on);
        }
        FreeLibrary(dwm);
    }

    app.start();
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    app.stop();
    gp::GdiplusShutdown(gtoken);
    return 0;
}
