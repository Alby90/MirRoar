// MirRoar server (Windows) - system services: clock, init, network interfaces, processes, autostart.
#include "winutil.h"

#include <bcrypt.h>
#include <iphlpapi.h>
#include <mfapi.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <thread>
#include <timeapi.h>

namespace mirroar {
void randomBytes(uint8_t* out, size_t n) {
    if (BCryptGenRandom(nullptr, out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        logf("BCryptGenRandom failed");
        abort();
    }
}
}  // namespace mirroar

int64_t nowUs() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (int64_t)((double)c.QuadPart * 1000000.0 / (double)freq.QuadPart);
}

void platformInit() {
    SetConsoleOutputCP(CP_UTF8);
    // Physical pixel coordinates everywhere (capture + SendInput).
    using SetCtxFn = BOOL(WINAPI*)(HANDLE);
    if (auto fn = (SetCtxFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"))
        fn((HANDLE)-4 /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */);
    else
        SetProcessDPIAware();
    timeBeginPeriod(1);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
}

void platformShutdown() {
    MFShutdown();
    WSACleanup();
    timeEndPeriod(1);
}

void platformThreadInit() { CoInitializeEx(nullptr, COINIT_MULTITHREADED); }
void platformThreadExit() { CoUninitialize(); }

std::string hostName() {
    wchar_t host[256];
    DWORD n = 256;
    if (!GetComputerNameW(host, &n)) return "PC";
    return wideToUtf8(host);
}

std::string exePath() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return wideToUtf8(path);
}

std::string configDir() {
    wchar_t* appdata = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata))) {
        dir = std::wstring(appdata) + L"\\MirRoar";
        CoTaskMemFree(appdata);
    } else {
        dir = L".";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return wideToUtf8(dir);
}

std::vector<NetIface> listIPv4Interfaces() {
    std::vector<NetIface> res;
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buf(size);
    auto* addrs = (IP_ADAPTER_ADDRESSES*)buf.data();
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG r = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &size);
    if (r == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        addrs = (IP_ADAPTER_ADDRESSES*)buf.data();
        r = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &size);
    }
    if (r != NO_ERROR) return res;
    for (auto* a = addrs; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            NetIface ni;
            ni.name = wideToUtf8(a->FriendlyName);
            ni.addr = ((sockaddr_in*)u->Address.lpSockaddr)->sin_addr.s_addr;
            ULONG mask = 0;
            if (u->OnLinkPrefixLength > 0 && u->OnLinkPrefixLength <= 32) ConvertLengthToIpv4Mask(u->OnLinkPrefixLength, &mask);
            ni.mask = mask;
            res.push_back(ni);
        }
    }
    return res;
}

std::string runProcess(const std::string& cmdline) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return {};
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    // Only the output pipe may be inherited: adb leaves a daemon running, and an inherited
    // listening socket would keep the server's port busy after the server exits.
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<uint8_t> attrBuf(attrSize);
    auto* attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)attrBuf.data();
    HANDLE inherit[1] = {wr};
    bool attrsOk = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                   UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit),
                                             nullptr, nullptr);
    STARTUPINFOEXW six{};
    six.StartupInfo.cb = sizeof(six);
    six.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    six.StartupInfo.hStdOutput = wr;
    six.StartupInfo.hStdError = wr;
    six.lpAttributeList = attrsOk ? attrs : nullptr;
    PROCESS_INFORMATION pi{};
    std::wstring cl = utf8ToWide(cmdline);
    std::string out;
    DWORD flags = CREATE_NO_WINDOW | (attrsOk ? EXTENDED_STARTUPINFO_PRESENT : 0);
    BOOL created = CreateProcessW(nullptr, &cl[0], nullptr, nullptr, TRUE, flags, nullptr, nullptr,
                                  (STARTUPINFOW*)&six, &pi);
    if (attrsOk) DeleteProcThreadAttributeList(attrs);
    if (created) {
        CloseHandle(wr);
        wr = nullptr;
        char tmp[4096];
        DWORD n;
        while (ReadFile(rd, tmp, sizeof(tmp), &n, nullptr) && n > 0) out.append(tmp, n);
        WaitForSingleObject(pi.hProcess, 10000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    if (wr) CloseHandle(wr);
    CloseHandle(rd);
    return out;
}

int runProcessStream(const std::string& cmdline, const std::function<void(const std::string&)>& onOutput,
                     const std::atomic<bool>& cancel) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<uint8_t> attrBuf(attrSize);
    auto* attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)attrBuf.data();
    HANDLE inherit[1] = {wr};
    bool attrsOk = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                   UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit),
                                             nullptr, nullptr);
    STARTUPINFOEXW six{};
    six.StartupInfo.cb = sizeof(six);
    six.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    six.StartupInfo.hStdOutput = wr;
    six.StartupInfo.hStdError = wr;
    six.lpAttributeList = attrsOk ? attrs : nullptr;
    PROCESS_INFORMATION pi{};
    std::wstring cl = utf8ToWide(cmdline);
    DWORD flags = CREATE_NO_WINDOW | (attrsOk ? EXTENDED_STARTUPINFO_PRESENT : 0);
    BOOL created = CreateProcessW(nullptr, &cl[0], nullptr, nullptr, TRUE, flags, nullptr, nullptr,
                                  (STARTUPINFOW*)&six, &pi);
    if (attrsOk) DeleteProcThreadAttributeList(attrs);
    CloseHandle(wr);
    if (!created) {
        CloseHandle(rd);
        return -1;
    }
    int code = -1;
    bool cancelled = false;
    char tmp[4096];
    for (;;) {
        DWORD avail = 0;
        bool pipeOk = PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr);
        if (pipeOk && avail) {
            DWORD n = 0;
            if (ReadFile(rd, tmp, std::min<DWORD>(avail, sizeof(tmp)), &n, nullptr) && n) onOutput(std::string(tmp, n));
            continue;
        }
        if (cancel) {
            TerminateProcess(pi.hProcess, 1);
            cancelled = true;
            break;
        }
        // the pipe breaks when the process (and anything that inherited it) is gone
        if (!pipeOk) break;
        if (WaitForSingleObject(pi.hProcess, 30) == WAIT_OBJECT_0) {
            // drain what is left
            while (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail) {
                DWORD n = 0;
                if (!ReadFile(rd, tmp, std::min<DWORD>(avail, sizeof(tmp)), &n, nullptr) || !n) break;
                onOutput(std::string(tmp, n));
            }
            break;
        }
    }
    WaitForSingleObject(pi.hProcess, 5000);
    DWORD ec = 0;
    if (!cancelled && GetExitCodeProcess(pi.hProcess, &ec)) code = (int)ec;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rd);
    return code;
}

