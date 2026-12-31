#include "telemetry_server.hpp"
#include "config.hpp"
#include "gesture_engine.hpp"
#include "system_actions.hpp"
#include "touchpad.hpp"

#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {
constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT_PTR kTimerHotReloadId = 1;

constexpr UINT ID_TRAY_PAUSE = 1001;
constexpr UINT ID_TRAY_AUTOSTART = 1002;
constexpr UINT ID_TRAY_OPEN_CONFIG = 1003;
constexpr UINT ID_TRAY_RELOAD_CONFIG = 1004;
constexpr UINT ID_TRAY_EXIT = 1005;

constexpr const char* kRunRegPath = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const char* kRunValueName = "BrinkTouchpad";

UINT g_wmTaskbarCreated = 0;

TouchpadReader g_reader;
GestureEngine g_gestureEngine;
SystemActions g_actions;
TelemetryServer g_telemetry;
AppConfig g_config;
std::unique_ptr<ConfigWatcher> g_watcher;
std::string g_configPath;
bool g_paused = false;
NOTIFYICONDATAW g_nid{};

std::string getExecutablePath() {
    char buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    return std::string(buf, len);
}

std::string getExecutableDir() {
    std::string path = getExecutablePath();
    size_t pos = path.find_last_of("\\/");
    return (pos != std::string::npos) ? path.substr(0, pos) : ".";
}

bool isAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG res = RegQueryValueExA(hKey, kRunValueName, nullptr, &type, nullptr, &size);
    RegCloseKey(hKey);
    return (res == ERROR_SUCCESS && size > 0);
}

bool setAutoStartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    LONG res = ERROR_SUCCESS;
    if (enable) {
        std::string cmd = "\"" + getExecutablePath() + "\"";
        res = RegSetValueExA(
            hKey, kRunValueName, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(cmd.c_str()),
            static_cast<DWORD>(cmd.size() + 1)
        );
    } else {
        res = RegDeleteValueA(hKey, kRunValueName);
        if (res == ERROR_FILE_NOT_FOUND) res = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return res == ERROR_SUCCESS;
}

void updateTrayTooltip() {
    const wchar_t* tip = g_paused
        ? L"Brink Touchpad (Pausado)"
        : L"Brink Touchpad (Activo)";
    wcsncpy_s(g_nid.szTip, tip, _TRUNCATE);
    g_nid.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void addTrayIcon(HWND hwnd) {
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIconA(nullptr, IDI_APPLICATION);
    wcsncpy_s(g_nid.szTip, L"Brink Touchpad (Activo)", _TRUNCATE);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

void removeTrayIcon() {
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
}

void reloadConfiguration() {
    AppConfig loaded;
    if (AppConfig::loadFromFile(g_configPath, loaded)) {
        g_config = std::move(loaded);
        g_gestureEngine.setConfig(g_config.gesture);
    }
}

void showContextMenu(HWND hwnd) {
    POINT pt{};
    GetCursorPos(&pt);

    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, ID_TRAY_PAUSE, g_paused ? L"Reanudar" : L"Pausar");
    AppendMenuW(menu, MF_STRING | (isAutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_AUTOSTART, L"Iniciar con Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN_CONFIG, L"Abrir config.json");
    AppendMenuW(menu, MF_STRING, ID_TRAY_RELOAD_CONFIG, L"Recargar configuracion");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Salir");

    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                   pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_wmTaskbarCreated != 0 && msg == g_wmTaskbarCreated) {
        addTrayIcon(hwnd);
        updateTrayTooltip();
        return 0;
    }

    switch (msg) {
        case WM_INPUT: {
            std::vector<TouchContact> contacts;
            if (g_reader.handleRawInput(reinterpret_cast<HRAWINPUT>(lParam), contacts)) {
                if (g_telemetry.hasClients() && !contacts.empty()) {
                    const auto& c = contacts[0];
                    char jsonBuf[160];
                    std::snprintf(jsonBuf, sizeof(jsonBuf),
                                  "{\"type\":\"touch\",\"id\":%u,\"x\":%.4f,\"y\":%.4f,\"down\":%s}",
                                  c.contactId, c.normX, c.normY, c.tipDown ? "true" : "false");
                    g_telemetry.broadcastText(jsonBuf);
                }

                if (g_paused) {
                    return 0;
                }

                ULONGLONG nowMs = GetTickCount64();
                auto events = g_gestureEngine.processContacts(contacts, nowMs);
                for (const auto& ev : events) {
                    g_actions.executeGesture(ev, g_config);
                    if (g_telemetry.hasClients()) {
                        std::string zName;
                        if (ev.type == GestureType::CornerDoubleTap) {
                            zName = "corner" + GestureEngine::cornerToString(ev.corner);
                        } else {
                            zName = "edge" + GestureEngine::edgeToString(ev.edge);
                        }
                        g_telemetry.broadcastText("{\"type\":\"gesture\",\"zone\":\"" + zName + "\"}");
                    }
                }
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == kTimerHotReloadId && g_watcher && g_watcher->hasChanged()) {
                reloadConfiguration();
            }
            return 0;

        case WM_TRAYICON:
            if (lParam == WM_RBUTTONUP || lParam == WM_LBUTTONUP || lParam == WM_CONTEXTMENU) {
                showContextMenu(hwnd);
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case ID_TRAY_PAUSE:
                    g_paused = !g_paused;
                    updateTrayTooltip();
                    break;
                case ID_TRAY_AUTOSTART:
                    setAutoStartEnabled(!isAutoStartEnabled());
                    break;
                case ID_TRAY_OPEN_CONFIG:
                    ShellExecuteA(nullptr, "open", g_configPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    break;
                case ID_TRAY_RELOAD_CONFIG:
                    reloadConfiguration();
                    break;
                case ID_TRAY_EXIT:
                    DestroyWindow(hwnd);
                    break;
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTimerHotReloadId);
            removeTrayIcon();
            g_telemetry.stop();
            g_actions.shutdown();
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}
} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int) {
    HANDLE mutex = CreateMutexA(nullptr, TRUE, "BrinkTouchpadEdgeControlMutex");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    g_configPath = getExecutableDir() + "\\config.json";
    AppConfig::saveDefaultsIfMissing(g_configPath);
    g_config = AppConfig::defaults();
    reloadConfiguration();
    g_gestureEngine.setConfig(g_config.gesture);
    g_watcher = std::make_unique<ConfigWatcher>(g_configPath);

    if (!g_actions.init()) {
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    const wchar_t* className = L"BrinkTouchpadHiddenWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = className;

    if (!RegisterClassExW(&wc)) {
        g_actions.shutdown();
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    // Ventana oculta top-level (necesaria para mensajes de System Tray y WM_INPUT)
    HWND hwnd = CreateWindowExW(
        0, className, L"Brink Touchpad", 0,
        0, 0, 0, 0,
        nullptr, nullptr, hInstance, nullptr
    );

    if (!hwnd) {
        g_actions.shutdown();
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    if (!g_reader.registerDevice(hwnd)) {
        DestroyWindow(hwnd);
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    addTrayIcon(hwnd);
    g_telemetry.start(8765);
    SetTimer(hwnd, kTimerHotReloadId, 1000, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return static_cast<int>(msg.wParam);
}
