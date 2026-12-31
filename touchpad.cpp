#include "touchpad.hpp"

#include <algorithm>
#include <iostream>
#include <map>

namespace {
constexpr USAGE kPageGenericDesktop = 0x01;
constexpr USAGE kUsageX = 0x30;
constexpr USAGE kUsageY = 0x31;

constexpr USAGE kPageDigitizers = 0x0D;
constexpr USAGE kUsageTouchPad = 0x05;
constexpr USAGE kUsageTipSwitch = 0x42;
constexpr USAGE kUsageContactId = 0x51;
constexpr USAGE kUsageContactCount = 0x54;

double clamp01(double v) {
    return std::max(0.0, std::min(1.0, v));
}
} // namespace

bool TouchpadReader::registerDevice(HWND hwnd) {
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = kPageDigitizers;
    rid.usUsage = kUsageTouchPad;
    rid.dwFlags = RIDEV_INPUTSINK;
    rid.hwndTarget = hwnd;

    if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        std::cerr << "[ERROR] RegisterRawInputDevices fallo. Codigo: " << GetLastError() << "\n";
        return false;
    }
    return true;
}

double TouchpadReader::normalize(LONG value, LONG minVal, LONG maxVal) {
    if (maxVal <= minVal) {
        return 0.0;
    }
    double norm = static_cast<double>(value - minVal) / static_cast<double>(maxVal - minVal);
    return clamp01(norm);
}

TouchpadReader::DeviceCache* TouchpadReader::getOrLoadDevice(HANDLE hDevice) {
    auto it = deviceCache_.find(hDevice);
    if (it != deviceCache_.end()) {
        return it->second.valid ? &it->second : nullptr;
    }

    DeviceCache cache;

    UINT preparsedSize = 0;
    if (GetRawInputDeviceInfoA(hDevice, RIDI_PREPARSEDDATA, nullptr, &preparsedSize) != 0 || preparsedSize == 0) {
        deviceCache_[hDevice] = std::move(cache);
        return nullptr;
    }

    cache.preparsedBuffer.resize(preparsedSize);
    if (GetRawInputDeviceInfoA(hDevice, RIDI_PREPARSEDDATA, cache.preparsedBuffer.data(), &preparsedSize) == static_cast<UINT>(-1)) {
        deviceCache_[hDevice] = std::move(cache);
        return nullptr;
    }

    cache.preparsed = reinterpret_cast<PHIDP_PREPARSED_DATA>(cache.preparsedBuffer.data());
    if (HidP_GetCaps(cache.preparsed, &cache.caps) != HIDP_STATUS_SUCCESS) {
        deviceCache_[hDevice] = std::move(cache);
        return nullptr;
    }

    // Verificar que sea un Precision Touchpad (0x0D / 0x05)
    if (cache.caps.UsagePage != kPageDigitizers || cache.caps.Usage != kUsageTouchPad) {
        deviceCache_[hDevice] = std::move(cache);
        return nullptr;
    }

    std::map<USHORT, ContactCollection> colMap;

    // Leer ValueCaps para X, Y, Contact ID y Contact Count
    USHORT numValueCaps = cache.caps.NumberInputValueCaps;
    if (numValueCaps > 0) {
        std::vector<HIDP_VALUE_CAPS> valueCaps(numValueCaps);
        if (HidP_GetValueCaps(HidP_Input, valueCaps.data(), &numValueCaps, cache.preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < numValueCaps; ++i) {
                const auto& vc = valueCaps[i];
                USAGE usageMin = vc.IsRange ? vc.Range.UsageMin : vc.NotRange.Usage;
                USAGE usageMax = vc.IsRange ? vc.Range.UsageMax : vc.NotRange.Usage;

                auto containsUsage = [&](USAGE u) {
                    return u >= usageMin && u <= usageMax;
                };

                if (vc.UsagePage == kPageGenericDesktop) {
                    if (containsUsage(kUsageX)) {
                        auto& c = colMap[vc.LinkCollection];
                        c.linkCollection = vc.LinkCollection;
                        c.minX = vc.LogicalMin;
                        c.maxX = vc.LogicalMax;
                        c.hasX = true;
                    }
                    if (containsUsage(kUsageY)) {
                        auto& c = colMap[vc.LinkCollection];
                        c.linkCollection = vc.LinkCollection;
                        c.minY = vc.LogicalMin;
                        c.maxY = vc.LogicalMax;
                        c.hasY = true;
                    }
                } else if (vc.UsagePage == kPageDigitizers) {
                    if (containsUsage(kUsageContactId)) {
                        auto& c = colMap[vc.LinkCollection];
                        c.linkCollection = vc.LinkCollection;
                        c.hasContactId = true;
                    }
                    if (containsUsage(kUsageContactCount)) {
                        cache.hasContactCount = true;
                        cache.contactCountCollection = vc.LinkCollection;
                    }
                }
            }
        }
    }

    // Leer ButtonCaps para Tip Switch (0x0D / 0x42)
    USHORT numButtonCaps = cache.caps.NumberInputButtonCaps;
    if (numButtonCaps > 0) {
        std::vector<HIDP_BUTTON_CAPS> buttonCaps(numButtonCaps);
        if (HidP_GetButtonCaps(HidP_Input, buttonCaps.data(), &numButtonCaps, cache.preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < numButtonCaps; ++i) {
                const auto& bc = buttonCaps[i];
                if (bc.UsagePage != kPageDigitizers) continue;

                USAGE usageMin = bc.IsRange ? bc.Range.UsageMin : bc.NotRange.Usage;
                USAGE usageMax = bc.IsRange ? bc.Range.UsageMax : bc.NotRange.Usage;
                if (kUsageTipSwitch >= usageMin && kUsageTipSwitch <= usageMax) {
                    auto& c = colMap[bc.LinkCollection];
                    c.linkCollection = bc.LinkCollection;
                    c.hasTipSwitch = true;
                }
            }
        }
    }

    for (const auto& [lc, col] : colMap) {
        if (col.hasX && col.hasY && col.hasContactId) {
            cache.collections.push_back(col);
        }
    }

    cache.valid = !cache.collections.empty();
    auto [insertedIt, _] = deviceCache_.emplace(hDevice, std::move(cache));
    return insertedIt->second.valid ? &insertedIt->second : nullptr;
}

