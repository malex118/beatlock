// LinkBridge.h - jembatan dari BeatEngine ke sesi Ableton Link (portabel, tanpa Windows API).
//
// Tempo: setiap tempo engine berubah, tempo sesi Link diubah. Resolume (dan aplikasi Link
// lain) yang bergabung di sesi ikut.
// Fase: bila syncPhase aktif, posisi beat dalam bar di sesi Link dipaksa sama dengan posisi
// beat di audio (downbeat audio = beat 1 di Link). Ini memakai forceBeatAtTime, yang memindah
// grid untuk semua peer, jadi hanya dilakukan sekali saat terkunci, saat Resync, dan bila
// melenceng lama.
#pragma once

#include <ableton/Link.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>

#include "BeatEngine.h"

namespace pulse {

class LinkBridge {
public:
    struct Config {
        bool   syncPhase = false;  // paksa fase bar Link mengikuti audio
        double quantum   = 0.0;    // 0 = pakai beat per bar dari engine
        double offsetMs  = 0.0;    // positif = Link dimajukan (kompensasi latensi)
    };

    explicit LinkBridge(double initialBpm = 120.0) : link_(initialBpm) { link_.enable(true); }
    ~LinkBridge() { link_.enable(false); }

    Config& config() { return cfg_; }

    void setEnabled(bool on) {
        if (on == enabled_) return;
        enabled_ = on;
        link_.enable(on);
        aligned_ = false;
        haveTempo_ = false;
    }
    bool enabled() const { return enabled_; }

    // Paksa penyelarasan fase pada update berikutnya (mis. setelah tombol Resync).
    void requestPhaseAlign() { forceNext_ = true; }

    std::size_t peers() const { return link_.numPeers(); }
    double linkTempo() const { return link_.captureAppSessionState().tempo(); }
    double phaseErrorBeats() const { return err_; }
    // Fase sesi Link saat ini (0..quantum), untuk tampilan dan tes.
    double linkPhaseNow(double quantum) const {
        return link_.captureAppSessionState().phaseAtTime(link_.clock().micros(), quantum);
    }
    bool   phaseAligned() const { return aligned_; }

    // Panggil kira-kira 50 kali per detik dengan state terbaru dari engine.
    void update(const BeatState& s) {
        using namespace std::chrono;
        const microseconds now = link_.clock().micros();

        if (!enabled_ || !s.locked || s.bpm < 20.0) {
            aligned_ = false;
            haveTempo_ = false;
            return;
        }

        // ---- tempo ----
        const double bpm = std::max(20.0, std::min(999.0, s.bpm));
        const bool tempoChanged = !haveTempo_ || std::fabs(bpm - sentBpm_) > kTempoDeadband;
        if (tempoChanged && (!haveTempo_ || now - lastTempoAt_ > milliseconds(500))) {
            auto st = link_.captureAppSessionState();
            st.setTempo(bpm, now);
            link_.commitAppSessionState(st);
            sentBpm_ = bpm;
            lastTempoAt_ = now;
            haveTempo_ = true;
        }

        if (!cfg_.syncPhase) {
            aligned_ = false;
            return;
        }

        // ---- fase ----
        const double q = cfg_.quantum > 0.0 ? cfg_.quantum : double(std::max(1, s.beatsPerBar));
        const double offBeats = cfg_.offsetMs / 1000.0 * (bpm / 60.0);
        const double pos = wrap(double(s.beatInBar) + s.beatPhase + offBeats, q);

        auto st = link_.captureAppSessionState();
        err_ = wrapSigned(pos - st.phaseAtTime(now, q), q);

        const bool off = std::fabs(err_) > kPhaseTolerance;
        if (off) {
            if (offSince_.count() == 0) offSince_ = now;
        } else {
            offSince_ = microseconds(0);
        }
        const bool driftedLong = off && (now - offSince_ > seconds(2)) && (now - lastForceAt_ > seconds(5));
        const bool first = !aligned_;

        if (first || forceNext_ || driftedLong) {
            const double curBeat = st.beatAtTime(now, q);
            const double base = std::floor(curBeat / q) * q;
            st.forceBeatAtTime(base + pos, now, q);
            link_.commitAppSessionState(st);
            lastForceAt_ = now;
            offSince_ = microseconds(0);
            forceNext_ = false;
            aligned_ = true;
            err_ = 0.0;
        }
    }

private:
    static constexpr double kTempoDeadband  = 0.10;  // BPM
    static constexpr double kPhaseTolerance = 0.12;  // beat

    static double wrap(double x, double q) {
        double r = std::fmod(x, q);
        return r < 0 ? r + q : r;
    }
    static double wrapSigned(double x, double q) {
        double r = wrap(x + q * 0.5, q) - q * 0.5;
        return r;
    }

    ableton::Link link_;
    bool   enabled_ = true;
    Config cfg_;
    bool   haveTempo_ = false;
    double sentBpm_ = 0.0;
    std::chrono::microseconds lastTempoAt_{0};
    bool   aligned_ = false;
    bool   forceNext_ = false;
    double err_ = 0.0;
    std::chrono::microseconds offSince_{0};
    std::chrono::microseconds lastForceAt_{0};
};

}  // namespace pulse
