#pragma once

#include "config.hpp"
#include "gesture_engine.hpp"
#include <windows.h>
#include <wbemidl.h>
#include <string>
#include <vector>

class SystemActions {
public:
    SystemActions() = default;
    ~SystemActions();

    bool init();
    void shutdown();

    void executeGesture(const GestureEvent& ev, const AppConfig& cfg);

private:
    bool comInitialized_ = false;
    IWbemServices* wmiServices_ = nullptr;
    BSTR brightnessMethodInstancePath_ = nullptr;
    int cachedBrightness_ = -1;
    ULONGLONG lastBrightnessReadMs_ = 0;

    bool ensureWmiConnected();
    int readCurrentBrightness();
    void changeBrightness(int deltaPercent);

    void changeVolume(bool up, const AppConfig& cfg);
    void toggleVolumeMute(const AppConfig& cfg);
    void toggleMicMute();

    void sendMediaKey(WORD vk);
    void sendHorizontalScroll(int direction);
    void sendZoom(bool zoomIn);
    void sendHotkey(const std::vector<std::string>& keys);

    static WORD parseVirtualKey(const std::string& name);
    static void sendKeyInput(WORD vk, bool keyUp);
};
