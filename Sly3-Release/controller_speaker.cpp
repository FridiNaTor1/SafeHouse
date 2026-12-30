#ifdef _WIN32
#include "controller_speaker.h"
#include "controller_bt.h"
#include "../platform/audio_devices.h"

#include <SDL.h>
#include <SDL_hidapi.h>
#include <windows.h>
#include <cfgmgr32.h>
#include <mmdeviceapi.h>
#include <initguid.h>
#include <devpkey.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <memory>
#include <string_view>

namespace
{
constexpr unsigned short kSony = 0x054c;
constexpr unsigned char kAudioRouteReport = 0xe0;
constexpr unsigned char kSpeakerRoute = 3;
constexpr wchar_t kAudioEndpointClass[] = L"{c166523c-fe0c-4a94-a586-f1a80cfbbf3e}";
constexpr ULONG kAudioEndpointFilter = CM_GETIDLIST_FILTER_CLASS | CM_GETIDLIST_FILTER_PRESENT;

std::string Utf8Name(const wchar_t* name)
{
    const int count = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
    if (count < 2) return {};
    std::string output(static_cast<size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name, -1, output.data(), count, nullptr, nullptr);
    output.pop_back();
    return output;
}

bool FContainer(const wchar_t* id, GUID& container)
{
    DEVINST node;
    DEVPROPTYPE type;
    ULONG size = sizeof(container);
    return CM_Locate_DevNodeW(&node, const_cast<wchar_t*>(id), CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS &&
           CM_Get_DevNode_PropertyW(node, &DEVPKEY_Device_ContainerId, &type,
               reinterpret_cast<PBYTE>(&container), &size, 0) == CR_SUCCESS && type == DEVPROP_TYPE_GUID;
}

bool FHidContainer(const char* path, GUID& container)
{
    // SDL exposes the Windows HID interface path. Its leading segments encode the PnP instance ID.
    const std::string id(path);
    const size_t end = id.find("#{");
    if (!id.starts_with("\\\\?\\") || end == std::string::npos) return false;
    std::wstring instance(id.begin() + 4, id.begin() + end);
    std::replace(instance.begin(), instance.end(), L'#', L'\\');
    return FContainer(instance.c_str(), container);
}

bool FSetDS4Route(SDL_hid_device* device, unsigned char route)
{
    const unsigned char report[] = {kAudioRouteReport, 0, route};
    return SDL_hid_send_feature_report(device, report, sizeof(report)) == sizeof(report);
}

bool FSetDualSenseSpeaker(SDL_hid_device* device, bool enabled)
{
    // USB report 0x02: enable speaker volume and audio routing, then send the right channel to the speaker.
    // https://github.com/hifihedgehog/PadForge/commit/6190fe4b45c765b110a4545f4946236ac62b5da1
    std::array<unsigned char, 63> report{};
    report[0] = 0x02;
    report[1] = enabled ? 0xa0 : 0x80;
    report[6] = enabled ? 0x64 : 0;
    report[8] = enabled ? 0x30 : 0;
    return SDL_hid_write(device, report.data(), report.size()) > 0;
}

bool WiredSpeakerCandidate(const std::string& activePath, const char* path, unsigned short product)
{
    return path && *path && (product == kDualShock4V2 || product == kDualSense) &&
           !IsBluetoothPad(path, product) && (activePath.empty() || !SDL_strcasecmp(activePath.c_str(), path));
}
}

ControllerSpeakerDevice FindControllerSpeaker(const std::vector<std::string>& outputs, const std::string& activePath)
{
    ULONG size = 0;
    if (CM_Get_Device_ID_List_SizeW(&size, kAudioEndpointClass, kAudioEndpointFilter) != CR_SUCCESS || !size)
        return {};
    std::vector<wchar_t> endpoints(size);
    if (CM_Get_Device_ID_ListW(kAudioEndpointClass, endpoints.data(), size, kAudioEndpointFilter) != CR_SUCCESS)
        return {};

    using HIDDevices = std::unique_ptr<SDL_hid_device_info, decltype(&SDL_hid_free_enumeration)>;
    const HIDDevices devices(SDL_hid_enumerate(kSony, 0), SDL_hid_free_enumeration);
    ControllerSpeakerDevice found;
    for (const SDL_hid_device_info* pad = devices.get(); pad; pad = pad->next)
    {
        if (pad->vendor_id != kSony || pad->usage_page != 1 || pad->usage != 5 ||
            !WiredSpeakerCandidate(activePath, pad->path, pad->product_id)) continue;
        GUID padContainer{};
        if (!FHidContainer(pad->path, padContainer)) continue;
        for (const wchar_t* id = endpoints.data(); *id; id += std::wcslen(id) + 1)
        {
            constexpr std::wstring_view renderEndpoint = L"SWD\\MMDEVAPI\\{0.0.0.";
            if (_wcsnicmp(id, renderEndpoint.data(), renderEndpoint.size()) != 0) continue;
            GUID endpointContainer{};
            if (!FContainer(id, endpointContainer) || !IsEqualGUID(padContainer, endpointContainer)) continue;
            DEVINST node;
            DEVPROPTYPE type;
            std::array<wchar_t, 512> name{};
            ULONG bytes = sizeof(name);
            if (CM_Locate_DevNodeW(&node, const_cast<wchar_t*>(id), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS ||
                CM_Get_DevNode_PropertyW(node, &DEVPKEY_Device_FriendlyName, &type,
                    reinterpret_cast<PBYTE>(name.data()), &bytes, 0) != CR_SUCCESS || type != DEVPROP_TYPE_STRING)
                continue;
            const std::string output = cane::audio::cleanName(Utf8Name(name.data()));
            if (output.empty() || std::count(outputs.begin(), outputs.end(), output) != 1) continue;
            // Until the playing pad is known, never pick a speaker by HID enumeration order.
            if (!found.path.empty()) return {};
            found = {pad->path, output, pad->product_id};
        }
    }
    return found;
}

bool ControllerSpeakerSelfTest()
{
    // Selection only. The offline test must not open a controller or send feature reports.
    constexpr auto wire = R"(\\?\hid#vid_054c&pid_09cc#pad1)";
    constexpr auto radio = R"(\\?\hid#{00001124-0000-1000-8000-00805f9b34fb}#pad1)";
    return WiredSpeakerCandidate({}, wire, kDualShock4V2) &&
           WiredSpeakerCandidate(R"(\\?\HID#VID_054C&PID_09CC#PAD1)", wire, kDualShock4V2) &&
           !WiredSpeakerCandidate(R"(\\?\hid#vid_054c&pid_09cc#pad2)", wire, kDualShock4V2) &&
           !WiredSpeakerCandidate({}, radio, kDualShock4V2) && !WiredSpeakerCandidate({}, wire, 0x05c4);
}

std::string DefaultWindowsAudioOutput()
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return {};

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IPropertyStore* properties = nullptr;
    PROPVARIANT value{};
    std::string name;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&enumerator))) &&
        SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) &&
        SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties)) &&
        SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
        name = Utf8Name(value.pwszVal);

    PropVariantClear(&value);
    if (properties) properties->Release();
    if (device) device->Release();
    if (enumerator) enumerator->Release();
    if (SUCCEEDED(initialized)) CoUninitialize();
    return name;
}

