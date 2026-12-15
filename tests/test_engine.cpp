// Uji BeatEngine dengan musik sintetis: kick 4-on-the-floor (downbeat lebih keras),
// snare di beat 2 dan 4, hi-hat di offbeat. Dijalankan: ./test_engine
#include "../src/BeatEngine.h"

#include <cstdio>
#include <cstdlib>
#include <random>

static const double SR = 48000.0;
static std::mt19937 rng(1234);

// bangun lagu: bpm, durasi detik, offset beat pertama (detik), akses downbeat tiap 4 beat
static void addTrack(std::vector<float>& out, double bpm, double seconds, double firstBeat,
                     int downbeatPhase /* beat ke-k % 4 == downbeatPhase adalah downbeat */) {
    size_t start = out.size();
    size_t n = size_t(seconds * SR);
    out.resize(start + n, 0.f);
    double P = 60.0 / bpm;
    std::normal_distribution<float> nd(0.f, 1.f);
    for (int k = 0; (firstBeat + k * P) < seconds; ++k) {
        double t = firstBeat + k * P;
        bool down = (k % 4) == downbeatPhase;
        // kick
        size_t s0 = start + size_t(t * SR);
        float amp = down ? 0.9f : 0.55f;
        float f0 = down ? 48.f : 58.f;
        for (int i = 0; i < int(0.09 * SR) && s0 + i < out.size(); ++i) {
            double tt = i / SR;
            out[s0 + i] += amp * float(std::sin(2 * M_PI * (f0 + 90 * std::exp(-tt * 60)) * tt) * std::exp(-tt * 35));
        }
        // snare di beat 2 dan 4 (k%2==1 relatif downbeat)
        if (((k - downbeatPhase) % 2 + 2) % 2 == 1) {
            for (int i = 0; i < int(0.12 * SR) && s0 + i < out.size(); ++i) {
                double tt = i / SR;
                out[s0 + i] += 0.3f * nd(rng) * float(std::exp(-tt * 28));
            }
        }
        // hi-hat di offbeat
        size_t h0 = start + size_t((t + P / 2) * SR);
        for (int i = 0; i < int(0.03 * SR) && h0 + i < out.size(); ++i) {
            double tt = i / SR;
            out[h0 + i] += 0.12f * nd(rng) * float(std::exp(-tt * 120));
        }
    }
}

static void feed(pulse::BeatEngine& e, const std::vector<float>& a, size_t from, size_t to) {
    for (size_t i = from; i < to; i += 480)  // paket 10 ms seperti WASAPI
        e.process(&a[i], std::min<size_t>(480, to - i));
}

struct Result { double bpm, phaseErrBeats; int beatInBar; bool locked; float tconf, dconf; };

// Bandingkan pada akhir [from,to): fase beat harus sama dgn kebenaran; hitung selisih
static Result check(pulse::BeatEngine& e, double bpm, double firstBeatAbs, double nowSec) {
    auto s = e.state();
    double P = 60.0 / bpm;
    double truthPhase = std::fmod((nowSec - firstBeatAbs) / P, 1.0);
    if (truthPhase < 0) truthPhase += 1.0;
    double err = s.beatPhase - truthPhase;
    err -= std::round(err);
    return {s.bpm, err, s.beatInBar, s.locked, s.tempoConfidence, s.downbeatConfidence};
}

static int failures = 0;
#define EXPECT(cond, msg) do { if (!(cond)) { std::printf("  GAGAL: %s\n", msg); ++failures; } } while (0)