// Shell dialogs want a single-threaded apartment: run them on a thread of their own.
template <typename F>
static void onStaThread(F f) {
    std::thread t([&] {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        f();
        if (SUCCEEDED(hr)) CoUninitialize();
    });
    t.join();
}

std::vector<std::string> pickFiles(const std::string& title) {
    std::vector<std::string> res;
    onStaThread([&] {
        ComPtr<IFileOpenDialog> dlg;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dlg.put()))))
            return;
        FILEOPENDIALOGOPTIONS o = 0;
        dlg->GetOptions(&o);
        dlg->SetOptions(o | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        dlg->SetTitle(utf8ToWide(title).c_str());
        if (FAILED(dlg->Show(nullptr))) return;
        ComPtr<IShellItemArray> items;
        if (FAILED(dlg->GetResults(items.put()))) return;
        DWORD n = 0;
        items->GetCount(&n);
        for (DWORD i = 0; i < n; ++i) {
            ComPtr<IShellItem> it;
            PWSTR path = nullptr;
            if (SUCCEEDED(items->GetItemAt(i, it.put())) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                res.push_back(wideToUtf8(path));
                CoTaskMemFree(path);
            }
        }
    });
    return res;
}

std::string pickFolder(const std::string& title, const std::string& start) {
    std::string res;
    onStaThread([&] {
        ComPtr<IFileOpenDialog> dlg;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dlg.put()))))
            return;
        FILEOPENDIALOGOPTIONS o = 0;
        dlg->GetOptions(&o);
        dlg->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dlg->SetTitle(utf8ToWide(title).c_str());
        if (!start.empty()) {
            ComPtr<IShellItem> folder;
            if (SUCCEEDED(SHCreateItemFromParsingName(utf8ToWide(start).c_str(), nullptr, IID_PPV_ARGS(folder.put()))))
                dlg->SetFolder(folder.get());
        }
        if (FAILED(dlg->Show(nullptr))) return;
        ComPtr<IShellItem> it;
        PWSTR path = nullptr;
        if (SUCCEEDED(dlg->GetResult(it.put())) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            res = wideToUtf8(path);
            CoTaskMemFree(path);
        }
    });
    return res;
}

std::string downloadsFolder() {
    PWSTR p = nullptr;
    std::string res;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p))) res = wideToUtf8(p);
    if (p) CoTaskMemFree(p);
    return res;
}

void openInFileManager(const std::string& path) {
    ShellExecuteW(nullptr, L"open", utf8ToWide(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::string findAdb(const std::string& configured) {
    if (!configured.empty() && GetFileAttributesW(utf8ToWide(configured).c_str()) != INVALID_FILE_ATTRIBUTES)
        return configured;
    wchar_t path[MAX_PATH];
    if (SearchPathW(nullptr, L"adb.exe", nullptr, MAX_PATH, path, nullptr)) return wideToUtf8(path);
    std::wstring exe = utf8ToWide(exePath());
    std::wstring dir = exe.substr(0, exe.find_last_of(L"\\/") + 1);
    std::vector<std::wstring> candidates = {dir + L"adb.exe", dir + L"platform-tools\\adb.exe"};
    wchar_t env[MAX_PATH];
    if (GetEnvironmentVariableW(L"ANDROID_HOME", env, MAX_PATH))
        candidates.push_back(std::wstring(env) + L"\\platform-tools\\adb.exe");
    if (GetEnvironmentVariableW(L"ANDROID_SDK_ROOT", env, MAX_PATH))
        candidates.push_back(std::wstring(env) + L"\\platform-tools\\adb.exe");
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", env, MAX_PATH))
        candidates.push_back(std::wstring(env) + L"\\Android\\Sdk\\platform-tools\\adb.exe");
    for (auto& c : candidates)
        if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) return wideToUtf8(c);
    return {};
}

bool acquireSingleInstance() {
    HANDLE m = CreateMutexW(nullptr, TRUE, L"Local\\MirRoarServer");
    return m && GetLastError() != ERROR_ALREADY_EXISTS;
}

void showMessage(const std::string& title, const std::string& text) {
    MessageBoxW(nullptr, utf8ToWide(text).c_str(), utf8ToWide(title).c_str(), MB_OK | MB_ICONINFORMATION);
}

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool autostartEnabled() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    bool found = RegQueryValueExW(k, L"MirRoar", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(k);
    return found;
}

void setAutostart(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        std::wstring cmd = L"\"" + utf8ToWide(exePath()) + L"\" --minimized";
        RegSetValueExW(k, L"MirRoar", 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"MirRoar");
    }
    RegCloseKey(k);
}
