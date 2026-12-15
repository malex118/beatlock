// BeatEngine.h - deteksi BPM + downbeat dari audio mono, header-only, tanpa dependensi.
//
// Alur:  audio -> FFT -> onset (spectral flux) + energi bass -> autokorelasi (tempo kasar)
//        -> pencarian (periode, fase) halus -> grid beat yang dijaga -> hitung kick per
//        posisi bar -> downbeat.
//
// Thread-safety: process() dipanggil dari thread audio, state()/tap()/resync() dari thread lain.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace pulse {

struct BeatState {
    bool     locked             = false;  // tempo sudah ditemukan
    double   bpm                = 0.0;    // tempo keluaran (sudah HALF/DOUBLE)
    double   beatPhase          = 0.0;    // 0..1 di dalam beat
    int      beatInBar          = 0;      // 0 = downbeat
    int      beatsPerBar        = 4;
    double   barPhase           = 0.0;    // 0..1 di dalam bar
    float    tempoConfidence    = 0.f;    // 0..1
    float    downbeatConfidence = 0.f;    // 0..1
    float    level              = 0.f;    // RMS kasar 0..1
    uint64_t beatCount          = 0;      // naik 1 setiap beat
    bool     manualTempo        = false;  // tempo dari tap (mode classic)
    bool     downbeatPinned     = false;  // downbeat dari resync
};

class BeatEngine {
public:
    static constexpr int kFft  = 2048;
    static constexpr int kHop  = 512;
    static constexpr int kHist = 2048;  // frame riwayat (~11 detik)

    // Pergeseran waktu konstan (satuan frame) antara puncak onset dan waktu audio nyata.
    // Dikalibrasi lewat tests/test_engine.cpp.
    static constexpr double kPhaseShiftFrames = 0.0;

    explicit BeatEngine(double sampleRate) : sr_(sampleRate) {
        fps_ = sr_ / kHop;
        win_.resize(kFft);
        for (int i = 0; i < kFft; ++i)
            win_[i] = 0.5f * (1.f - std::cos(2.0 * M_PI * i / (kFft - 1)));
        re_.assign(kFft, 0.f);
        im_.assign(kFft, 0.f);
        prevLog_.assign(kFft / 2 + 1, 0.f);
        buildFftTables();
        comb_.assign(kHist, 0.f);
        low_.assign(kHist, 0.f);
        lowLin_.assign(kHist, 0.f);
        prevMag_.assign(kFft / 2 + 1, 0.f);
        double binHz = sr_ / kFft;
        binLoAll_  = std::max(1, int(40.0 / binHz));
        binHiAll_  = std::min(kFft / 2, int(10000.0 / binHz));
        binLoLow_  = std::max(1, int(30.0 / binHz));
        binHiLow_  = std::max(binLoLow_ + 1, int(160.0 / binHz));
        analysisEvery_ = std::max(1, int(0.2 * fps_));
        winFrames_     = std::min(kHist - 8, int(8.0 * fps_));
        acc_.assign(beatsPerBar_, 0.0);
        visits_.assign(beatsPerBar_, 0);
    }

    // ---- audio thread -------------------------------------------------------------
    void process(const float* mono, size_t n) {
        std::lock_guard<std::mutex> lk(m_);
        fifo_.insert(fifo_.end(), mono, mono + n);
        samples_ += n;
        while (fifo_.size() - readPos_ >= size_t(kFft)) {
            frame(&fifo_[readPos_]);
            readPos_ += kHop;
        }
        if (readPos_ > 16384) {
            fifo_.erase(fifo_.begin(), fifo_.begin() + readPos_);
            readPos_ = 0;
        }
    }

