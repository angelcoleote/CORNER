#pragma once

#include "gesture_engine.hpp"
#include <windows.h>
#include <string>
#include <vector>

struct ZoneActionConfig {
    bool enabled = true;
    std::string action;
    std::vector<std::string> keys;
    std::vector<std::string> keysPositive;
    std::vector<std::string> keysNegative;
};

struct AppConfig {
    GestureConfig gesture;

    std::string volumeMode = "osd"; // "osd" | "core_audio"
    double volumeStepPercent = 2.0;
    int brightnessStepPercent = 5;

    ZoneActionConfig edgeRight;
    ZoneActionConfig edgeLeft;
    ZoneActionConfig edgeTop;
    ZoneActionConfig edgeBottom;

    ZoneActionConfig cornerTopLeft;
    ZoneActionConfig cornerTopRight;
    ZoneActionConfig cornerBottomRight;
    ZoneActionConfig cornerBottomLeft;

    static AppConfig defaults();
    static bool loadFromFile(const std::string& path, AppConfig& outConfig);
    static bool saveDefaultsIfMissing(const std::string& path);
};

// Utilidad ligera para detectar cambios en config.json (hot-reload)
class ConfigWatcher {
public:
    explicit ConfigWatcher(std::string path);

    // Devuelve true si el archivo existe y su fecha de modificacion cambio desde la ultima comprobacion.
    bool hasChanged();
    const std::string& path() const { return path_; }

private:
    std::string path_;
    FILETIME lastWriteTime_{};
    bool hasBaseline_ = false;
};
