// Tes LinkBridge: tempo dan fase masuk ke sesi Link. Berjalan di Linux dan Windows.
#include <cstdio>
#include <thread>

#include "LinkBridge.h"

using namespace pulse;

static int fails = 0;
static void check(bool ok, const char* what, double v = 0) {
    std::printf("%s  %s (%.4f)\n", ok ? "OK  " : "GAGAL", what, v);
    if (!ok) ++fails;
}

int main() {
    LinkBridge b(100.0);
    b.config().syncPhase = true;

    BeatState s;
    s.locked = true;
    s.bpm = 128.0;
    s.beatsPerBar = 4;
    s.beatInBar = 2;
    s.beatPhase = 0.30;

    b.update(s);
    check(std::fabs(b.linkTempo() - 128.0) < 1e-6, "tempo Link = 128", b.linkTempo());

    // fase: posisi di bar harus 2.30 beat sekarang
    b.update(s);
    check(b.phaseAligned(), "fase terkunci pada update pertama");
    check(std::fabs(b.linkPhaseNow(4.0) - 2.30) < 0.03, "fase Link = 2.30 beat", b.linkPhaseNow(4.0));

    // Waktu berjalan 500 ms (beat bergerak 128/60*0.5 = 1.0667 beat), state engine ikut maju
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    s.beatPhase += 1.0667;
    while (s.beatPhase >= 1.0) { s.beatPhase -= 1.0; s.beatInBar = (s.beatInBar + 1) % 4; }
    b.update(s);
    check(std::fabs(b.phaseErrorBeats()) < 0.05, "error fase kecil setelah 500 ms", b.phaseErrorBeats());
    check(std::fabs(b.linkPhaseNow(4.0) - 3.3667) < 0.05, "fase Link ikut berjalan ke 3.37", b.linkPhaseNow(4.0));

    // downbeat berpindah di audio: Resync memaksa Link ikut
    s.beatInBar = 0; s.beatPhase = 0.10;
    b.requestPhaseAlign();
    b.update(s);
    check(std::fabs(b.linkPhaseNow(4.0) - 0.10) < 0.03, "setelah Resync fase Link = 0.10", b.linkPhaseNow(4.0));

    // offset latensi +50 ms pada 140 BPM = +0.1167 beat
    std::this_thread::sleep_for(std::chrono::milliseconds(600));  // lewati batas laju perubahan tempo
    b.config().offsetMs = 50.0;
    s.bpm = 140.0; s.beatInBar = 1; s.beatPhase = 0.50;
    b.requestPhaseAlign();
    b.update(s);
    check(std::fabs(b.linkPhaseNow(4.0) - (1.50 + 0.1167)) < 0.03, "offset 50 ms menggeser fase", b.linkPhaseNow(4.0));
    b.config().offsetMs = 0.0;

    // tempo berubah
    s.bpm = 140.0;
    b.update(s);
    check(std::fabs(b.linkTempo() - 140.0) < 1e-6, "tempo Link ikut berubah ke 140", b.linkTempo());

    // perubahan kecil di bawah deadband tidak mengubah tempo
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    s.bpm = 140.04;
    b.update(s);
    check(std::fabs(b.linkTempo() - 140.0) < 1e-6, "jitter kecil diabaikan", b.linkTempo());

    // tidak locked: tidak mengubah apa pun
    s.locked = false;
    s.bpm = 90.0;
    b.update(s);
    check(std::fabs(b.linkTempo() - 140.0) < 1e-6, "tidak locked: tempo tidak diubah", b.linkTempo());

    // syncPhase mati: tempo tetap dikirim, fase tidak dipaksa
    LinkBridge c(100.0);
    c.config().syncPhase = false;
    s.locked = true; s.bpm = 150.0;
    c.update(s);
    check(std::fabs(c.linkTempo() - 150.0) < 1e-6, "mode tempo saja: tempo 150", c.linkTempo());
    check(!c.phaseAligned(), "mode tempo saja: fase tidak dipaksa");

    std::printf(fails ? "\n%d GAGAL\n" : "\nSemua lulus\n", fails);
    return fails ? 1 : 0;
}