    // ---- kontrol ------------------------------------------------------------------
    // Tap tempo. Tap selalu menang atas detektor; sesudahnya mode classic aktif:
    // BPM hanya boleh bergerak +-10 dari hasil tap, downbeat tidak digeser sendiri.
    void tap() {
        std::lock_guard<std::mutex> lk(m_);
        double now = nowFrames();
        if (!taps_.empty() && (now - taps_.back()) / fps_ > 2.0) taps_.clear();
        taps_.push_back(now);
        if (taps_.size() > 5) taps_.erase(taps_.begin());
        if (taps_.size() >= 2) {
            double interval = (taps_.back() - taps_.front()) / double(taps_.size() - 1);  // frame
            double bpmOut = 60.0 * fps_ / interval;
            if (bpmOut >= 30.0 && bpmOut <= 400.0) {
                manualBpm_ = bpmOut;
                bpmDet_    = bpmOut / outMul_;
                pd_        = 60.0 * fps_ / bpmDet_;
                // fase: tap terakhir adalah beat
                anchorT_ = now;
                jBase_   = nearestBeatAfterRebaseless(now);
                if (!locked_) { initEval(now); }
                locked_ = true;
            }
        }
    }

    // Tandai posisi sekarang sebagai downbeat (beat 1). Dipin sampai release/track change.
    void resync() {
        std::lock_guard<std::mutex> lk(m_);
        if (!locked_) return;
        double now = nowFrames();
        int64_t nearest = jBase_ + int64_t(std::llround((now - anchorT_) / pOut()));
        dbClass_ = posMod(nearest, beatsPerBar_);
        dbPinned_ = true;
        for (int i = 0; i < beatsPerBar_; ++i) acc_[i] = 0.0;
        acc_[dbClass_] = 1.0;
        for (int i = 0; i < beatsPerBar_; ++i) visits_[i] = 2;
    }

    void releaseManual() {  // kembali ke deteksi otomatis penuh
        std::lock_guard<std::mutex> lk(m_);
        manualBpm_ = 0.0;
        dbPinned_  = false;
        taps_.clear();
    }

    // mult: 0.5 = HALF, 1 = normal, 2 = DOUBLE
    void setOctave(double mult) {
        std::lock_guard<std::mutex> lk(m_);
        if (mult != 0.5 && mult != 1.0 && mult != 2.0) return;
        if (mult == outMul_) return;
        if (manualBpm_ > 0.0) manualBpm_ = manualBpm_ / outMul_ * mult;
        outMul_ = mult;
        resetAcc();
    }

    void setBeatsPerBar(int n) {
        std::lock_guard<std::mutex> lk(m_);
        n = std::max(2, std::min(12, n));
        if (n == beatsPerBar_) return;
        beatsPerBar_ = n;
        acc_.assign(n, 0.0);
        visits_.assign(n, 0);
        dbClass_ = 0;
    }

    BeatState state() const {
        std::lock_guard<std::mutex> lk(m_);
        BeatState s;
        s.level = float(std::min(1.0, level_ * 4.0));
        s.beatsPerBar = beatsPerBar_;
        s.manualTempo = manualBpm_ > 0.0;
        s.downbeatPinned = dbPinned_;
        s.tempoConfidence = tempoConf_;
        if (!locked_) return s;
        double now = nowFrames();
        double po = pOut();
        double x = (now - anchorT_) / po;
        int64_t n = jBase_ + int64_t(std::floor(x));
        s.locked = true;
        s.bpm = bpmDet_ * outMul_;
        s.beatPhase = x - std::floor(x);
        s.beatInBar = int(posMod(n - dbClass_, beatsPerBar_));
        s.barPhase = (s.beatInBar + s.beatPhase) / beatsPerBar_;
        s.beatCount = uint64_t(std::max<int64_t>(0, n));
        s.downbeatConfidence = dbPinned_ ? 1.f : dbConf_;
        return s;
    }

private:
    // ---- FFT radix-2 --------------------------------------------------------------
    void buildFftTables() {
        cosT_.resize(kFft / 2);
        sinT_.resize(kFft / 2);
        for (int i = 0; i < kFft / 2; ++i) {
            cosT_[i] = std::cos(2.0 * M_PI * i / kFft);
            sinT_[i] = -std::sin(2.0 * M_PI * i / kFft);
        }
        rev_.resize(kFft);
        int bits = 0;
        while ((1 << bits) < kFft) ++bits;
        for (int i = 0; i < kFft; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev_[i] = r;
        }
    }
    void fft() {
        for (int i = 0; i < kFft; ++i) {
            int j = rev_[i];
            if (j > i) { std::swap(re_[i], re_[j]); std::swap(im_[i], im_[j]); }
        }
        for (int len = 2; len <= kFft; len <<= 1) {
            int half = len >> 1, step = kFft / len;
            for (int i = 0; i < kFft; i += len) {
                for (int k = 0; k < half; ++k) {
                    float wr = cosT_[k * step], wi = sinT_[k * step];
                    int a = i + k, b = a + half;
                    float tr = re_[b] * wr - im_[b] * wi;
                    float ti = re_[b] * wi + im_[b] * wr;
                    re_[b] = re_[a] - tr; im_[b] = im_[a] - ti;
                    re_[a] += tr;         im_[a] += ti;
                }
            }
        }
    }

