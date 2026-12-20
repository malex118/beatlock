// WasapiCapture.h - menangkap audio sistem (loopback) atau input default di Windows,
// dikonversi ke mono float, lalu diteruskan ke callback.
//
// Loopback tidak menghasilkan paket saat tidak ada suara. Agar jam engine tetap berjalan,
// celah diisi nol sesuai waktu dinding.
#pragma once

#ifndef _WIN32
#error "WasapiCapture.h hanya untuk Windows"
#endif

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functional>
#include <string>
#include <thread>
#include <atomic>
#include <vector>
#include <chrono>
#include <cmath>

namespace pulse {

class WasapiCapture {
public:
    using FormatCb = std::function<void(double sampleRate)>;
    using AudioCb  = std::function<void(const float* mono, size_t frames)>;

    ~WasapiCapture() { stop(); }

    // loopback=true: apa pun yang diputar komputer. false: input default (mic / line in).
    void start(bool loopback, FormatCb onFormat, AudioCb onAudio) {
        start(loopback, std::wstring(), onFormat, onAudio);
    }
    // deviceId kosong = perangkat default. Bila diisi: ID endpoint (lihat AudioDevices.h);
    // untuk loopback itu perangkat output yang didengarkan.
    void start(bool loopback, std::wstring deviceId, FormatCb onFormat, AudioCb onAudio) {
        stop();
        running_ = true;
        thread_ = std::thread([=] { run(loopback, deviceId, onFormat, onAudio); });
    }
    void stop() {
        running_ = false;
        if (thread_.joinable()) thread_.join();
    }
    bool ok() const { return ok_; }

private:
    template <class T> static void safeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

    void run(bool loopback, const std::wstring& deviceId, FormatCb onFormat, AudioCb onAudio) {
        ok_ = false;
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool coInit = SUCCEEDED(hr);

        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        IAudioClient* client = nullptr;
        IAudioCaptureClient* cap = nullptr;
        WAVEFORMATEX* fmt = nullptr;

        do {
            if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                        __uuidof(IMMDeviceEnumerator), (void**)&en))) break;
            if (deviceId.empty()) {
                if (FAILED(en->GetDefaultAudioEndpoint(loopback ? eRender : eCapture, eConsole, &dev))) break;
            } else {
                // perangkat yang dipilih hilang: jatuh kembali ke default
                if (FAILED(en->GetDevice(deviceId.c_str(), &dev)) &&
                    FAILED(en->GetDefaultAudioEndpoint(loopback ? eRender : eCapture, eConsole, &dev))) break;
            }
            if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&client))) break;
            if (FAILED(client->GetMixFormat(&fmt))) break;

            DWORD flags = loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0;
            if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000 /*200 ms*/, 0, fmt, nullptr))) break;
            if (FAILED(client->GetService(__uuidof(IAudioCaptureClient), (void**)&cap))) break;

            const int channels = fmt->nChannels;
            const double rate = double(fmt->nSamplesPerSec);
            const int bits = fmt->wBitsPerSample;
            bool isFloat = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
            if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
                auto* ex = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(fmt);
                // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT = 00000003-0000-0010-8000-00aa00389b71
                isFloat = ex->SubFormat.Data1 == 3;
            }
            if (!(isFloat && bits == 32) && !(bits == 16 || bits == 24 || bits == 32)) break;

            onFormat(rate);
            if (FAILED(client->Start())) break;
            ok_ = true;

            std::vector<float> mono;
            auto t0 = std::chrono::steady_clock::now();
            double fed = 0.0;

            while (running_) {
                Sleep(5);
                UINT32 packet = 0;
                while (running_ && SUCCEEDED(cap->GetNextPacketSize(&packet)) && packet > 0) {
                    BYTE* data = nullptr; UINT32 frames = 0; DWORD fl = 0;
                    if (FAILED(cap->GetBuffer(&data, &frames, &fl, nullptr, nullptr))) break;
                    mono.assign(frames, 0.f);
                    if (!(fl & AUDCLNT_BUFFERFLAGS_SILENT)) {
                        for (UINT32 i = 0; i < frames; ++i) {
                            double sum = 0;
                            for (int c = 0; c < channels; ++c) {
                                size_t idx = size_t(i) * channels + c;
                                if (isFloat) {
                                    sum += reinterpret_cast<const float*>(data)[idx];
                                } else if (bits == 16) {
                                    sum += reinterpret_cast<const int16_t*>(data)[idx] / 32768.0;
                                } else if (bits == 24) {
                                    const BYTE* b = data + idx * 3;
                                    int32_t v = (b[0] << 8) | (b[1] << 16) | (b[2] << 24);
                                    sum += (v >> 8) / 8388608.0;
                                } else {
                                    sum += reinterpret_cast<const int32_t*>(data)[idx] / 2147483648.0;
                                }
                            }
                            mono[i] = float(sum / channels);
                        }
                    }
                    cap->ReleaseBuffer(frames);
                    onAudio(mono.data(), frames);
                    fed += frames;
                    cap->GetNextPacketSize(&packet);
                }
                // isi celah dengan nol agar jam engine tidak berhenti saat hening
                double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                double shortfall = elapsed * rate - fed;
                if (shortfall > 0.05 * rate) {
                    size_t n = size_t(shortfall);
                    mono.assign(n, 0.f);
                    onAudio(mono.data(), n);
                    fed += double(n);
                }
            }
            client->Stop();
        } while (false);

        if (fmt) CoTaskMemFree(fmt);
        safeRelease(cap);
        safeRelease(client);
        safeRelease(dev);
        safeRelease(en);
        if (coInit) CoUninitialize();
    }

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> ok_{false};
};

}  // namespace pulse
