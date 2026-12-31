#pragma once

#include "touchpad.hpp"
#include <cstdint>
#include <string>
#include <vector>

enum class EdgeZone {
    None,
    Left,
    Right,
    Top,
    Bottom
};

enum class CornerZone {
    None,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight
};

enum class GestureType {
    EdgeSwipe,
    CornerDoubleTap
};

struct GestureEvent {
    GestureType type = GestureType::EdgeSwipe;
    EdgeZone edge = EdgeZone::None;
    CornerZone corner = CornerZone::None;
    // Para EdgeSwipe: delta > 0 indica avance hacia derecha/abajo, delta < 0 hacia izquierda/arriba
    double delta = 0.0;
};

struct GestureConfig {
    double edgeThreshold = 0.12;
    double cornerThreshold = 0.16;
    double maxTapDrift = 0.04;
    uint64_t doubleTapMaxMs = 350;
    uint64_t bottomSwipeCooldownMs = 400;
    double bottomSwipeMinDelta = 0.06;
    double continuousSwipeStep = 0.02;
};

class GestureEngine {
public:
    explicit GestureEngine(const GestureConfig& config = GestureConfig{});

    void setConfig(const GestureConfig& config);
    const GestureConfig& config() const { return config_; }

    // Procesa un frame de contactos HID y devuelve los gestos detectados.
    std::vector<GestureEvent> processContacts(const std::vector<TouchContact>& contacts, uint64_t nowMs);

    static std::string edgeToString(EdgeZone edge);
    static std::string cornerToString(CornerZone corner);

private:
    enum class TouchPhase {
        Idle,
        BlockedMultiTouch,
        IgnoredCenter,
        CandidateCorner,
        ActiveEdgeSwipe
    };

    GestureConfig config_;
    TouchPhase phase_ = TouchPhase::Idle;

    uint32_t trackedId_ = 0;
    double startX_ = 0.0;
    double startY_ = 0.0;
    double lastX_ = 0.0;
    double lastY_ = 0.0;
    double accumDelta_ = 0.0;
    double maxDrift_ = 0.0;

    CornerZone startCorner_ = CornerZone::None;
    EdgeZone activeEdge_ = EdgeZone::None;

    // Estado para doble toque en esquina
    CornerZone lastTapCorner_ = CornerZone::None;
    uint64_t lastTapUpMs_ = 0;
    bool hasPendingTap_ = false;

    // Cooldown para borde inferior (Next/Prev track)
    uint64_t lastBottomTriggerMs_ = 0;
    bool bottomTriggeredThisTouch_ = false;

    CornerZone detectCorner(double x, double y) const;
    EdgeZone detectEdge(double x, double y) const;
    EdgeZone resolveEdgeFromCorner(CornerZone corner, double dx, double dy) const;
    void resetTouchState();
};