    // ---- satu frame ---------------------------------------------------------------
    void frame(const float* p) {
        double e = 0.0;
        for (int i = 0; i < kFft; ++i) {
            re_[i] = p[i] * win_[i];
            im_[i] = 0.f;
        }
        for (int i = kFft - kHop; i < kFft; ++i) e += double(p[i]) * p[i];
        fft();
        double rms = std::sqrt(e / kHop);
        level_ = level_ * 0.95 + rms * 0.05;

        double fluxAll = 0.0, fluxLow = 0.0, fluxLowLin = 0.0;
        const float norm = 1.f / (kFft / 4.f);
        for (int k = 1; k <= kFft / 2; ++k) {
            float mag = std::sqrt(re_[k] * re_[k] + im_[k] * im_[k]) * norm;
            float lg = std::log1p(mag * 100.f);
            float d = lg - prevLog_[k];
            prevLog_[k] = lg;
            float dl = mag - prevMag_[k];
            prevMag_[k] = mag;
            if (dl > 0.f && k >= binLoLow_ && k <= binHiLow_) fluxLowLin += dl;
            if (d > 0.f) {
                if (k >= binLoAll_ && k <= binHiAll_) fluxAll += d;
                if (k >= binLoLow_ && k <= binHiLow_) fluxLow += d;
            }
        }
        // buang rata-rata lokal supaya bising stasioner hilang
        meanAll_ = meanAll_ * 0.96 + fluxAll * 0.04;
        meanLow_ = meanLow_ * 0.96 + fluxLow * 0.04;
        double oa = std::max(0.0, fluxAll - meanAll_);
        double ol = std::max(0.0, fluxLow - meanLow_);
        int idx = int(frames_ % kHist);
        low_[idx]  = float(ol);
        meanLowLin_ = meanLowLin_ * 0.96 + fluxLowLin * 0.04;
        lowLin_[idx] = float(std::max(0.0, fluxLowLin - meanLowLin_));
        comb_[idx] = float(oa + 0.5 * ol);
        ++frames_;
        if (frames_ % analysisEvery_ == 0) analyse();
        evaluateBeats();
    }

    // ---- util waktu ---------------------------------------------------------------
    double nowFrames() const {
        return (double(samples_) - kFft / 2.0) / kHop + kPhaseShiftFrames;
    }
    double pOut() const { return pd_ / outMul_; }
    static int64_t posMod(int64_t a, int b) {
        int64_t r = a % b;
        return r < 0 ? r + b : r;
    }
    int64_t nearestBeatAfterRebaseless(double now) {
        // beat terdekat dari anchor lama diganti anchor baru = now; nomor beat tetap menyambung
        int64_t j = jBase_ + int64_t(std::llround((now - anchorT_ + 1e-9) / std::max(1.0, pOut())));
        return j;
    }
    double at(const std::vector<float>& a, double t) const {
        // interpolasi linear pada frame absolut t
        double f = std::floor(t);
        double fr = t - f;
        int64_t i0 = int64_t(f), i1 = i0 + 1;
        auto get = [&](int64_t i) -> double {
            if (i < 0 || i >= int64_t(frames_) || i < int64_t(frames_) - kHist + 1) return 0.0;
            return a[size_t(i % kHist)];
        };
        return get(i0) * (1.0 - fr) + get(i1) * fr;
    }

