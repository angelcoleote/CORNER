#include "config.hpp"
#include "third_party/nlohmann/json.hpp"

#include <fstream>

using json = nlohmann::json;

namespace {
ZoneActionConfig parseZone(const json& zonesObj, const char* key, const ZoneActionConfig& fallback) {
    if (!zonesObj.contains(key) || !zonesObj[key].is_object()) {
        return fallback;
    }
    const auto& z = zonesObj[key];
    ZoneActionConfig cfg = fallback;
    if (z.contains("enabled") && z["enabled"].is_boolean()) {
        cfg.enabled = z["enabled"].get<bool>();
    }
    if (z.contains("action") && z["action"].is_string()) {
        cfg.action = z["action"].get<std::string>();
    }
    if (z.contains("keys") && z["keys"].is_array()) {
        cfg.keys.clear();
        for (const auto& k : z["keys"]) {
            if (k.is_string()) cfg.keys.push_back(k.get<std::string>());
        }
    }
    if (z.contains("keysPositive") && z["keysPositive"].is_array()) {
        cfg.keysPositive.clear();
        for (const auto& k : z["keysPositive"]) {
            if (k.is_string()) cfg.keysPositive.push_back(k.get<std::string>());
        }
    }
    if (z.contains("keysNegative") && z["keysNegative"].is_array()) {
        cfg.keysNegative.clear();
        for (const auto& k : z["keysNegative"]) {
            if (k.is_string()) cfg.keysNegative.push_back(k.get<std::string>());
        }
    }
    return cfg;
}
} // namespace

AppConfig AppConfig::defaults() {
    AppConfig cfg;
    cfg.edgeRight = {true, "volume", {}, {}, {}};
    cfg.edgeLeft = {true, "brightness", {}, {}, {}};
    cfg.edgeTop = {true, "horizontal_scroll", {}, {}, {}};
    cfg.edgeBottom = {true, "media_track", {}, {}, {}};

    cfg.cornerTopLeft = {true, "mic_mute", {}, {}, {}};
    cfg.cornerTopRight = {true, "volume_mute", {}, {}, {}};
    cfg.cornerBottomRight = {true, "media_play_pause", {}, {}, {}};
    cfg.cornerBottomLeft = {true, "hotkey", {"WIN", "SHIFT", "S"}, {}, {}};
    return cfg;
}

bool AppConfig::loadFromFile(const std::string& path, AppConfig& outConfig) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }

    json j;
    try {
        file >> j;
    } catch (...) {
        return false;
    }

    AppConfig cfg = AppConfig::defaults();

    if (j.contains("thresholds") && j["thresholds"].is_object()) {
        const auto& t = j["thresholds"];
        if (t.contains("edgeThreshold") && t["edgeThreshold"].is_number())
            cfg.gesture.edgeThreshold = t["edgeThreshold"].get<double>();
        if (t.contains("cornerThreshold") && t["cornerThreshold"].is_number())
            cfg.gesture.cornerThreshold = t["cornerThreshold"].get<double>();
        if (t.contains("maxTapDrift") && t["maxTapDrift"].is_number())
            cfg.gesture.maxTapDrift = t["maxTapDrift"].get<double>();
        if (t.contains("doubleTapMaxMs") && t["doubleTapMaxMs"].is_number_unsigned())
            cfg.gesture.doubleTapMaxMs = t["doubleTapMaxMs"].get<uint64_t>();
        if (t.contains("bottomSwipeCooldownMs") && t["bottomSwipeCooldownMs"].is_number_unsigned())
            cfg.gesture.bottomSwipeCooldownMs = t["bottomSwipeCooldownMs"].get<uint64_t>();
        if (t.contains("bottomSwipeMinDelta") && t["bottomSwipeMinDelta"].is_number())
            cfg.gesture.bottomSwipeMinDelta = t["bottomSwipeMinDelta"].get<double>();
        if (t.contains("continuousSwipeStep") && t["continuousSwipeStep"].is_number())
            cfg.gesture.continuousSwipeStep = t["continuousSwipeStep"].get<double>();
    }

    if (j.contains("volume") && j["volume"].is_object()) {
        const auto& v = j["volume"];
        if (v.contains("mode") && v["mode"].is_string())
            cfg.volumeMode = v["mode"].get<std::string>();
        if (v.contains("stepPercent") && v["stepPercent"].is_number())
            cfg.volumeStepPercent = v["stepPercent"].get<double>();
    }

    if (j.contains("brightness") && j["brightness"].is_object()) {
        const auto& b = j["brightness"];
        if (b.contains("stepPercent") && b["stepPercent"].is_number_integer())
            cfg.brightnessStepPercent = b["stepPercent"].get<int>();
    }

    if (j.contains("zones") && j["zones"].is_object()) {
        const auto& z = j["zones"];
        cfg.edgeRight = parseZone(z, "edgeRight", cfg.edgeRight);
        cfg.edgeLeft = parseZone(z, "edgeLeft", cfg.edgeLeft);
        cfg.edgeTop = parseZone(z, "edgeTop", cfg.edgeTop);
        cfg.edgeBottom = parseZone(z, "edgeBottom", cfg.edgeBottom);

        cfg.cornerTopLeft = parseZone(z, "cornerTopLeft", cfg.cornerTopLeft);
        cfg.cornerTopRight = parseZone(z, "cornerTopRight", cfg.cornerTopRight);
        cfg.cornerBottomRight = parseZone(z, "cornerBottomRight", cfg.cornerBottomRight);
        cfg.cornerBottomLeft = parseZone(z, "cornerBottomLeft", cfg.cornerBottomLeft);
    }

    outConfig = std::move(cfg);
    return true;
}

