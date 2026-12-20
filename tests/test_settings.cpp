// Tes Settings dan SettingsUi: simpan/muat, klik widget, dropdown, slider, pratinjau SVG.
#include <cstdio>
#include <string>

#include "SettingsUi.h"
#include "SvgCanvas.h"

using namespace pulse;
using namespace pulse::sui;

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "OK  " : "GAGAL", what);
    if (!ok) ++fails;
}
static float cx(const Rect& r) { return r.x + r.w * 0.5f; }
static float cy(const Rect& r) { return r.y + r.h * 0.5f; }

static void render(const std::string& dir, const char* name, const SettingsUi& ui, float scale = 1.f) {
    SvgCanvas svg(kW * scale, kH * scale);
    ScaledCanvas sc(svg, scale);
    ui.draw(sc);
    if (FILE* f = std::fopen((dir + "/settings_" + name + ".svg").c_str(), "wb")) {
        std::string s = svg.finish();
        std::fwrite(s.data(), 1, s.size(), f);
        std::fclose(f);
    }
}

int main(int argc, char** argv) {
    std::string dir = argc > 1 ? argv[1] : ".";

    // ---- simpan / muat ----
    {
        Settings a;
        a.sourceKind = 1; a.deviceId = "{0.0.1.00000000}.{abc-123}"; a.gainDb = 15.1; a.linkEnabled = false;
        a.syncPhase = true; a.offsetMs = -35; a.quantum = 8; a.beats = 6; a.edgeOn = false;
        a.edgeColor = 0xFF3DCB; a.topmost = true;
        std::string path = dir + "/settings_test.ini";
        check(a.save(path), "simpan pengaturan");
        Settings b;
        check(b.load(path), "muat pengaturan");
        check(a == b, "hasil muat sama dengan yang disimpan");
        Settings c;
        check(!c.load(dir + "/tidak_ada.ini"), "file tidak ada: muat gagal tanpa crash");
        Settings d; d.gainDb = 99; d.beats = 1; d.quantum = 100; d.offsetMs = -999; d.sourceKind = 7; d.clamp();
        check(d.gainDb == 30 && d.beats == 2 && d.quantum == 16 && d.offsetMs == -200 && d.sourceKind == 0, "clamp rentang");
    }

    // ---- UI ----
    Settings s;
    SettingsUi ui(&s);
    ui.devices = {
        { 0, "", "Audio sistem (default)" },
        { 0, "{R1}", "Audio sistem: Speakers (Realtek High Definition Audio)" },
        { 0, "{R2}", "Audio sistem: HDMI Output (NVIDIA)" },
        { 1, "", "Input (default)" },
        { 1, "{C1}", "Input: Microphone (USB Audio Interface)" },
        { 1, "{C2}", "Input: Line In (Realtek High Definition Audio)" },
        { 1, "{C3}", "Input: Stereo Mix (Realtek High Definition Audio)" },
        { 1, "{C4}", "Input: Headset Microphone" },
        { 1, "{C5}", "Input: Virtual Cable Output" },
    };
    ui.live.level = 0.62f; ui.live.peers = 1; ui.live.linkTempo = 128.0;

    check(ui.selectedDevice() == 0, "awal: audio sistem default");
    render(dir, "audio", ui);

    // dropdown: buka, klik item ke-3 (indeks 2)
    Rect dd = ui.widgetRect(W_SOURCE);
    check(!ui.mouseDown(cx(dd), cy(dd)) && ui.dropdownOpen(), "klik dropdown membuka daftar");
    render(dir, "audio_open", ui);
    float itemY = dd.y + dd.h + 2 + kRowH * 2 + 5;
    check(ui.mouseDown(cx(dd), itemY) && !ui.dropdownOpen(), "pilih item menutup daftar");
    check(s.sourceKind == 0 && s.deviceId == "{R2}", "sumber = HDMI Output");
    check(ui.selectedDevice() == 2, "item terpilih ikut");

    // dropdown lagi: gulir ke bawah dan pilih input
    ui.mouseDown(cx(dd), cy(dd));
    ui.wheel(cx(dd), dd.y + 60, -1);
    ui.wheel(cx(dd), dd.y + 60, -1);
    float iy = dd.y + dd.h + 2 + kRowH * 6 + 5;  // baris terakhir yang tampil setelah gulir 2
    ui.mouseDown(cx(dd), iy);
    check(s.sourceKind == 1 && s.deviceId == "{C5}", "gulir lalu pilih input terakhir");

    // klik di luar menutup tanpa mengubah
    ui.mouseDown(cx(dd), cy(dd));
    std::string before = s.deviceId;
    ui.mouseDown(600, 400);
    check(!ui.dropdownOpen() && s.deviceId == before, "klik di luar menutup tanpa mengubah");

    // slider gain: drag ke ujung kanan dan kiri
    Rect g = ui.widgetRect(W_GAIN);
    float trackX0 = g.x + 90, trackW = g.w - 100;
    ui.mouseDown(trackX0 + trackW, cy(g));
    check(ui.dragging() && s.gainDb == 30.0, "slider gain: ujung kanan = +30 dB");
    ui.mouseMove(trackX0 + trackW * 0.7f, cy(g));
    check(std::fabs(s.gainDb - 15.0) < 0.11, "slider gain: drag ke 70% = 15 dB");
    ui.mouseMove(trackX0 - 50, cy(g));
    check(s.gainDb == -20.0, "slider gain: batas kiri -20 dB");
    check(ui.mouseUp(0, 0) && !ui.dragging(), "lepas mouse mengakhiri drag");
    ui.mouseMove(trackX0 + trackW, cy(g));
    check(s.gainDb == -20.0, "setelah dilepas, gerak mouse tidak mengubah slider");
    s.gainDb = 15.1;
    render(dir, "audio2", ui);

    // sidebar -> halaman Link
    ui.mouseDown(60, 44 + 58 + 20);
    check(ui.page == PageLink, "klik sidebar: halaman Link");
    Rect t = ui.widgetRect(W_PHASE);
    check(ui.mouseDown(cx(t), cy(t)) && s.syncPhase, "toggle sinkron fase aktif");
    ui.mouseDown(cx(t), cy(t));
    check(!s.syncPhase, "toggle sinkron fase mati lagi");
    Rect le = ui.widgetRect(W_LINK_EN);
    ui.mouseDown(cx(le), cy(le));
    check(!s.linkEnabled, "toggle Link mati");
    ui.mouseDown(cx(le), cy(le));
    Rect off = ui.widgetRect(W_OFFSET);
    ui.mouseDown(off.x + 90 + (off.w - 100) * 0.75f, cy(off));
    check(std::fabs(s.offsetMs - 100.0) < 1.01, "slider offset 75% = +100 ms");
    ui.mouseUp(0, 0);
    Rect q = ui.widgetRect(W_QUANTUM);
    ui.mouseDown(q.x + q.w - 10, cy(q));
    ui.mouseDown(q.x + q.w - 10, cy(q));
    check(s.quantum == 2, "stepper quantum + dua kali");
    ui.mouseDown(q.x + 10, cy(q));
    ui.mouseDown(q.x + 10, cy(q));
    ui.mouseDown(q.x + 10, cy(q));
    check(s.quantum == 0, "stepper quantum berhenti di 0 (Auto)");
    s.syncPhase = true; s.offsetMs = 40; s.quantum = 4;
    render(dir, "link", ui);

    // halaman Tampilan
    ui.mouseDown(60, 44 + 116 + 20);
    check(ui.page == PageDisplay, "klik sidebar: halaman Tampilan");
    Rect b = ui.widgetRect(W_BEATS);
    ui.mouseDown(b.x + b.w - 10, cy(b));
    check(s.beats == 5, "stepper beat 4 -> 5");
    for (int i = 0; i < 10; ++i) ui.mouseDown(b.x + b.w - 10, cy(b));
    check(s.beats == 8, "beat berhenti di 8");
    Rect sw = ui.widgetRect(W_COLOR);
    ui.mouseDown(sw.x + 15 + 44 * 3, cy(sw));
    check(s.edgeColor == 0xFF9A1F, "pilih warna oranye");
    Rect eo = ui.widgetRect(W_EDGE_ON);
    ui.mouseDown(cx(eo), cy(eo));
    check(!s.edgeOn, "toggle tepian mati");
    render(dir, "display", ui);
    render(dir, "display_2x", ui, 2.f);

    std::printf(fails ? "\n%d GAGAL\n" : "\nSemua lulus\n", fails);
    return fails ? 1 : 0;
}