    // ---- analisis tempo + fase ----------------------------------------------------
    void analyse() {
        if (level_ < 1e-4) return;  // sunyi: pertahankan grid terakhir
        int n = int(std::min<int64_t>(frames_, winFrames_));
        if (n < int(3.0 * fps_)) return;
        int64_t begin = int64_t(frames_) - n;
        std::vector<double> x(n);
        double mean = 0;
        for (int i = 0; i < n; ++i) { x[i] = comb_[size_t((begin + i) % kHist)]; mean += x[i]; }
        mean /= n;
        for (auto& v : x) v -= mean;
        // audio terbaru lebih berbobot (konstanta waktu 3 dtk) agar ganti lagu cepat terdeteksi
        for (int i = 0; i < n; ++i) x[i] *= std::exp(-double(n - 1 - i) / (3.0 * fps_));

        // autokorelasi untuk 70..190 BPM (+ kelipatan 2 untuk harmonik)
        int lagMin = int(std::floor(fps_ * 60.0 / 190.0));
        int lagMax = int(std::ceil(fps_ * 60.0 / 70.0));
        int maxNeeded = std::min(n / 2, 2 * lagMax + 2);
        std::vector<double> r(maxNeeded + 1, 0.0);
        for (int l = lagMin - 1; l <= maxNeeded; ++l) {
            double s = 0;
            for (int i = l; i < n; ++i) s += x[i] * x[i - l];
            r[l] = s / double(n - l);
        }
        std::vector<double> sc(lagMax + 2, 0.0);
        double best = -1e30, sum = 0; int bestLag = -1, cnt = 0;
        for (int l = lagMin; l <= lagMax; ++l) {
            double v = r[l];
            if (2 * l <= maxNeeded) v += 0.5 * r[2 * l];
            double bpm = 60.0 * fps_ / l;
            // dataran 85..175 BPM; di luar itu turun tajam (oktaf lain tetap bisa dipin HALF/DOUBLE)
            double out = 0.0;
            if (bpm < 85.0)       out = std::log2(85.0 / bpm);
            else if (bpm > 175.0) out = std::log2(bpm / 175.0);
            double w = std::exp(-0.5 * (out / 0.25) * (out / 0.25));
            v *= w;
            sc[l] = v;
            if (v > 0) { sum += v; ++cnt; }
            if (v > best) { best = v; bestLag = l; }
        }
        if (bestLag < 0 || best <= 0 || cnt == 0) return;
        double meanSc = sum / cnt;
        double conf1 = std::max(0.0, std::min(1.0, (best / std::max(meanSc, 1e-12) - 1.3) / 3.0));
        double lagF = bestLag;
        if (bestLag > lagMin && bestLag < lagMax) {  // interpolasi parabola
            double a = sc[bestLag - 1], b = sc[bestLag], c = sc[bestLag + 1];
            double den = a - 2 * b + c;
            if (std::fabs(den) > 1e-15) lagF += 0.5 * (a - c) / den;
        }
        double coarseP = lagF;

        // Pencarian halus (periode, fase) untuk tiap kandidat oktaf (x1, x1/2, x2) dalam 80..175 BPM.
        // Autokorelasi condong ke periode bar (mis. 75 untuk lagu 150), jadi oktaf diputuskan dari
        // bukti: seberapa kuat onset jatuh tepat di grid beat. Pilih yang tercepat yang buktinya
        // masih >= 80% dari yang terbaik.
        struct Fit { double P, o, score, norm, ratio; bool ok; };
        double end = double(frames_ - 1);
        double meanComb = 0;
        for (int i = 0; i < n; ++i) meanComb += comb_[size_t((begin + i) % kHist)];
        meanComb /= n;
        auto fitAround = [&](double coarse) -> Fit {
            Fit f{coarse, 0, -1, 0, 0, false};
            double bpm = 60.0 * fps_ / coarse;
            if (bpm < 80.0 || bpm >= 175.0) return f;
            int K = std::max(3, std::min(12, int((n - 2) / (coarse * 1.03))));
            double wsum = 0;
            for (int k = 0; k < K; ++k) wsum += (1.0 - 0.5 * k / K);
            for (int step = -20; step <= 20; ++step) {
                double P = coarse * (1.0 + step * 0.00125);
                for (double o = 0; o < P; o += 0.25) {
                    double t0 = end - o, sc2 = 0;
                    for (int k = 0; k < K; ++k) sc2 += (1.0 - 0.5 * k / K) * at(comb_, t0 - k * P);
                    if (sc2 > f.score) { f.score = sc2; f.P = P; f.o = o; }
                }
            }
            f.norm  = f.score / wsum;
            f.ratio = f.norm / std::max(1e-12, meanComb);
            f.ok = f.score > 0;
            return f;
        };
        Fit cands[3];
        const double mults[3] = {1.0, 0.5, 2.0};
        double maxNorm = 0;
        for (int i = 0; i < 3; ++i) {
            cands[i] = fitAround(coarseP * mults[i]);
            if (cands[i].ok) maxNorm = std::max(maxNorm, cands[i].norm);
        }
        int pick = -1;
        for (int i = 0; i < 3; ++i) {
            if (!cands[i].ok || cands[i].norm < 0.8 * maxNorm) continue;
            if (pick < 0 || cands[i].P < cands[pick].P) pick = i;  // paling cepat
        }
        if (pick < 0) return;
        double bestP = cands[pick].P, bestO = cands[pick].o;
        double conf2 = std::max(0.0, std::min(1.0, (cands[pick].ratio - 1.5) / 4.0));
        double conf = 0.5 * (conf1 + conf2);
        tempoConf_ = float(tempoConf_ * 0.6 + conf * 0.4);

        double candBpm = 60.0 * fps_ / bestP;
        double candBeatT = end - bestO;  // waktu sebuah beat (frame)
        updateTempoAndPhase(candBpm, candBeatT, conf);
    }