int main() {
    // ---- 1. tempo stabil di berbagai BPM -------------------------------------------
    const double tempos[] = {90, 100, 120, 128, 140, 150, 174};
    for (double bpm : tempos) {
        pulse::BeatEngine e(SR);
        std::vector<float> a;
        double first = 0.31;
        addTrack(a, bpm, 25.0, first, 0);
        // buang offset pertama: beat ke-0 pada t=first = downbeat
        feed(e, a, 0, a.size());
        double nowSec = double(a.size()) / SR;
        Result r = check(e, bpm, first, nowSec);
        // posisi beat sebenarnya
        double P = 60.0 / bpm;
        int kNow = int(std::floor((nowSec - first) / P));
        int truthBar = ((kNow % 4) + 4) % 4;
        std::printf("BPM %.0f -> terdeteksi %.2f | selisih fase %+.3f beat | beatInBar %d (benar %d) | conf %.2f/%.2f\n",
                    bpm, r.bpm, r.phaseErrBeats, r.beatInBar, truthBar, r.tconf, r.dconf);
        EXPECT(r.locked, "tidak lock");
        bool octaveOk = (bpm >= 170) && std::fabs(r.bpm - bpm / 2) < 0.7;  // 174 vs 87: ambigu, HALF/DOUBLE
        EXPECT(std::fabs(r.bpm - bpm) < 0.7 || octaveOk, "BPM meleset > 0.7");
        if (!octaveOk) {
            EXPECT(std::fabs(r.phaseErrBeats) < 0.08, "fase meleset > 0.08 beat");
            EXPECT(r.beatInBar == truthBar, "posisi beat dalam bar salah");
        }
    }

    // ---- 2. ganti lagu: 120 BPM -> 150 BPM dengan fase dan downbeat berbeda -------
    {
        std::vector<float> a;
        addTrack(a, 120, 20.0, 0.10, 0);
        size_t switchAt = a.size();
        addTrack(a, 150, 20.0, 0.27, 2);  // downbeat ada di beat ke-2 (k%4==2)
        // pengecekan: setelah 4 detik dan setelah 12 detik di lagu baru
        double firstAbs = double(switchAt) / SR + 0.27;
        double P = 60.0 / 150;
        for (double after : {6.0, 14.0}) {
            size_t upto = switchAt + size_t(after * SR);
            pulse::BeatEngine e2(SR);  // mesin baru untuk tiap titik uji
            feed(e2, a, 0, upto);
            double nowSec = double(upto) / SR;
            Result r = check(e2, 150, firstAbs, nowSec);
            int kNow = int(std::floor((nowSec - firstAbs) / P));
            int truthBar = (((kNow - 2) % 4) + 4) % 4;
            std::printf("Ganti lagu +%.0fs -> bpm %.2f | fase %+.3f | beatInBar %d (benar %d)\n",
                        after, r.bpm, r.phaseErrBeats, r.beatInBar, truthBar);
            EXPECT(std::fabs(r.bpm - 150) < 1.0, "tidak pindah ke 150 BPM");
            EXPECT(std::fabs(r.phaseErrBeats) < 0.1, "fase salah setelah ganti lagu");
            if (after >= 14.0) EXPECT(r.beatInBar == truthBar, "downbeat salah setelah ganti lagu");
        }
    }

    // ---- 3. HALF / DOUBLE ---------------------------------------------------------
    {
        pulse::BeatEngine e(SR);
        std::vector<float> a;
        addTrack(a, 140, 20.0, 0.2, 0);
        feed(e, a, 0, a.size());
        e.setOctave(0.5);
        auto s = e.state();
        std::printf("HALF dari 140 -> %.2f\n", s.bpm);
        EXPECT(std::fabs(s.bpm - 70) < 1.0, "HALF salah");
        e.setOctave(2.0);
        s = e.state();
        std::printf("DOUBLE dari 140 -> %.2f\n", s.bpm);
        EXPECT(std::fabs(s.bpm - 280) < 2.0, "DOUBLE salah");
    }

    // ---- 4. tap tempo menang atas detektor ----------------------------------------
    {
        pulse::BeatEngine e(SR);
        std::vector<float> a;
        addTrack(a, 128, 12.0, 0.2, 0);
        feed(e, a, 0, a.size());
        // 5 tap pada 100 BPM menggunakan jam sampel engine (umpan sunyi per tap)
        std::vector<float> silence(size_t(0.6 * SR), 0.f);
        for (int i = 0; i < 5; ++i) {
            feed(e, silence, 0, silence.size());
            e.tap();
        }
        auto s = e.state();
        std::printf("Tap tiap 0.6 dtk -> %.2f BPM (harus ~100), manual=%d\n", s.bpm, s.manualTempo);
        EXPECT(std::fabs(s.bpm - 100) < 1.0, "tap tempo salah");
        EXPECT(s.manualTempo, "mode classic tidak aktif");
    }

    std::printf(failures ? "\n%d PENGUJIAN GAGAL\n" : "\nSemua pengujian lulus\n", failures);
    return failures ? 1 : 0;
}