bool AppConfig::saveDefaultsIfMissing(const std::string& path) {
    std::ifstream check(path);
    if (check.good()) {
        return true;
    }
    std::ofstream out(path);
    if (!out.is_open()) {
        return false;
    }
    AppConfig d = AppConfig::defaults();
    json j = {
        {"thresholds", {
            {"edgeThreshold", d.gesture.edgeThreshold},
            {"cornerThreshold", d.gesture.cornerThreshold},
            {"maxTapDrift", d.gesture.maxTapDrift},
            {"doubleTapMaxMs", d.gesture.doubleTapMaxMs},
            {"bottomSwipeCooldownMs", d.gesture.bottomSwipeCooldownMs},
            {"bottomSwipeMinDelta", d.gesture.bottomSwipeMinDelta},
            {"continuousSwipeStep", d.gesture.continuousSwipeStep}
        }},
        {"volume", {
            {"mode", d.volumeMode},
            {"stepPercent", d.volumeStepPercent}
        }},
        {"brightness", {
            {"stepPercent", d.brightnessStepPercent}
        }},
        {"zones", {
            {"edgeRight", {{"enabled", true}, {"action", "volume"}}},
            {"edgeLeft", {{"enabled", true}, {"action", "brightness"}}},
            {"edgeTop", {{"enabled", true}, {"action", "horizontal_scroll"}}},
            {"edgeBottom", {{"enabled", true}, {"action", "media_track"}}},
            {"cornerTopLeft", {{"enabled", true}, {"action", "mic_mute"}}},
            {"cornerTopRight", {{"enabled", true}, {"action", "volume_mute"}}},
            {"cornerBottomRight", {{"enabled", true}, {"action", "media_play_pause"}}},
            {"cornerBottomLeft", {{"enabled", true}, {"action", "hotkey"}, {"keys", {"WIN", "SHIFT", "S"}}}}
        }}
    };
    out << j.dump(2) << "\n";
    return true;
}

ConfigWatcher::ConfigWatcher(std::string path) : path_(std::move(path)) {
    hasChanged();
}

bool ConfigWatcher::hasChanged() {
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExA(path_.c_str(), GetFileExInfoStandard, &attr)) {
        return false;
    }
    if (!hasBaseline_) {
        lastWriteTime_ = attr.ftLastWriteTime;
        hasBaseline_ = true;
        return false;
    }
    if (CompareFileTime(&lastWriteTime_, &attr.ftLastWriteTime) != 0) {
        lastWriteTime_ = attr.ftLastWriteTime;
        return true;
    }
    return false;
}