    void updateTempoAndPhase(double cand, double beatT, double conf) {
        constexpr double kMinConf = 0.15;
        bool accepted = false;
        if (manualBpm_ > 0.0) {
            // classic: hanya terima kandidat dalam +-10 BPM dari tap (coba juga oktaf)
            double outBpm = cand * outMul_;
            if (std::fabs(outBpm - manualBpm_) <= 10.0 && conf > kMinConf) {
                bpmDet_ += 0.25 * (cand - bpmDet_);
                pd_ = 60.0 * fps_ / bpmDet_;
                accepted = true;
            }
        } else if (!locked_) {
            if (conf > kMinConf) {
                bpmDet_ = cand;
                pd_ = 60.0 * fps_ / bpmDet_;
                anchorT_ = beatT;
                jBase_ = 0;
                initEval(nowFrames());
                dbClass_ = 0;
                resetAcc();
                locked_ = true;
                miss_ = 0;
                return;
            }
            return;
        } else {
            double rel = std::fabs(cand - bpmDet_) / bpmDet_;
            double ratio = cand / bpmDet_;
            bool octaveFlip = std::fabs(ratio - 2.0) < 0.06 || std::fabs(ratio - 0.5) < 0.03;
            if (rel < 0.03) {
                bpmDet_ += 0.25 * (cand - bpmDet_);
                pd_ = 60.0 * fps_ / bpmDet_;
                miss_ = 0;
                accepted = true;
            } else if (conf > kMinConf) {
                ++miss_;
                int need = octaveFlip ? 8 : 3;  // ganti lagu: cepat; lompat oktaf: lambat
                if (miss_ >= need) {
                    bpmDet_ = cand;
                    pd_ = 60.0 * fps_ / bpmDet_;
                    anchorT_ = beatT;
                    jBase_ = nearestBeatAfterRebaseless(beatT);
                    initEval(nowFrames());
                    miss_ = 0;
                    dbPinned_ = false;       // lagu baru: lepas pin
                    resetAcc();
                    return;
                }
            }
        }
        if (!accepted) return;

        // koreksi fase: beatT dibandingkan dengan grid yang ada
        rebase();
        double po = pOut();
        double e = beatT - anchorT_;
        e -= std::round(e / po) * po;  // dibungkus ke +-po/2 terhadap grid keluaran
        if (std::fabs(e) < 0.2 * po) {
            anchorT_ += 0.25 * e;
            phaseMiss_ = 0;
        } else if (++phaseMiss_ >= 3) {
            anchorT_ += e;
            phaseMiss_ = 0;
            for (auto& a : acc_) a *= 0.3;  // riwayat downbeat tidak lagi sejajar
        }
    }

