#include "telemetry_server.hpp"
#include "config.hpp"
#include "gesture_engine.hpp"
#include "system_actions.hpp"
#include "touchpad.hpp"
#include "ui_asset.hpp"
#include "resource.hpp"
#include "nlohmann/json.hpp"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {
constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT WM_APP_RELOAD_AND_BROADCAST = WM_APP + 2;
constexpr UINT WM_APP_SET_PAUSE = WM_APP + 3;
constexpr UINT WM_APP_BROADCAST_STATE = WM_APP + 4;
constexpr UINT WM_APP_OPEN_UI = WM_APP + 5;
constexpr UINT_PTR kTimerHotReloadId = 1;

constexpr UINT ID_TRAY_OPEN_UI = 1000;
constexpr UINT ID_TRAY_PAUSE = 1001;
constexpr UINT ID_TRAY_AUTOSTART = 1002;
constexpr UINT ID_TRAY_OPEN_CONFIG = 1003;
constexpr UINT ID_TRAY_RELOAD_CONFIG = 1004;
constexpr UINT ID_TRAY_EXIT = 1005;

constexpr const char* kRunRegPath = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const char* kRunValueName = "CORNER";

UINT g_wmTaskbarCreated = 0;
HWND g_hwnd = nullptr;

TouchpadReader g_reader;
GestureEngine g_gestureEngine;
SystemActions g_actions;
TelemetryServer g_telemetry;
AppConfig g_config;
std::unique_ptr<ConfigWatcher> g_watcher;
std::string g_configPath;
std::mutex g_ioMutex;
std::atomic<bool> g_paused{false};
NOTIFYICONDATAW g_nid{};
HICON g_hIconActive = nullptr;
HICON g_hIconPaused = nullptr;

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
        std::string cmd = "\"" + getExecutablePath() + "\" --minimized";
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
    bool paused = g_paused.load();
    const wchar_t* tip = paused
        ? L"CORNER \u2014 Pausado"
        : L"CORNER \u2014 Activo";
    wcsncpy_s(g_nid.szTip, tip, _TRUNCATE);
    g_nid.hIcon = paused ? g_hIconPaused : g_hIconActive;
    g_nid.uFlags = NIF_TIP | NIF_ICON;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

std::string buildStateJson() {
    nlohmann::json cfgJson = nlohmann::json::object();
    {
        std::lock_guard<std::mutex> lock(g_ioMutex);
        std::ifstream ifs(g_configPath, std::ios::binary);
        if (ifs.is_open()) {
            try {
                ifs >> cfgJson;
            } catch (...) {
                cfgJson = nlohmann::json::object();
            }
        }
    }
    nlohmann::json out = {
        {"type", "state"},
        {"paused", g_paused.load()},
        {"autostart", isAutoStartEnabled()},
        {"config", cfgJson}
    };
    return out.dump();
}

void broadcastState() {
    if (g_telemetry.hasClients()) {
        g_telemetry.broadcastText(buildStateJson());
    }
}

void openUiWindow() {
    HINSTANCE res = ShellExecuteA(
        nullptr, "open", "msedge.exe",
        "--app=http://127.0.0.1:8765",
        nullptr, SW_SHOWNORMAL
    );
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        ShellExecuteA(nullptr, "open", "http://127.0.0.1:8765", nullptr, nullptr, SW_SHOWNORMAL);
    }
}

void ensureStartMenuShortcut() {
    wchar_t programsDir[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, SHGFP_TYPE_CURRENT, programsDir))) {
        return;
    }

    wchar_t exePath[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;

    std::wstring exeDir(exePath);
    size_t slash = exeDir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        exeDir.resize(slash);
    }

    std::wstring lnkPath = std::wstring(programsDir) + L"\\CORNER.lnk";

    IShellLinkW* psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, reinterpret_cast<void**>(&psl));
    if (SUCCEEDED(hr) && psl) {
        psl->SetPath(exePath);
        psl->SetWorkingDirectory(exeDir.c_str());
        psl->SetDescription(L"CORNER - Control de Bordes y Esquinas para Touchpad");
        psl->SetIconLocation(exePath, 0);

        IPersistFile* ppf = nullptr;
        if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
            ppf->Save(lnkPath.c_str(), TRUE);
            ppf->Release();
        }
        psl->Release();
    }
}

