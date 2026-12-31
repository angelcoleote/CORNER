#include "system_actions.hpp"

#include <initguid.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>

namespace {
class BstrGuard {
public:
    explicit BstrGuard(const wchar_t* s) : bstr_(SysAllocString(s)) {}
    ~BstrGuard() {
        if (bstr_) SysFreeString(bstr_);
    }
    BSTR get() const { return bstr_; }
    BstrGuard(const BstrGuard&) = delete;
    BstrGuard& operator=(const BstrGuard&) = delete;
private:
    BSTR bstr_ = nullptr;
};

template <typename T>
void safeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}
} // namespace

SystemActions::~SystemActions() {
    shutdown();
}

bool SystemActions::init() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr) || hr == S_FALSE) {
        comInitialized_ = true;
    } else if (hr == RPC_E_CHANGED_MODE) {
        // COM ya estaba inicializado en otro modo; seguimos sin marcar comInitialized_
        comInitialized_ = false;
    } else {
        return false;
    }

    // Inicializar seguridad COM para WMI (ignorar RPC_E_TOO_LATE si ya fue configurado)
    CoInitializeSecurity(
        nullptr, -1, nullptr, nullptr,
        RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr, EOAC_NONE, nullptr
    );

    return true;
}

void SystemActions::shutdown() {
    if (brightnessMethodInstancePath_) {
        SysFreeString(brightnessMethodInstancePath_);
        brightnessMethodInstancePath_ = nullptr;
    }
    safeRelease(wmiServices_);
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

void SystemActions::executeGesture(const GestureEvent& ev, const AppConfig& cfg) {
    if (ev.type == GestureType::CornerDoubleTap) {
        const ZoneActionConfig* z = nullptr;
        switch (ev.corner) {
            case CornerZone::TopLeft:     z = &cfg.cornerTopLeft; break;
            case CornerZone::TopRight:    z = &cfg.cornerTopRight; break;
            case CornerZone::BottomRight: z = &cfg.cornerBottomRight; break;
            case CornerZone::BottomLeft:  z = &cfg.cornerBottomLeft; break;
            default: break;
        }
        if (!z || !z->enabled) return;

        if (z->action == "mic_mute") {
            toggleMicMute();
        } else if (z->action == "volume_mute") {
            toggleVolumeMute(cfg);
        } else if (z->action == "media_play_pause") {
            sendMediaKey(VK_MEDIA_PLAY_PAUSE);
        } else if (z->action == "hotkey") {
            sendHotkey(z->keys);
        }
        return;
    }

    // EdgeSwipe
    const ZoneActionConfig* z = nullptr;
    switch (ev.edge) {
        case EdgeZone::Right:  z = &cfg.edgeRight; break;
        case EdgeZone::Left:   z = &cfg.edgeLeft; break;
        case EdgeZone::Top:    z = &cfg.edgeTop; break;
        case EdgeZone::Bottom: z = &cfg.edgeBottom; break;
        default: break;
    }
    if (!z || !z->enabled) return;

    // En ejes verticales (Left/Right): delta < 0 es deslizar hacia ARRIBA (incrementar)
    // En ejes horizontales (Top/Bottom): delta > 0 es deslizar hacia la DERECHA (siguiente/avanzar)
    const bool isVertical = (ev.edge == EdgeZone::Left || ev.edge == EdgeZone::Right);
    const bool positiveAction = isVertical ? (ev.delta < 0.0) : (ev.delta > 0.0);

    if (z->action == "volume") {
        changeVolume(positiveAction, cfg);
    } else if (z->action == "brightness") {
        int step = std::max(1, cfg.brightnessStepPercent);
        changeBrightness(positiveAction ? step : -step);
    } else if (z->action == "horizontal_scroll") {
        sendHorizontalScroll(positiveAction ? 1 : -1);
    } else if (z->action == "zoom") {
        sendZoom(positiveAction);
    } else if (z->action == "media_track") {
        sendMediaKey(positiveAction ? VK_MEDIA_NEXT_TRACK : VK_MEDIA_PREV_TRACK);
    } else if (z->action == "hotkey") {
        sendHotkey(positiveAction ? z->keysPositive : z->keysNegative);
    }
}

void SystemActions::sendKeyInput(WORD vk, bool keyUp) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.dwFlags = keyUp ? KEYEVENTF_KEYUP : 0;
    SendInput(1, &input, sizeof(INPUT));
}

