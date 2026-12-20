// Tes UiRender: hit-test tombol dan pratinjau SVG (tanpa Windows).
// Jalankan: test_ui [folder keluaran]  -> menulis preview_*.svg
#include <cstdio>
#include <string>

#include "SvgCanvas.h"
#include "UiRender.h"

using namespace pulse::ui;

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "OK  " : "GAGAL", what);
    if (!ok) ++fails;
}

static void render(const std::string& dir, const char* name, const Model& m, float w, float h) {
    SvgCanvas c(w, h);
    draw(c, m, w, h);
    std::string path = dir + "/preview_" + name + ".svg";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::string s = c.finish();
        std::fwrite(s.data(), 1, s.size(), f);
        std::fclose(f);
    }
}

int main(int argc, char** argv) {
    std::string dir = argc > 1 ? argv[1] : ".";

    // hit-test pada jendela 360x360 dan 600x400 (kotak di tengah)
    Layout l = layoutFor(360, 360);
    check(hitTest(l, 90, 275) == HitHalf, "klik kiri bawah = HALF");
    check(hitTest(l, 180, 275) == HitTap, "klik tengah bawah = TAP");
    check(hitTest(l, 270, 275) == HitDouble, "klik kanan bawah = DOUBLE");
    check(hitTest(l, 180, 100) == HitNone, "klik layar = tidak ada");
    Layout l2 = layoutFor(600, 400);
    check(std::fabs(l2.ox - 100.f) < 0.01f && std::fabs(l2.s - 400.f) < 0.01f, "jendela lebar: kotak di tengah");
    check(hitTest(l2, 300, 100 + 0) == HitNone && hitTest(l2, 300, 400 * 0.78f) == HitTap, "jendela lebar: TAP di tengah");

    Model a; a.locked = true; a.bpm = 120.0; a.beats = 4; a.beatInBar = 0; a.beatPhase = 0.05;
    render(dir, "120", a, 360, 360);

    Model b; b.locked = true; b.bpm = 87.5; b.beats = 4; b.beatInBar = 2; b.beatPhase = 0.4; b.halfOn = true; b.hover = HitDouble;
    render(dir, "875", b, 360, 360);

    Model c; c.locked = false;
    render(dir, "unlocked", c, 360, 360);

    Model d; d.locked = true; d.bpm = 174.0; d.beats = 8; d.beatInBar = 5; d.beatPhase = 0.1; d.tapOn = true; d.tapFlash = 1.f; d.pressed = HitTap;
    render(dir, "174", d, 360, 360);

    Model f1 = a; f1.beatInBar = 1; f1.beatPhase = 0.50;  // cahaya sudah separuh jalan
    render(dir, "edge1", f1, 360, 360);
    Model f2 = a; f2.beatInBar = 3; f2.beatPhase = 0.20; f2.edgeColor = 0xFF3DCB;
    render(dir, "edge3", f2, 360, 360);
    Model f3 = a; f3.beatInBar = 2; f3.beatPhase = 0.05; f3.beats = 4; f3.edgeColor = 0x3DFF7A;
    render(dir, "edge3b", f3, 360, 360);
    Model f4 = a; f4.edgeOn = false;
    render(dir, "edgeoff", f4, 360, 360);

    Model mini = a; mini.beatInBar = 1; mini.beatPhase = 0.2;
    render(dir, "mini", mini, 200, 200);

    Model e = a; e.bpm = 99.9;
    render(dir, "999", e, 720, 720);

    std::printf(fails ? "\n%d GAGAL\n" : "\nSemua lulus\n", fails);
    return fails ? 1 : 0;
}