bool TouchpadReader::handleRawInput(HRAWINPUT rawInputHandle, std::vector<TouchContact>& outContacts) {
    outContacts.clear();

    UINT dataSize = 0;
    if (GetRawInputData(rawInputHandle, RID_INPUT, nullptr, &dataSize, sizeof(RAWINPUTHEADER)) != 0 || dataSize == 0) {
        return false;
    }

    std::vector<uint8_t> rawBuffer(dataSize);
    if (GetRawInputData(rawInputHandle, RID_INPUT, rawBuffer.data(), &dataSize, sizeof(RAWINPUTHEADER)) != dataSize) {
        return false;
    }

    const RAWINPUT* raw = reinterpret_cast<const RAWINPUT*>(rawBuffer.data());
    if (raw->header.dwType != RIM_TYPEHID) {
        return false;
    }

    DeviceCache* dev = getOrLoadDevice(raw->header.hDevice);
    if (!dev) {
        return false;
    }

    const DWORD reportSize = raw->data.hid.dwSizeHid;
    const DWORD reportCount = raw->data.hid.dwCount;
    const BYTE* basePtr = raw->data.hid.bRawData;

    for (DWORD r = 0; r < reportCount; ++r) {
        PCHAR report = reinterpret_cast<PCHAR>(const_cast<BYTE*>(basePtr + r * reportSize));

        ULONG contactCount = static_cast<ULONG>(dev->collections.size());
        if (dev->hasContactCount) {
            ULONG reportedCount = 0;
            if (HidP_GetUsageValue(
                    HidP_Input,
                    kPageDigitizers,
                    dev->contactCountCollection,
                    kUsageContactCount,
                    &reportedCount,
                    dev->preparsed,
                    report,
                    reportSize) == HIDP_STATUS_SUCCESS) {
                if (reportedCount > 0) {
                    contactCount = std::min<ULONG>(reportedCount, static_cast<ULONG>(dev->collections.size()));
                }
            }
        }

        for (ULONG idx = 0; idx < contactCount; ++idx) {
            const auto& col = dev->collections[idx];

            ULONG contactId = 0;
            ULONG rawX = 0;
            ULONG rawY = 0;

            if (HidP_GetUsageValue(HidP_Input, kPageDigitizers, col.linkCollection, kUsageContactId,
                                   &contactId, dev->preparsed, report, reportSize) != HIDP_STATUS_SUCCESS) {
                continue;
            }
            if (HidP_GetUsageValue(HidP_Input, kPageGenericDesktop, col.linkCollection, kUsageX,
                                   &rawX, dev->preparsed, report, reportSize) != HIDP_STATUS_SUCCESS) {
                continue;
            }
            if (HidP_GetUsageValue(HidP_Input, kPageGenericDesktop, col.linkCollection, kUsageY,
                                   &rawY, dev->preparsed, report, reportSize) != HIDP_STATUS_SUCCESS) {
                continue;
            }

            bool tipDown = false;
            if (col.hasTipSwitch) {
                ULONG maxButtons = HidP_MaxUsageListLength(HidP_Input, kPageDigitizers, dev->preparsed);
                if (maxButtons > 0) {
                    std::vector<USAGE> usages(maxButtons);
                    ULONG usageLen = maxButtons;
                    if (HidP_GetUsages(HidP_Input, kPageDigitizers, col.linkCollection,
                                       usages.data(), &usageLen, dev->preparsed, report, reportSize) == HIDP_STATUS_SUCCESS) {
                        for (ULONG u = 0; u < usageLen; ++u) {
                            if (usages[u] == kUsageTipSwitch) {
                                tipDown = true;
                                break;
                            }
                        }
                    }
                }
            }

            // Ignorar slots completamente vacios (ni toque ni coordenadas)
            if (!tipDown && rawX == 0 && rawY == 0 && contactId == 0) {
                continue;
            }

            TouchContact tc;
            tc.contactId = static_cast<uint32_t>(contactId);
            tc.rawX = static_cast<LONG>(rawX);
            tc.rawY = static_cast<LONG>(rawY);
            tc.minX = col.minX;
            tc.maxX = col.maxX;
            tc.minY = col.minY;
            tc.maxY = col.maxY;
            tc.normX = normalize(tc.rawX, tc.minX, tc.maxX);
            tc.normY = normalize(tc.rawY, tc.minY, tc.maxY);
            tc.tipDown = tipDown;

            outContacts.push_back(tc);
        }
    }

    return true;
}