    void rebase() {  // jaga anchor dalam satu periode dari "sekarang"
        double now = nowFrames();
        double po = pOut();
        int64_t jn = int64_t(std::floor((now - anchorT_) / po));
        if (jn != 0) {
            anchorT_ += jn * po;
            jBase_ += jn;
        }
    }

    void initEval(double now) {
        double po = pOut();
        evalN_ = jBase_ + int64_t(std::floor((now - anchorT_) / po)) + 1;
    }

    void resetAcc() {
        std::fill(acc_.begin(), acc_.end(), 0.0);
        std::fill(visits_.begin(), visits_.end(), 0);
        dbConf_ = 0.f;
    }

    // ---- downbeat: kick terkuat per posisi bar ----------------------------------
    void evaluateBeats() {
        if (!locked_) return;
        double po = pOut();
        double cur = double(frames_ - 1);
        // beat N dievaluasi 2 frame setelah waktunya agar datanya sudah ada
        for (int guard = 0; guard < 8; ++guard) {
            double tN = anchorT_ + double(evalN_ - jBase_) * po;
            if (tN + 2.0 > cur) break;
            double sLow = 0;
            for (double d = -1.5; d <= 1.5; d += 0.5) {
                sLow = std::max(sLow, at(lowLin_, tN + d));
            }
            double s = sLow;
            int c = int(posMod(evalN_, beatsPerBar_));
            // rata-rata bergerak eksponensial per posisi bar (bobot 0.1 untuk nilai baru)
            acc_[c] = (visits_[c] == 0) ? s : acc_[c] * 0.9 + s * 0.1;
            ++visits_[c];
            ++evalN_;
            pickDownbeat();
        }
    }

    void pickDownbeat() {
        int minV = *std::min_element(visits_.begin(), visits_.end());
        if (minV < 2) return;
        int best = 0;
        for (int i = 1; i < beatsPerBar_; ++i) if (acc_[i] > acc_[best]) best = i;
        double others = 0; int no = 0;
        for (int i = 0; i < beatsPerBar_; ++i) if (i != best) { others += acc_[i]; ++no; }
        others = no ? others / no : 0;
        double c = others > 1e-9 ? (acc_[best] / others - 1.0) / 0.8 : 0.0;
        dbConf_ = float(std::max(0.0, std::min(1.0, c)));
        if (dbPinned_) return;
        if (best != dbClass_ && acc_[best] > 1.15 * acc_[dbClass_]) dbClass_ = best;
        else if (!dbSeen_) { dbClass_ = best; }
        dbSeen_ = true;
    }

    // ---- data ----------------------------------------------------------------------
    mutable std::mutex m_;
    double sr_, fps_;
    std::vector<float> win_, re_, im_, prevLog_, prevMag_, cosT_, sinT_, comb_, low_, lowLin_, fifo_;
    std::vector<int> rev_;
    size_t readPos_ = 0;
    uint64_t samples_ = 0, frames_ = 0;
    int binLoAll_, binHiAll_, binLoLow_, binHiLow_, analysisEvery_, winFrames_;
    double meanAll_ = 0, meanLow_ = 0, meanLowLin_ = 0, level_ = 0;

    bool locked_ = false;
    double bpmDet_ = 0, pd_ = 0, anchorT_ = 0;
    int64_t jBase_ = 0, evalN_ = 0;
    double outMul_ = 1.0, manualBpm_ = 0.0;
    float tempoConf_ = 0.f, dbConf_ = 0.f;
    int miss_ = 0, phaseMiss_ = 0;
    std::vector<double> taps_;

    int beatsPerBar_ = 4, dbClass_ = 0;
    bool dbPinned_ = false, dbSeen_ = false;
    std::vector<double> acc_;
    std::vector<int> visits_;
};

}  // namespace pulse
