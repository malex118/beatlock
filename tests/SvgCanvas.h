// SvgCanvas.h - implementasi Canvas yang menulis SVG (untuk pratinjau dan tes).
#pragma once

#include <cstdio>
#include <string>

#include "UiRender.h"

struct SvgCanvas : pulse::ui::Canvas {
    typedef pulse::ui::Color Color;
    typedef pulse::ui::Pt Pt;
    std::string out;
    SvgCanvas(float w, float h) {
        char b[200];
        std::snprintf(b, sizeof b, "<svg xmlns='http://www.w3.org/2000/svg' width='%g' height='%g' viewBox='0 0 %g %g'>"
                                   "<rect width='100%%' height='100%%' fill='#181818'/>\n", w, h, w, h);
        out = b;
    }
    static std::string hex(Color c) { char b[16]; std::snprintf(b, sizeof b, "#%06X", unsigned(c & 0xFFFFFF)); return b; }
    void fillPoly(const Pt* p, int n, Color c) override {
        out += "<polygon fill='" + hex(c) + "' points='";
        for (int i = 0; i < n; ++i) { char b[40]; std::snprintf(b, sizeof b, "%.2f,%.2f ", p[i].x, p[i].y); out += b; }
        out += "'/>\n";
    }
    void fillCircle(float cx, float cy, float r, Color c) override {
        char b[160]; std::snprintf(b, sizeof b, "<circle cx='%.2f' cy='%.2f' r='%.2f' fill='%s'/>\n", cx, cy, r, hex(c).c_str());
        out += b;
    }
    void textAligned(const char* s, float x, float y, float w, float h, float px, Color c, bool bold, int align) override {
        float ax = align == 0 ? x : (align == 2 ? x + w : x + w * 0.5f);
        const char* anchor = align == 0 ? "start" : (align == 2 ? "end" : "middle");
        char b[400];
        std::snprintf(b, sizeof b, "<text x='%.2f' y='%.2f' font-family='Segoe UI,Arial,sans-serif' font-size='%.2f' "
                                   "font-weight='%s' fill='%s' text-anchor='%s' dominant-baseline='central'>%s</text>\n",
                      ax, y + h * 0.5f, px, bold ? "700" : "400", hex(c).c_str(), anchor, s);
        out += b;
    }
    std::string finish() { return out + "</svg>\n"; }
};
