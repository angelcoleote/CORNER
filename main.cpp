#include "touchpad.hpp"

#include <windows.h>
#include <iomanip>
#include <iostream>
#include <vector>

namespace {
TouchpadReader g_reader;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_INPUT: {
            std::vector<TouchContact> contacts;
            if (g_reader.handleRawInput(reinterpret_cast<HRAWINPUT>(lParam), contacts)) {
                for (const auto& c : contacts) {
                    std::cout << "[Touch] ID=" << c.contactId
                              << " | State=" << (c.tipDown ? "Down" : "Up  ")
                              << " | normX=" << std::fixed << std::setprecision(4) << c.normX
                              << " | normY=" << std::fixed << std::setprecision(4) << c.normY
                              << " | raw=(" << c.rawX << "," << c.rawY << ")"
                              << " | X:[" << c.minX << ".." << c.maxX << "]"
                              << " Y:[" << c.minY << ".." << c.maxY << "]\n";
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

    const char* className = "TouchpadDiagMessageWindow";
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = className;

    if (!RegisterClassExA(&wc)) {
        std::cerr << "[ERROR] RegisterClassExA fallo. Codigo: " << GetLastError() << "\n";
        return 1;
    }

    // Ventana oculta (message-only) para recibir WM_INPUT en segundo plano
    HWND hwnd = CreateWindowExA(
        0, className, "TouchpadDiag", 0,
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

    std::cout << "=== Fase 1: Diagnostico Precision Touchpad (Raw Input HID) ===\n";
    std::cout << "Toca el touchpad (1 o varios dedos, bordes y esquinas).\n";
    std::cout << "Presiona Ctrl+C en esta consola para salir.\n\n";

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    return 0;
}
