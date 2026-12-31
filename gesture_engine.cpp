#include "gesture_engine.hpp"

#include <algorithm>
#include <cmath>

GestureEngine::GestureEngine(const GestureConfig& config) : config_(config) {}

void GestureEngine::setConfig(const GestureConfig& config) {
    config_ = config;
}

std::string GestureEngine::edgeToString(EdgeZone edge) {
    switch (edge) {
        case EdgeZone::Left:   return "Left";
        case EdgeZone::Right:  return "Right";
        case EdgeZone::Top:    return "Top";
        case EdgeZone::Bottom: return "Bottom";
        default:               return "None";
    }
}

std::string GestureEngine::cornerToString(CornerZone corner) {
    switch (corner) {
        case CornerZone::TopLeft:     return "TopLeft";
        case CornerZone::TopRight:    return "TopRight";
        case CornerZone::BottomLeft:  return "BottomLeft";
        case CornerZone::BottomRight: return "BottomRight";
        default:                      return "None";
    }
}

CornerZone GestureEngine::detectCorner(double x, double y) const {
    const double c = config_.cornerThreshold;
    const bool left = (x < c);
    const bool right = (x > 1.0 - c);
    const bool top = (y < c);
    const bool bottom = (y > 1.0 - c);

    if (left && top) return CornerZone::TopLeft;
    if (right && top) return CornerZone::TopRight;
    if (left && bottom) return CornerZone::BottomLeft;
    if (right && bottom) return CornerZone::BottomRight;
    return CornerZone::None;
}

EdgeZone GestureEngine::detectEdge(double x, double y) const {
    const double e = config_.edgeThreshold;
    if (x > 1.0 - e) return EdgeZone::Right;
    if (x < e) return EdgeZone::Left;
    if (y < e) return EdgeZone::Top;
    if (y > 1.0 - e) return EdgeZone::Bottom;
    return EdgeZone::None;
}

EdgeZone GestureEngine::resolveEdgeFromCorner(CornerZone corner, double dx, double dy) const {
    const bool verticalDominant = std::abs(dy) >= std::abs(dx);
    switch (corner) {
        case CornerZone::TopLeft:
            return verticalDominant ? EdgeZone::Left : EdgeZone::Top;
        case CornerZone::TopRight:
            return verticalDominant ? EdgeZone::Right : EdgeZone::Top;
        case CornerZone::BottomLeft:
            return verticalDominant ? EdgeZone::Left : EdgeZone::Bottom;
        case CornerZone::BottomRight:
            return verticalDominant ? EdgeZone::Right : EdgeZone::Bottom;
        default:
            return EdgeZone::None;
    }
}

void GestureEngine::resetTouchState() {
    phase_ = TouchPhase::Idle;
    trackedId_ = 0;
    accumDelta_ = 0.0;
    maxDrift_ = 0.0;
    startCorner_ = CornerZone::None;
    activeEdge_ = EdgeZone::None;
    bottomTriggeredThisTouch_ = false;
}