void SystemActions::sendMediaKey(WORD vk) {
    sendKeyInput(vk, false);
    sendKeyInput(vk, true);
}

void SystemActions::sendHorizontalScroll(int direction) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_HWHEEL;
    input.mi.mouseData = static_cast<DWORD>(direction * WHEEL_DELTA);
    SendInput(1, &input, sizeof(INPUT));
}

void SystemActions::sendZoom(bool zoomIn) {
    sendKeyInput(VK_CONTROL, false);
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>((zoomIn ? 1 : -1) * WHEEL_DELTA);
    SendInput(1, &input, sizeof(INPUT));
    sendKeyInput(VK_CONTROL, true);
}

WORD SystemActions::parseVirtualKey(const std::string& rawName) {
    std::string name;
    name.reserve(rawName.size());
    for (unsigned char ch : rawName) {
        name.push_back(static_cast<char>(std::toupper(ch)));
    }

    if (name.size() == 1) {
        char c = name[0];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            return static_cast<WORD>(c);
        }
    }

    static const std::unordered_map<std::string, WORD> kMap = {
        {"WIN", VK_LWIN},
        {"LWIN", VK_LWIN},
        {"RWIN", VK_RWIN},
        {"CTRL", VK_CONTROL},
        {"CONTROL", VK_CONTROL},
        {"LCTRL", VK_LCONTROL},
        {"RCTRL", VK_RCONTROL},
        {"SHIFT", VK_SHIFT},
        {"LSHIFT", VK_LSHIFT},
        {"RSHIFT", VK_RSHIFT},
        {"ALT", VK_MENU},
        {"LALT", VK_LMENU},
        {"RALT", VK_RMENU},
        {"SPACE", VK_SPACE},
        {"ENTER", VK_RETURN},
        {"RETURN", VK_RETURN},
        {"ESC", VK_ESCAPE},
        {"ESCAPE", VK_ESCAPE},
        {"TAB", VK_TAB},
        {"BACKSPACE", VK_BACK},
        {"DELETE", VK_DELETE},
        {"DEL", VK_DELETE},
        {"LEFT", VK_LEFT},
        {"RIGHT", VK_RIGHT},
        {"UP", VK_UP},
        {"DOWN", VK_DOWN},
        {"HOME", VK_HOME},
        {"END", VK_END},
        {"PGUP", VK_PRIOR},
        {"PGDN", VK_NEXT},
        {"PLUS", VK_OEM_PLUS},
        {"MINUS", VK_OEM_MINUS},
        {"PRTSC", VK_SNAPSHOT},
        {"F1", VK_F1}, {"F2", VK_F2}, {"F3", VK_F3}, {"F4", VK_F4},
        {"F5", VK_F5}, {"F6", VK_F6}, {"F7", VK_F7}, {"F8", VK_F8},
        {"F9", VK_F9}, {"F10", VK_F10}, {"F11", VK_F11}, {"F12", VK_F12}
    };

    auto it = kMap.find(name);
    return (it != kMap.end()) ? it->second : 0;
}

void SystemActions::sendHotkey(const std::vector<std::string>& keys) {
    if (keys.empty()) return;

    std::vector<WORD> vks;
    vks.reserve(keys.size());
    for (const auto& k : keys) {
        WORD vk = parseVirtualKey(k);
        if (vk != 0) vks.push_back(vk);
    }
    if (vks.empty()) return;

    std::vector<INPUT> inputs;
    inputs.reserve(vks.size() * 2);

    for (WORD vk : vks) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = vk;
        inputs.push_back(in);
    }
    for (auto it = vks.rbegin(); it != vks.rend(); ++it) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = *it;
        in.ki.dwFlags = KEYEVENTF_KEYUP;
        inputs.push_back(in);
    }

    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

