#include "gesture_engine.hpp"
#include "touchpad.hpp"

#include <windows.h>
#include <iomanip>
#include <iostream>
#include <vector>

namespace {
TouchpadReader g_reader;
GestureEngine g_gestureEngine;
bool g_wasDown = false;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_INPUT: {
            std::vector<TouchContact> contacts;
            if (g_reader.handleRawInput(reinterpret_cast<HRAWINPUT>(lParam), contacts)) {
                bool anyDown = false;
                for (const auto& c : contacts) {
                    if (c.tipDown) {
                        anyDown = true;
                        if (!g_wasDown) {
                            std::cout << "[START] normX=" << std::fixed << std::setprecision(4) << c.normX
                                      << " | normY=" << std::fixed << std::setprecision(4) << c.normY << "\n";
                        }
                        break;
                    }
                }
                g_wasDown = anyDown;

                ULONGLONG nowMs = GetTickCount64();
                auto events = g_gestureEngine.processContacts(contacts, nowMs);
                for (const auto& ev : events) {
                    if (ev.type == GestureType::CornerDoubleTap) {
                        std::cout << "[GESTURE] CornerDoubleTap | Corner="
                                  << GestureEngine::cornerToString(ev.corner) << "\n";
                    } else {
                        std::string dir;
                        if (ev.edge == EdgeZone::Left || ev.edge == EdgeZone::Right) {
                            dir = (ev.delta < 0.0) ? "UP" : "DOWN";
                        } else {
                            dir = (ev.delta > 0.0) ? "RIGHT" : "LEFT";
                        }
                        std::cout << "[GESTURE] EdgeSwipe       | Edge="
                                  << std::setw(6) << std::left << GestureEngine::edgeToString(ev.edge)
                                  << " | Dir=" << std::setw(5) << dir
                                  << " | delta=" << std::fixed << std::setprecision(4) << ev.delta << "\n";
                    }
                }
            }
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProc(hwnd, msg, wParam, lParam);
    }
}
} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);

    const char* className = "TouchpadGestureDiagWindow";
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = className;

    if (!RegisterClassExA(&wc)) {
        std::cerr << "[ERROR] RegisterClassExA fallo. Codigo: " << GetLastError() << "\n";
        return 1;
    }

    HWND hwnd = CreateWindowExA(
        0, className, "TouchpadGestureDiag", 0,
        0, 0, 0, 0,
        HWND_MESSAGE, nullptr, wc.hInstance, nullptr
    );

    if (!hwnd) {
        std::cerr << "[ERROR] CreateWindowExA fallo. Codigo: " << GetLastError() << "\n";
        return 1;
    }

    if (!g_reader.registerDevice(hwnd)) {
        std::cerr << "[ERROR] No se pudo registrar el Precision Touchpad.\n";
        return 1;
    }

    std::cout << "=== Fase 2: Diagnostico de Gestos (EdgeSwipe + CornerDoubleTap) ===\n";
    std::cout << "Prueba:\n";
    std::cout << "  - Deslizar en bordes Izquierdo/Derecho (arriba/abajo)\n";
    std::cout << "  - Deslizar en bordes Superior/Inferior (izquierda/derecha)\n";
    std::cout << "  - Doble toque rapido en las 4 esquinas\n";
    std::cout << "  - Tocar el centro y salir al borde (debe ignorarse)\n";
    std::cout << "  - Usar 2 dedos en el borde (debe ignorarse)\n";
    std::cout << "Presiona Ctrl+C para salir.\n\n";

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    return 0;
}