std::vector<GestureEvent> GestureEngine::processContacts(const std::vector<TouchContact>& contacts, uint64_t nowMs) {
    std::vector<GestureEvent> events;
    if (contacts.empty()) {
        return events;
    }

    int downCount = 0;
    const TouchContact* singleDown = nullptr;
    const TouchContact* trackedUp = nullptr;

    for (const auto& c : contacts) {
        if (c.tipDown) {
            ++downCount;
            singleDown = &c;
        } else if (phase_ != TouchPhase::Idle && c.contactId == trackedId_) {
            trackedUp = &c;
        }
    }

    // Regla anti-falsos positivos: si hay >1 dedo apoyado, bloquear todo hasta que suelten todos.
    if (downCount > 1) {
        phase_ = TouchPhase::BlockedMultiTouch;
        hasPendingTap_ = false;
        return events;
    }

    // Ningun dedo presionado en este frame
    if (downCount == 0) {
        if (phase_ == TouchPhase::CandidateCorner && trackedUp != nullptr) {
            double dist = std::hypot(trackedUp->normX - startX_, trackedUp->normY - startY_);
            maxDrift_ = std::max(maxDrift_, dist);

            if (maxDrift_ < config_.maxTapDrift) {
                if (hasPendingTap_ &&
                    lastTapCorner_ == startCorner_ &&
                    (nowMs - lastTapUpMs_) <= config_.doubleTapMaxMs) {
                    GestureEvent ev;
                    ev.type = GestureType::CornerDoubleTap;
                    ev.corner = startCorner_;
                    events.push_back(ev);
                    hasPendingTap_ = false;
                } else {
                    hasPendingTap_ = true;
                    lastTapCorner_ = startCorner_;
                    lastTapUpMs_ = nowMs;
                }
            } else {
                hasPendingTap_ = false;
            }
        }
        resetTouchState();
        return events;
    }

    // Exactamente 1 dedo apoyado
    const TouchContact& c = *singleDown;

    if (phase_ == TouchPhase::BlockedMultiTouch) {
        // Seguimos bloqueados hasta que levanten todos los dedos (downCount == 0)
        return events;
    }

    if (phase_ == TouchPhase::Idle) {
        // Nuevo toque: debe iniciar en esquina o borde para ser valido
        trackedId_ = c.contactId;
        startX_ = c.normX;
        startY_ = c.normY;
        lastX_ = c.normX;
        lastY_ = c.normY;
        accumDelta_ = 0.0;
        maxDrift_ = 0.0;
        bottomTriggeredThisTouch_ = false;

        CornerZone corner = detectCorner(c.normX, c.normY);
        if (corner != CornerZone::None) {
            phase_ = TouchPhase::CandidateCorner;
            startCorner_ = corner;
            return events;
        }

        EdgeZone edge = detectEdge(c.normX, c.normY);
        if (edge != EdgeZone::None) {
            phase_ = TouchPhase::ActiveEdgeSwipe;
            activeEdge_ = edge;
            hasPendingTap_ = false;
            return events;
        }

        phase_ = TouchPhase::IgnoredCenter;
        hasPendingTap_ = false;
        return events;
    }

    // Si cambio el contactId sin haber pasado por Idle, reiniciar seguimiento
    if (c.contactId != trackedId_) {
        resetTouchState();
        return processContacts(contacts, nowMs);
    }

    if (phase_ == TouchPhase::IgnoredCenter) {
        return events;
    }

    double dxTotal = c.normX - startX_;
    double dyTotal = c.normY - startY_;
    double dist = std::hypot(dxTotal, dyTotal);
    maxDrift_ = std::max(maxDrift_, dist);

    // Transicion de Esquina -> EdgeSwipe si el usuario desliza mas alla de maxTapDrift
    if (phase_ == TouchPhase::CandidateCorner) {
        if (maxDrift_ >= config_.maxTapDrift) {
            EdgeZone resolved = resolveEdgeFromCorner(startCorner_, dxTotal, dyTotal);
            if (resolved != EdgeZone::None) {
                phase_ = TouchPhase::ActiveEdgeSwipe;
                activeEdge_ = resolved;
                hasPendingTap_ = false;
                accumDelta_ = (resolved == EdgeZone::Left || resolved == EdgeZone::Right) ? dyTotal : dxTotal;
            } else {
                phase_ = TouchPhase::IgnoredCenter;
            }
        }
        lastX_ = c.normX;
        lastY_ = c.normY;
        if (phase_ != TouchPhase::ActiveEdgeSwipe) {
            return events;
        }
    }

    // Procesamiento de EdgeSwipe activo
    if (phase_ == TouchPhase::ActiveEdgeSwipe) {
        double stepDelta = (activeEdge_ == EdgeZone::Left || activeEdge_ == EdgeZone::Right)
                               ? (c.normY - lastY_)
                               : (c.normX - lastX_);

        lastX_ = c.normX;
        lastY_ = c.normY;
        accumDelta_ += stepDelta;

        if (activeEdge_ == EdgeZone::Bottom) {
            if (!bottomTriggeredThisTouch_ &&
                std::abs(accumDelta_) >= config_.bottomSwipeMinDelta &&
                (nowMs - lastBottomTriggerMs_) >= config_.bottomSwipeCooldownMs) {
                GestureEvent ev;
                ev.type = GestureType::EdgeSwipe;
                ev.edge = EdgeZone::Bottom;
                ev.delta = (accumDelta_ > 0.0) ? 1.0 : -1.0;
                events.push_back(ev);

                lastBottomTriggerMs_ = nowMs;
                bottomTriggeredThisTouch_ = true;
                accumDelta_ = 0.0;
            }
        } else {
            // Bordes continuos (Left, Right, Top)
            while (std::abs(accumDelta_) >= config_.continuousSwipeStep) {
                double dir = (accumDelta_ > 0.0) ? 1.0 : -1.0;
                GestureEvent ev;
                ev.type = GestureType::EdgeSwipe;
                ev.edge = activeEdge_;
                ev.delta = dir * config_.continuousSwipeStep;
                events.push_back(ev);
                accumDelta_ -= dir * config_.continuousSwipeStep;
            }
        }
    }

    return events;
}
