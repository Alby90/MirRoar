// MirRoar server (Windows) - virtual monitors through the open-source Virtual Display Driver
// (github.com/VirtualDrivers/Virtual-Display-Driver, MIT). The driver is installed by the user; we only
// talk to it: its named pipe (SETDISPLAYCOUNT / RELOAD_DRIVER), its vdd_settings.xml (resolution list)
// and the normal Windows display APIs (mode of each virtual monitor).
#include "winutil.h"

#include <shellapi.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <thread>

static const wchar_t* kPipe = L"\\\\.\\pipe\\MTTVirtualDisplayPipe";

static std::wstring settingsDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\MikeTheTech\\VirtualDisplayDriver", L"VDDPATH", RRF_RT_REG_SZ,
                     nullptr, buf, &size) == ERROR_SUCCESS && buf[0])
        return buf;
    return L"C:\\VirtualDisplayDriver";
}

static bool readFile(const std::wstring& path, std::string& out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    char buf[8192];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    fclose(f);
    return true;
}

static int xmlInt(const std::string& xml, const char* tag, int def) {
    std::string open = std::string("<") + tag + ">";
    size_t p = xml.find(open);
    return p == std::string::npos ? def : atoi(xml.c_str() + p + open.size());
}

static bool isVirtualAdapter(const DISPLAY_DEVICEW& dd) {
    std::wstring id = dd.DeviceID, str = dd.DeviceString;
    std::transform(id.begin(), id.end(), id.begin(), ::towlower);
    std::transform(str.begin(), str.end(), str.begin(), ::towlower);
    return id.find(L"mttvdd") != std::wstring::npos || str.find(L"virtual display driver") != std::wstring::npos;
}

// GDI names (\\.\DISPLAYn) of the virtual monitors that are part of the desktop.
static std::vector<std::wstring> virtualOutputs(bool* present = nullptr) {
    std::vector<std::wstring> out;
    if (present) *present = false;
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); ++i, dd.cb = sizeof(dd)) {
        if (!isVirtualAdapter(dd)) continue;
        if (present) *present = true;
        if (dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) out.push_back(dd.DeviceName);
    }
    return out;
}

static bool pipeExists() {
    if (WaitNamedPipeW(kPipe, 1)) return true;
    DWORD e = GetLastError();
    return e != ERROR_FILE_NOT_FOUND && e != ERROR_BAD_PATHNAME;
}

static bool pipeCommand(const std::wstring& cmd, std::string& err) {
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 20; ++i) {
        h = CreateFileW(kPipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(kPipe, 500)) break;
    }
    if (h == INVALID_HANDLE_VALUE) {
        err = "The Virtual Display Driver is not running";
        return false;
    }
    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
    DWORD written = 0;
    BOOL ok = WriteFile(h, cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)), &written, nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) err = "Could not send the command to the driver";
    return ok != FALSE;
}

VirtualDisplayInfo queryVirtualDisplays() {
    VirtualDisplayInfo vi;
    std::wstring dir = settingsDir();
    vi.settingsPath = wideToUtf8(dir + L"\\vdd_settings.xml");
    std::string xml;
    bool haveXml = readFile(dir + L"\\vdd_settings.xml", xml);
    bool present = false;
    auto outs = virtualOutputs(&present);
    vi.running = pipeExists();
    vi.installed = haveXml || present || vi.running;
    vi.count = haveXml ? std::max(1, xmlInt(xml, "count", 1)) : 0;
    for (auto& name : outs) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(name.c_str(), ENUM_CURRENT_SETTINGS, &dm))
            vi.active.push_back({(int)dm.dmPelsWidth, (int)dm.dmPelsHeight, (int)dm.dmDisplayFrequency});
    }
    return vi;
}