void SystemActions::changeVolume(bool up, const AppConfig& cfg) {
    if (cfg.volumeMode != "core_audio") {
        sendMediaKey(up ? VK_VOLUME_UP : VK_VOLUME_DOWN);
        return;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioEndpointVolume* volume = nullptr;

    if (SUCCEEDED(CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                   IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator)))) {
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device))) {
            if (SUCCEEDED(device->Activate(IID_IAudioEndpointVolume, CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(&volume)))) {
                float level = 0.0f;
                if (SUCCEEDED(volume->GetMasterVolumeLevelScalar(&level))) {
                    float step = static_cast<float>(cfg.volumeStepPercent / 100.0);
                    level = std::max(0.0f, std::min(1.0f, level + (up ? step : -step)));
                    volume->SetMasterVolumeLevelScalar(level, nullptr);
                }
            }
        }
    }

    safeRelease(volume);
    safeRelease(device);
    safeRelease(enumerator);
}

void SystemActions::toggleVolumeMute(const AppConfig& cfg) {
    if (cfg.volumeMode != "core_audio") {
        sendMediaKey(VK_VOLUME_MUTE);
        return;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioEndpointVolume* volume = nullptr;

    if (SUCCEEDED(CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                   IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator)))) {
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device))) {
            if (SUCCEEDED(device->Activate(IID_IAudioEndpointVolume, CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(&volume)))) {
                BOOL muted = FALSE;
                if (SUCCEEDED(volume->GetMute(&muted))) {
                    volume->SetMute(!muted, nullptr);
                }
            }
        }
    }

    safeRelease(volume);
    safeRelease(device);
    safeRelease(enumerator);
}

void SystemActions::toggleMicMute() {
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioEndpointVolume* micVolume = nullptr;

    if (SUCCEEDED(CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                   IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator)))) {
        HRESULT hr = enumerator->GetDefaultAudioEndpoint(eCapture, eCommunications, &device);
        if (FAILED(hr)) {
            hr = enumerator->GetDefaultAudioEndpoint(eCapture, eMultimedia, &device);
        }
        if (SUCCEEDED(hr) && device) {
            if (SUCCEEDED(device->Activate(IID_IAudioEndpointVolume, CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(&micVolume)))) {
                BOOL muted = FALSE;
                if (SUCCEEDED(micVolume->GetMute(&muted))) {
                    micVolume->SetMute(!muted, nullptr);
                }
            }
        }
    }

    safeRelease(micVolume);
    safeRelease(device);
    safeRelease(enumerator);
}

bool SystemActions::ensureWmiConnected() {
    if (wmiServices_ && brightnessMethodInstancePath_) {
        return true;
    }

    if (!wmiServices_) {
        IWbemLocator* locator = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_IWbemLocator, reinterpret_cast<void**>(&locator));
        if (FAILED(hr) || !locator) {
            return false;
        }

        BstrGuard ns(L"ROOT\\WMI");
        hr = locator->ConnectServer(ns.get(), nullptr, nullptr, nullptr, 0, nullptr, nullptr, &wmiServices_);
        safeRelease(locator);
        if (FAILED(hr) || !wmiServices_) {
            wmiServices_ = nullptr;
            return false;
        }

        CoSetProxyBlanket(
            wmiServices_,
            RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
            RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr, EOAC_NONE
        );
    }

    if (!brightnessMethodInstancePath_) {
        IEnumWbemClassObject* enumerator = nullptr;
        BstrGuard lang(L"WQL");
        BstrGuard query(L"SELECT __PATH FROM WmiMonitorBrightnessMethods");
        HRESULT hr = wmiServices_->ExecQuery(
            lang.get(), query.get(),
            WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
            nullptr, &enumerator
        );
        if (SUCCEEDED(hr) && enumerator) {
            IWbemClassObject* obj = nullptr;
            ULONG ret = 0;
            if (enumerator->Next(static_cast<LONG>(WBEM_INFINITE), 1, &obj, &ret) == S_OK && ret > 0 && obj) {
                VARIANT vtPath;
                VariantInit(&vtPath);
                if (SUCCEEDED(obj->Get(L"__PATH", 0, &vtPath, nullptr, nullptr)) &&
                    vtPath.vt == VT_BSTR && vtPath.bstrVal) {
                    brightnessMethodInstancePath_ = SysAllocString(vtPath.bstrVal);
                }
                VariantClear(&vtPath);
                safeRelease(obj);
            }
            safeRelease(enumerator);
        }
    }

    return (wmiServices_ != nullptr && brightnessMethodInstancePath_ != nullptr);
}