SDL_hid_device* OpenControllerSpeaker(const std::string& path, unsigned short product, unsigned char& previousRoute)
{
    SDL_hid_device* device = SDL_hid_open_path(path.c_str(), 0);
    if (!device) return nullptr;

    if (product == kDualSense)
    {
        previousRoute = 0;
        if (FSetDualSenseSpeaker(device, true)) return device;
        SDL_hid_close(device);
        return nullptr;
    }

    unsigned char route[] = {kAudioRouteReport, 0, 0};
    previousRoute = SDL_hid_get_feature_report(device, route, sizeof(route)) == sizeof(route) &&
                    route[0] == kAudioRouteReport && route[2] <= 4 ? route[2] : 0;

    // PadForge's wired DS4 test confirms report 0x05 sets speaker volume and 0xe0 routes USB audio.
    // https://github.com/hifihedgehog/PadForge/issues/546
    std::array<unsigned char, 32> volume{};
    volume[0] = 0x05;
    volume[1] = 0x80;
    volume[22] = 0x4f;
    volume[23] = 0x85;
    if (SDL_hid_write(device, volume.data(), volume.size()) <= 0 || !FSetDS4Route(device, kSpeakerRoute))
    {
        SDL_hid_close(device);
        return nullptr;
    }
    return device;
}

void CloseControllerSpeaker(SDL_hid_device* device, unsigned short product, unsigned char previousRoute)
{
    if (!device) return;
    if (product == kDualSense) FSetDualSenseSpeaker(device, false);
    else FSetDS4Route(device, previousRoute);
    SDL_hid_close(device);
}
#endif
