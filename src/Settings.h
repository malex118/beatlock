// Settings.h - pengaturan BeatLockLink (portabel). Disimpan sebagai file teks "kunci=nilai".
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>

namespace pulse {

struct Settings {
    int         sourceKind = 0;      // 0 = audio sistem (loopback), 1 = input (mic / line in)
    std::string deviceId;            // kosong = perangkat default
    double      gainDb = 0.0;        // -20..30
    bool        linkEnabled = true;
    bool        syncPhase = false;
    double      offsetMs = 0.0;      // -200..200, positif = Link dimajukan
    int         quantum = 0;         // 0 = otomatis (sama dengan beat per bar)
    int         beats = 4;           // 2..8
    bool        edgeOn = true;
    uint32_t    edgeColor = 0x19D3F3;
    bool        topmost = false;

    void clamp() {
        sourceKind = sourceKind == 1 ? 1 : 0;
        gainDb = std::max(-20.0, std::min(30.0, gainDb));
        offsetMs = std::max(-200.0, std::min(200.0, offsetMs));
        quantum = std::max(0, std::min(16, quantum));
        beats = std::max(2, std::min(8, beats));
        edgeColor &= 0xFFFFFF;
    }

    bool operator==(const Settings& o) const {
        return sourceKind == o.sourceKind && deviceId == o.deviceId && gainDb == o.gainDb &&
               linkEnabled == o.linkEnabled && syncPhase == o.syncPhase && offsetMs == o.offsetMs &&
               quantum == o.quantum && beats == o.beats && edgeOn == o.edgeOn &&
               edgeColor == o.edgeColor && topmost == o.topmost;
    }
    bool operator!=(const Settings& o) const { return !(*this == o); }

    bool save(const std::string& path) const {
        std::ofstream f(path, std::ios::trunc);
        if (!f) return false;
        f << "source=" << sourceKind << "\n"
          << "device=" << deviceId << "\n"
          << "gain_db=" << gainDb << "\n"
          << "link=" << (linkEnabled ? 1 : 0) << "\n"
          << "phase=" << (syncPhase ? 1 : 0) << "\n"
          << "offset_ms=" << offsetMs << "\n"
          << "quantum=" << quantum << "\n"
          << "beats=" << beats << "\n"
          << "edge=" << (edgeOn ? 1 : 0) << "\n"
          << "color=" << std::hex << edgeColor << std::dec << "\n"
          << "topmost=" << (topmost ? 1 : 0) << "\n";
        return bool(f);
    }

    bool load(const std::string& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            size_t p = line.find('=');
            if (p == std::string::npos) continue;
            std::string k = line.substr(0, p), v = line.substr(p + 1);
            if (k == "source") sourceKind = std::atoi(v.c_str());
            else if (k == "device") deviceId = v;
            else if (k == "gain_db") gainDb = std::atof(v.c_str());
            else if (k == "link") linkEnabled = std::atoi(v.c_str()) != 0;
            else if (k == "phase") syncPhase = std::atoi(v.c_str()) != 0;
            else if (k == "offset_ms") offsetMs = std::atof(v.c_str());
            else if (k == "quantum") quantum = std::atoi(v.c_str());
            else if (k == "beats") beats = std::atoi(v.c_str());
            else if (k == "edge") edgeOn = std::atoi(v.c_str()) != 0;
            else if (k == "color") edgeColor = uint32_t(std::strtoul(v.c_str(), nullptr, 16));
            else if (k == "topmost") topmost = std::atoi(v.c_str()) != 0;
        }
        clamp();
        return true;
    }
};

}  // namespace pulse