int SystemActions::readCurrentBrightness() {
    ULONGLONG now = GetTickCount64();
    if (cachedBrightness_ >= 0 && (now - lastBrightnessReadMs_) < 2000) {
        return cachedBrightness_;
    }

    if (!ensureWmiConnected()) {
        return -1;
    }

    IEnumWbemClassObject* enumerator = nullptr;
    BstrGuard lang(L"WQL");
    BstrGuard query(L"SELECT CurrentBrightness FROM WmiMonitorBrightness");
    HRESULT hr = wmiServices_->ExecQuery(
        lang.get(), query.get(),
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr, &enumerator
    );

    int result = cachedBrightness_;
    if (SUCCEEDED(hr) && enumerator) {
        IWbemClassObject* obj = nullptr;
        ULONG ret = 0;
        if (enumerator->Next(static_cast<LONG>(WBEM_INFINITE), 1, &obj, &ret) == S_OK && ret > 0 && obj) {
            VARIANT vtVal;
            VariantInit(&vtVal);
            if (SUCCEEDED(obj->Get(L"CurrentBrightness", 0, &vtVal, nullptr, nullptr))) {
                if (vtVal.vt == VT_UI1) result = static_cast<int>(vtVal.bVal);
                else if (vtVal.vt == VT_I4) result = static_cast<int>(vtVal.lVal);
                else if (vtVal.vt == VT_UI4) result = static_cast<int>(vtVal.ulVal);
            }
            VariantClear(&vtVal);
            safeRelease(obj);
        }
        safeRelease(enumerator);
    }

    if (result >= 0) {
        cachedBrightness_ = result;
        lastBrightnessReadMs_ = now;
    }
    return result;
}

void SystemActions::changeBrightness(int deltaPercent) {
    if (!ensureWmiConnected()) {
        return;
    }

    int current = readCurrentBrightness();
    if (current < 0) {
        current = 50;
    }

    int target = std::max(0, std::min(100, current + deltaPercent));
    if (target == current) {
        return;
    }

    IWbemClassObject* cls = nullptr;
    IWbemClassObject* inParamsDef = nullptr;
    IWbemClassObject* inParams = nullptr;

    BstrGuard className(L"WmiMonitorBrightnessMethods");
    BstrGuard methodName(L"WmiSetBrightness");

    if (SUCCEEDED(wmiServices_->GetObject(className.get(), 0, nullptr, &cls, nullptr)) && cls) {
        if (SUCCEEDED(cls->GetMethod(methodName.get(), 0, &inParamsDef, nullptr)) && inParamsDef) {
            if (SUCCEEDED(inParamsDef->SpawnInstance(0, &inParams)) && inParams) {
                VARIANT vtTimeout;
                VariantInit(&vtTimeout);
                vtTimeout.vt = VT_I4;
                vtTimeout.lVal = 1;
                inParams->Put(L"Timeout", 0, &vtTimeout, 0);
                VariantClear(&vtTimeout);

                VARIANT vtBright;
                VariantInit(&vtBright);
                vtBright.vt = VT_UI1;
                vtBright.bVal = static_cast<BYTE>(target);
                inParams->Put(L"Brightness", 0, &vtBright, 0);
                VariantClear(&vtBright);

                if (SUCCEEDED(wmiServices_->ExecMethod(
                        brightnessMethodInstancePath_, methodName.get(),
                        0, nullptr, inParams, nullptr, nullptr))) {
                    cachedBrightness_ = target;
                    lastBrightnessReadMs_ = GetTickCount64();
                }
            }
        }
    }

    safeRelease(inParams);
    safeRelease(inParamsDef);
    safeRelease(cls);
}
