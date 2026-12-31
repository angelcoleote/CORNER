#pragma once

#include <windows.h>
#include <cstdint>
#include <unordered_map>
#include <vector>

// Necesario antes de hidpi.h / hidsdi.h en MinGW
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}

struct TouchContact {
    uint32_t contactId = 0;
    LONG rawX = 0;
    LONG rawY = 0;
    LONG minX = 0;
    LONG maxX = 1;
    LONG minY = 0;
    LONG maxY = 1;
    double normX = 0.0;
    double normY = 0.0;
    bool tipDown = false;
};

class TouchpadReader {
public:
    TouchpadReader() = default;
    ~TouchpadReader() = default;

    // Registra el Precision Touchpad (UsagePage 0x0D, Usage 0x05) en segundo plano.
    bool registerDevice(HWND hwnd);

    // Procesa un mensaje WM_INPUT y extrae los contactos del reporte HID.
    // Devuelve true si el evento proviene de un Precision Touchpad válido.
    bool handleRawInput(HRAWINPUT rawInputHandle, std::vector<TouchContact>& outContacts);

private:
    struct ContactCollection {
        USHORT linkCollection = 0;
        LONG minX = 0;
        LONG maxX = 1;
        LONG minY = 0;
        LONG maxY = 1;
        bool hasX = false;
        bool hasY = false;
        bool hasContactId = false;
        bool hasTipSwitch = false;
    };

    struct DeviceCache {
        std::vector<uint8_t> preparsedBuffer;
        PHIDP_PREPARSED_DATA preparsed = nullptr;
        HIDP_CAPS caps{};
        std::vector<ContactCollection> collections;
        bool hasContactCount = false;
        USHORT contactCountCollection = 0;
        bool valid = false;
    };

    std::unordered_map<HANDLE, DeviceCache> deviceCache_;

    DeviceCache* getOrLoadDevice(HANDLE hDevice);
    static double normalize(LONG value, LONG minVal, LONG maxVal);
};