// Makes sure the resolution is in the driver's list (first, so new monitors start with it).
static bool ensureResolution(int w, int h, int hz, std::string& err) {
    std::wstring path = settingsDir() + L"\\vdd_settings.xml";
    std::string xml;
    if (!readFile(path, xml)) {
        err = "Can't read " + wideToUtf8(path);
        return false;
    }
    size_t p = xml.find("<resolutions>");
    if (p == std::string::npos) {
        err = "Unexpected vdd_settings.xml (no <resolutions>)";
        return false;
    }
    char entry[256];
    snprintf(entry, sizeof(entry),
             "<resolution>\r\n            <width>%d</width>\r\n            <height>%d</height>\r\n"
             "            <refresh_rate>%d</refresh_rate>\r\n        </resolution>",
             w, h, hz);
    // Already listed with that refresh rate?
    char probe[96];
    snprintf(probe, sizeof(probe), "<width>%d</width>", w);
    for (size_t q = xml.find(probe); q != std::string::npos; q = xml.find(probe, q + 1)) {
        size_t end = xml.find("</resolution>", q);
        std::string block = xml.substr(q, end == std::string::npos ? 0 : end - q);
        char hs[48], rs[48];
        snprintf(hs, sizeof(hs), "<height>%d</height>", h);
        snprintf(rs, sizeof(rs), "<refresh_rate>%d</refresh_rate>", hz);
        if (block.find(hs) != std::string::npos && block.find(rs) != std::string::npos) return true;
    }
    xml.insert(p + strlen("<resolutions>"), std::string("\r\n        ") + entry);
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) {
        err = "Can't write " + wideToUtf8(path) + " (no permission: allow your user to modify that folder)";
        return false;
    }
    fwrite(xml.data(), 1, xml.size(), f);
    fclose(f);
    return true;
}

bool setVirtualDisplays(int count, int width, int height, int hz, std::string& err) {
    count = std::max(1, std::min(count, 8));
    bool resOk = width <= 0 || ensureResolution(width, height, hz, err);
    if (!pipeCommand(L"SETDISPLAYCOUNT " + std::to_wstring(count), err)) return false;
    logf("Virtual displays: asked the driver for %d monitor(s)", count);
    if (width <= 0) return resOk;
    // Wait for the driver to bring the monitors back, then pick the mode on each one.
    std::vector<std::wstring> outs;
    for (int i = 0; i < 40; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        outs = virtualOutputs();
        if ((int)outs.size() >= count && i >= 4) break;
    }
    if (outs.empty()) {
        err = "The virtual monitors did not appear (they may be disabled in Windows display settings)";
        return false;
    }
    bool any = false;
    for (auto& name : outs) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        dm.dmPelsWidth = width;
        dm.dmPelsHeight = height;
        dm.dmDisplayFrequency = hz;
        dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
        LONG r = ChangeDisplaySettingsExW(name.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET, nullptr);
        if (r == DISP_CHANGE_SUCCESSFUL) any = true;
        else logf("Virtual displays: %ls refused %dx%d@%d (%ld)", name.c_str(), width, height, hz, r);
    }
    ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
    if (!any) {
        err = "Windows refused " + std::to_string(width) + "x" + std::to_string(height) + " @ " +
              std::to_string(hz) + " Hz on the virtual monitors";
        return false;
    }
    return resOk;
}

bool enableVirtualDisplayDriver(bool on, std::string& err) {
    // Needs administrator rights: one UAC prompt for an elevated PowerShell.
    std::wstring args = L"-NoProfile -WindowStyle Hidden -Command \"Get-PnpDevice -HardwareID 'Root\\MttVDD' | ";
    args += on ? L"Enable-PnpDevice -Confirm:$false\"" : L"Disable-PnpDevice -Confirm:$false\"";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = L"powershell.exe";
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) {
        err = GetLastError() == ERROR_CANCELLED ? "Cancelled" : "Could not start PowerShell";
        return false;
    }
    DWORD code = 1;
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 30000);
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
    }
    if (code != 0) {
        err = std::string("The driver could not be ") + (on ? "enabled" : "disabled");
        return false;
    }
    logf("Virtual displays: driver %s", on ? "enabled" : "disabled");
    return true;
}
