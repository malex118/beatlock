// BeatLockLink.cpp - aplikasi konsol Windows: dengar audio, cari BPM dan downbeat, kirim ke
// sesi Ableton Link. Resolume (Link aktif) mengikuti tempo, dan bila "Phase" aktif, juga
// posisi bar.
//
// Pemakaian:  BeatLockLink.exe [--input] [--phase] [--beats N] [--quantum N] [--offset MS]
//   --input     pakai mic / line in (default: audio sistem / loopback)
//   --phase     paksa fase bar Link mengikuti downbeat audio (default: hanya tempo)
//   --beats N   beat per bar, 2..8 (default 4)
//   --quantum N quantum Link (default: sama dengan beat per bar)
//   --offset MS kompensasi latensi, positif = Link dimajukan (default 0)
//
// Tombol: Q keluar | T tap | R resync bar | A auto | H half | D double |
//         P phase on/off | I input/loopback | + / - beat per bar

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
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <conio.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

#include "BeatEngine.h"
#include "LinkBridge.h"
#include "WasapiCapture.h"

using namespace pulse;

namespace {

std::atomic<bool> g_run{true};

BOOL WINAPI onCtrl(DWORD) {
    g_run = false;
    return TRUE;
}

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

std::string barBoxes(const BeatState& s) {
    std::string r = "[";
    for (int i = 0; i < s.beatsPerBar; ++i) r += (s.locked && i == s.beatInBar) ? (i == 0 ? 'X' : '#') : '.';
    r += "]";
    return r;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleCtrlHandler(onCtrl, TRUE);

    App app;
    LinkBridge bridge(120.0);
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&](double def) { return i + 1 < argc ? std::atof(argv[++i]) : def; };
        if (a == "--input") app.useInput = true;
        else if (a == "--phase") bridge.config().syncPhase = true;
        else if (a == "--beats") app.beats = std::max(2, std::min(8, int(next(4))));
        else if (a == "--quantum") bridge.config().quantum = next(0);
        else if (a == "--offset") bridge.config().offsetMs = next(0);
        else if (a == "--help" || a == "-h" || a == "/?") {
            std::puts("BeatLockLink.exe [--input] [--phase] [--beats N] [--quantum N] [--offset MS]");
            return 0;
        }
    }

    std::puts("BeatLockLink - audio -> Ableton Link");
    std::puts("Di Resolume: aktifkan Ableton Link di panel tempo (BPM).");
    std::puts("Tombol: Q keluar | T tap | R resync | A auto | H half | D double | P phase | I input | +/- beat per bar\n");

    app.start();

    int tick = 0;
    while (g_run) {
        while (_kbhit()) {
            int ch = _getch();
            auto e = app.get();
            switch (ch) {
                case 'q': case 'Q': g_run = false; break;
                case 't': case 'T': if (e) e->tap(); break;
                case 'r': case 'R': if (e) e->resync(); bridge.requestPhaseAlign(); break;
                case 'a': case 'A': if (e) e->releaseManual(); app.octave = 1.0; if (e) e->setOctave(1.0); break;
                case 'h': case 'H': app.octave = app.octave == 0.5 ? 1.0 : 0.5; if (e) e->setOctave(app.octave); break;
                case 'd': case 'D': app.octave = app.octave == 2.0 ? 1.0 : 2.0; if (e) e->setOctave(app.octave); break;
                case 'p': case 'P': bridge.config().syncPhase = !bridge.config().syncPhase; break;
                case 'i': case 'I': app.stop(); app.useInput = !app.useInput; app.start(); break;
                case '+': case '=': app.beats = std::min(8, app.beats + 1); if (e) e->setBeatsPerBar(app.beats); break;
                case '-': case '_': app.beats = std::max(2, app.beats - 1); if (e) e->setBeatsPerBar(app.beats); break;
                default: break;
            }
        }

        BeatState s;
        if (auto e = app.get()) s = e->state();
        bridge.update(s);

        if (++tick % 5 == 0) {  // ~10 kali per detik
            char line[200];
            if (s.locked)
                std::snprintf(line, sizeof line, "\r%s %5.1f BPM %s | Link %5.1f BPM, %zu peer | phase %s%s | %s   ",
                              barBoxes(s).c_str(), s.bpm, s.manualTempo ? "(tap)" : "     ",
                              bridge.linkTempo(), bridge.peers(), bridge.config().syncPhase ? "ON " : "off",
                              bridge.config().syncPhase && bridge.phaseAligned() ? " sejajar" : "",
                              app.useInput ? "input" : "loopback");
            else
                std::snprintf(line, sizeof line, "\r[mencari tempo ...] Link %5.1f BPM, %zu peer | %s            ",
                              bridge.linkTempo(), bridge.peers(), app.useInput ? "input" : "loopback");
            std::fputs(line, stdout);
            std::fflush(stdout);
        }
        Sleep(20);
    }

    std::puts("\nKeluar ...");
    app.stop();
    return 0;
}
