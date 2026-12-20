// AudioDevices.h - daftar perangkat audio Windows (WASAPI) untuk menu pilihan sumber.
#pragma once

#ifndef _WIN32
#error "AudioDevices.h hanya untuk Windows"
#endif

#include <windows.h>
#include <mmdeviceapi.h>
#include <propsys.h>

#include <string>
#include <vector>

namespace pulse {

struct AudioDeviceInfo {
    std::wstring id;
    std::wstring name;
};

// render = true: perangkat output (untuk loopback). false: perangkat input (mic / line in).
inline std::vector<AudioDeviceInfo> listAudioDevices(bool render) {
    std::vector<AudioDeviceInfo> out;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool coInit = SUCCEEDED(hr);

    IMMDeviceEnumerator* en = nullptr;
    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->EnumAudioEndpoints(render ? eRender : eCapture, DEVICE_STATE_ACTIVE, &col))) {
        // PKEY_Device_FriendlyName ditulis langsung supaya tidak perlu INITGUID.
        static const PROPERTYKEY kFriendlyName = {
            { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n; ++i) {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d)) || !d) continue;
            AudioDeviceInfo info;
            LPWSTR id = nullptr;
            if (SUCCEEDED(d->GetId(&id)) && id) {
                info.id = id;
                CoTaskMemFree(id);
            }
            IPropertyStore* ps = nullptr;
            if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps) {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(ps->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
                    info.name = v.pwszVal;
                PropVariantClear(&v);
                ps->Release();
            }
            d->Release();
            if (!info.id.empty()) {
                if (info.name.empty()) info.name = L"(tanpa nama)";
                out.push_back(info);
            }
        }
    }
    if (col) col->Release();
    if (en) en->Release();
    if (coInit) CoUninitialize();
    return out;
}

}  // namespace pulse
