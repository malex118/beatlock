// SvgCanvas.h - implementasi Canvas yang menulis SVG (untuk pratinjau dan tes).
#pragma once

#include <cstdio>
#include <string>

#include "UiRender.h"

struct SvgCanvas : pulse::ui::Canvas {
    typedef pulse::ui::Color Color;
    typedef pulse::ui::Pt Pt;
    std::string out;
    int gradId = 0;

    SvgCanvas(float w, float h) {
        char b[240];
        std::snprintf(b, sizeof b,
                      "<svg xmlns='http://www.w3.org/2000/svg' width='%g' height='%g' viewBox='0 0 %g %g'>"
                      "<rect width='100%%' height='100%%' fill='#0B0D11'/>\n", w, h, w, h);
        out = b;
    }
    static std::string hex(Color c) {
        char b[16];
        std::snprintf(b, sizeof b, "#%06X", unsigned(c & 0xFFFFFF));
        return b;
    }
    static std::string esc(const char* s) {
        std::string r;
        for (; s && *s; ++s) {
            if (*s == '&') r += "&amp;";
            else if (*s == '<') r += "&lt;";
            else if (*s == '>') r += "&gt;";
            else r += *s;
        }
        return r;
    }
    void fillPoly(const Pt* p, int n, Color c) override { fillPolyAlpha(p, n, c, 255); }
    void fillPolyAlpha(const Pt* p, int n, Color c, uint8_t alpha) override {
        if (alpha == 0) return;
        char hdr[96];
        if (alpha == 255) std::snprintf(hdr, sizeof hdr, "<polygon fill='%s' points='", hex(c).c_str());
        else std::snprintf(hdr, sizeof hdr, "<polygon fill='%s' fill-opacity='%.3f' points='",
                           hex(c).c_str(), float(alpha) / 255.f);
        out += hdr;
        for (int i = 0; i < n; ++i) {
            char b[40];
            std::snprintf(b, sizeof b, "%.2f,%.2f ", p[i].x, p[i].y);
            out += b;
        }
        out += "'/>\n";
    }
    void fillCircle(float cx, float cy, float r, Color c) override { fillCircleAlpha(cx, cy, r, c, 255); }
    void fillCircleAlpha(float cx, float cy, float r, Color c, uint8_t alpha) override {
        if (alpha == 0) return;
        char b[200];
        if (alpha == 255)
            std::snprintf(b, sizeof b, "<circle cx='%.2f' cy='%.2f' r='%.2f' fill='%s'/>\n",
                          cx, cy, r, hex(c).c_str());
        else
            std::snprintf(b, sizeof b, "<circle cx='%.2f' cy='%.2f' r='%.2f' fill='%s' fill-opacity='%.3f'/>\n",
                          cx, cy, r, hex(c).c_str(), float(alpha) / 255.f);
        out += b;
    }
    void fillRoundRect(float x, float y, float w, float h, float r, Color c, uint8_t alpha = 255) override {
        if (w <= 0.f || h <= 0.f || alpha == 0) return;
        char b[240];
        if (alpha == 255)
            std::snprintf(b, sizeof b, "<rect x='%.2f' y='%.2f' width='%.2f' height='%.2f' rx='%.2f' ry='%.2f' fill='%s'/>\n",
                          x, y, w, h, r, r, hex(c).c_str());
        else
            std::snprintf(b, sizeof b,
                          "<rect x='%.2f' y='%.2f' width='%.2f' height='%.2f' rx='%.2f' ry='%.2f' fill='%s' fill-opacity='%.3f'/>\n",
                          x, y, w, h, r, r, hex(c).c_str(), float(alpha) / 255.f);
        out += b;
    }
    void strokeRoundRect(float x, float y, float w, float h, float r, float sw, Color c, uint8_t alpha = 255) override {
        if (w <= 0.f || h <= 0.f || alpha == 0) return;
        char b[280];
        std::snprintf(b, sizeof b,
                      "<rect x='%.2f' y='%.2f' width='%.2f' height='%.2f' rx='%.2f' ry='%.2f' fill='none' "
                      "stroke='%s' stroke-width='%.2f' stroke-opacity='%.3f'/>\n",
                      x, y, w, h, r, r, hex(c).c_str(), sw, float(alpha) / 255.f);
        out += b;
    }
    void fillLinearGrad(float x, float y, float w, float h, float r,
                        Color topC, uint8_t topA, Color botC, uint8_t botA) override {
        if (w <= 0.f || h <= 0.f) return;
        int id = ++gradId;
        char b[480];
        std::snprintf(b, sizeof b,
                      "<defs><linearGradient id='g%d' x1='0' y1='0' x2='0' y2='1'>"
                      "<stop offset='0%%' stop-color='%s' stop-opacity='%.3f'/>"
                      "<stop offset='100%%' stop-color='%s' stop-opacity='%.3f'/>"
                      "</linearGradient></defs>\n"
                      "<rect x='%.2f' y='%.2f' width='%.2f' height='%.2f' rx='%.2f' ry='%.2f' fill='url(#g%d)'/>\n",
                      id, hex(topC).c_str(), float(topA) / 255.f, hex(botC).c_str(), float(botA) / 255.f,
                      x, y, w, h, r, r, id);
        out += b;
    }
    void drawLine(float x0, float y0, float x1, float y1, float sw, Color c, uint8_t alpha = 255) override {
        if (alpha == 0) return;
        char b[240];
        std::snprintf(b, sizeof b,
                      "<line x1='%.2f' y1='%.2f' x2='%.2f' y2='%.2f' stroke='%s' stroke-width='%.2f' "
                      "stroke-opacity='%.3f' stroke-linecap='round'/>\n",
                      x0, y0, x1, y1, hex(c).c_str(), sw, float(alpha) / 255.f);
        out += b;
    }
    void textAligned(const char* s, float x, float y, float w, float h, float px, Color c, bool bold, int align) override {
        float ax = align == 0 ? x : (align == 2 ? x + w : x + w * 0.5f);
        const char* anchor = align == 0 ? "start" : (align == 2 ? "end" : "middle");
        std::string es = esc(s);
        char b[512];
        std::snprintf(b, sizeof b,
                      "<text x='%.2f' y='%.2f' font-family='Segoe UI,Inter,Arial,sans-serif' font-size='%.2f' "
                      "font-weight='%s' fill='%s' text-anchor='%s' dominant-baseline='central'>%s</text>\n",
                      ax, y + h * 0.5f, px, bold ? "700" : "400", hex(c).c_str(), anchor, es.c_str());
        out += b;
    }
    std::string finish() { return out + "</svg>\n"; }
};