void addTrayIcon(HWND hwnd) {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    if (!g_hIconActive) {
        g_hIconActive = static_cast<HICON>(LoadImageW(
            hInst, MAKEINTRESOURCEW(IDI_TRAY_ACTIVE), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
        if (!g_hIconActive) g_hIconActive = LoadIconA(nullptr, IDI_APPLICATION);
    }
    if (!g_hIconPaused) {
        g_hIconPaused = static_cast<HICON>(LoadImageW(
            hInst, MAKEINTRESOURCEW(IDI_TRAY_PAUSED), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
        if (!g_hIconPaused) g_hIconPaused = g_hIconActive;
    }

    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = g_paused.load() ? g_hIconPaused : g_hIconActive;
    wcsncpy_s(g_nid.szTip, g_paused.load() ? L"CORNER \u2014 Pausado" : L"CORNER \u2014 Activo", _TRUNCATE);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

void removeTrayIcon() {
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
}

void reloadConfiguration() {
    AppConfig loaded;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(g_ioMutex);
        ok = AppConfig::loadFromFile(g_configPath, loaded);
    }
    if (ok) {
        g_config = std::move(loaded);
        g_gestureEngine.setConfig(g_config.gesture);
    }
}

void showContextMenu(HWND hwnd) {
    POINT pt{};
    GetCursorPos(&pt);

    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN_UI, L"Abrir CORNER");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_PAUSE, g_paused.load() ? L"Reanudar" : L"Pausar");
    AppendMenuW(menu, MF_STRING | (isAutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_AUTOSTART, L"Iniciar con Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN_CONFIG, L"Abrir config.json");
    AppendMenuW(menu, MF_STRING, ID_TRAY_RELOAD_CONFIG, L"Recargar configuracion");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Salir");
    SetMenuDefaultItem(menu, ID_TRAY_OPEN_UI, FALSE);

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

                if (g_paused.load()) {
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
                broadcastState();
            }
            return 0;

        case WM_APP_RELOAD_AND_BROADCAST:
            reloadConfiguration();
            if (g_watcher) g_watcher->hasChanged();
            broadcastState();
            return 0;

        case WM_APP_SET_PAUSE:
            g_paused.store(wParam != 0);
            updateTrayTooltip();
            broadcastState();
            return 0;

        case WM_APP_BROADCAST_STATE:
            broadcastState();
            return 0;

        case WM_APP_OPEN_UI:
            openUiWindow();
            return 0;

        case WM_TRAYICON:
            if (lParam == WM_LBUTTONDBLCLK) {
                openUiWindow();
            } else if (lParam == WM_RBUTTONUP || lParam == WM_LBUTTONUP || lParam == WM_CONTEXTMENU) {
                showContextMenu(hwnd);
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case ID_TRAY_OPEN_UI:
                    openUiWindow();
                    break;
                case ID_TRAY_PAUSE:
                    g_paused.store(!g_paused.load());
                    updateTrayTooltip();
                    broadcastState();
                    break;
                case ID_TRAY_AUTOSTART:
                    setAutoStartEnabled(!isAutoStartEnabled());
                    broadcastState();
                    break;
                case ID_TRAY_OPEN_CONFIG:
                    ShellExecuteA(nullptr, "open", g_configPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    break;
                case ID_TRAY_RELOAD_CONFIG:
                    reloadConfiguration();
                    broadcastState();
                    break;
                case ID_TRAY_EXIT:
                    DestroyWindow(hwnd);
                    break;
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTimerHotReloadId);
            removeTrayIcon();
            if (g_hIconPaused && g_hIconPaused != g_hIconActive) DestroyIcon(g_hIconPaused);
            if (g_hIconActive) DestroyIcon(g_hIconActive);
            g_hIconActive = nullptr;
            g_hIconPaused = nullptr;
            g_telemetry.stop();
            g_actions.shutdown();
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}
} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR lpCmdLine, int) {
    bool startMinimized = (lpCmdLine && std::strstr(lpCmdLine, "--minimized") != nullptr);

    HANDLE mutex = CreateMutexA(nullptr, TRUE, "CornerEdgeControlMutex");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!startMinimized) {
            HWND existing = FindWindowW(L"CornerHiddenWindow", L"CORNER");
            if (existing) {
                PostMessageW(existing, WM_APP_OPEN_UI, 0, 0);
            }
        }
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

    const wchar_t* className = L"CornerHiddenWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.lpszClassName = className;

    if (!RegisterClassExW(&wc)) {
        g_actions.shutdown();
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    // Ventana oculta top-level (necesaria para mensajes de System Tray y WM_INPUT)
    HWND hwnd = CreateWindowExW(
        0, className, L"CORNER", 0,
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

    g_hwnd = hwnd;
    addTrayIcon(hwnd);

    g_telemetry.setHttpHandler([](const std::string& method,
                                  const std::string& path,
                                  const std::string& body) -> HttpResponse {
        if (method == "GET" && (path == "/" || path == "/index.html")) {
            return {
                200, "OK", "text/html; charset=utf-8",
                std::string(reinterpret_cast<const char*>(kUiHtmlBytes), kUiHtmlSize)
            };
        }
        if (method == "GET" && path == "/api/state") {
            return {200, "OK", "application/json; charset=utf-8", buildStateJson()};
        }
        if (method == "POST" && path == "/api/config") {
            try {
                nlohmann::json parsed = nlohmann::json::parse(body);
                if (!parsed.is_object()) {
                    return {400, "Bad Request", "application/json; charset=utf-8", "{\"error\":\"invalid_object\"}"};
                }
                {
                    std::lock_guard<std::mutex> lock(g_ioMutex);
                    std::ofstream ofs(g_configPath, std::ios::binary | std::ios::trunc);
                    if (!ofs.is_open()) {
                        return {500, "Internal Server Error", "application/json; charset=utf-8", "{\"error\":\"write_failed\"}"};
                    }
                    ofs << parsed.dump(2) << "\n";
                }
                if (g_hwnd) {
                    PostMessageW(g_hwnd, WM_APP_RELOAD_AND_BROADCAST, 0, 0);
                }
                return {200, "OK", "application/json; charset=utf-8", "{\"ok\":true}"};
            } catch (...) {
                return {400, "Bad Request", "application/json; charset=utf-8", "{\"error\":\"invalid_json\"}"};
            }
        }
        if (method == "POST" && path == "/api/pause") {
            bool nextPaused = !g_paused.load();
            if (!body.empty()) {
                try {
                    auto j = nlohmann::json::parse(body);
                    if (j.contains("paused") && j["paused"].is_boolean()) {
                        nextPaused = j["paused"].get<bool>();
                    }
                } catch (...) {}
            }
            if (g_hwnd) {
                PostMessageW(g_hwnd, WM_APP_SET_PAUSE, nextPaused ? 1 : 0, 0);
            }
            return {200, "OK", "application/json; charset=utf-8",
                    std::string("{\"ok\":true,\"paused\":") + (nextPaused ? "true}" : "false}")};
        }
        if (method == "POST" && path == "/api/autostart") {
            bool nextEnabled = !isAutoStartEnabled();
            if (!body.empty()) {
                try {
                    auto j = nlohmann::json::parse(body);
                    if (j.contains("enabled") && j["enabled"].is_boolean()) {
                        nextEnabled = j["enabled"].get<bool>();
                    }
                } catch (...) {}
            }
            bool ok = setAutoStartEnabled(nextEnabled);
            if (g_hwnd) {
                PostMessageW(g_hwnd, WM_APP_BROADCAST_STATE, 0, 0);
            }
            return {ok ? 200 : 500, ok ? "OK" : "Internal Server Error",
                    "application/json; charset=utf-8",
                    std::string("{\"ok\":") + (ok ? "true" : "false") + ",\"autostart\":" + (isAutoStartEnabled() ? "true}" : "false}")};
        }
        return {404, "Not Found", "application/json; charset=utf-8", "{\"error\":\"not_found\"}"};
    });

    g_telemetry.start(8765);
    ensureStartMenuShortcut();
    if (!startMinimized) {
        openUiWindow();
    }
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
