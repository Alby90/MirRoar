#include "device_tab.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "../platform/platform.h"
#include "imgui.h"

namespace {

const ImVec4 kMutedC(0.60f, 0.64f, 0.72f, 1.0f);
const ImVec4 kWarnC(0.98f, 0.76f, 0.25f, 1.0f);
const ImVec4 kGoodC(0.30f, 0.82f, 0.45f, 1.0f);
const ImVec4 kDirC(0.55f, 0.78f, 1.0f, 1.0f);

// One argument on a Windows command line.
std::string winq(const std::string& s) {
    std::string r = "\"";
    size_t bs = 0;
    for (char c : s) {
        if (c == '\\') {
            ++bs;
            continue;
        }
        if (c == '"') r.append(bs * 2 + 1, '\\');
        else r.append(bs, '\\');
        bs = 0;
        r += c;
    }
    r.append(bs * 2, '\\');
    return r + "\"";
}

// One argument for the headset's shell.
std::string shq(const std::string& s) {
    std::string r = "'";
    for (char c : s) {
        if (c == '\'') r += "'\\''";
        else r += c;
    }
    return r + "'";
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> r;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t e = s.find('\n', pos);
        if (e == std::string::npos) e = s.size();
        std::string l = s.substr(pos, e - pos);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        r.push_back(l);
        pos = e + 1;
    }
    return r;
}

std::string humanSize(long long b) {
    char buf[32];
    if (b < 1024) snprintf(buf, sizeof(buf), "%lld B", b);
    else if (b < 1024 * 1024) snprintf(buf, sizeof(buf), "%.1f KB", b / 1024.0);
    else if (b < 1024LL * 1024 * 1024) snprintf(buf, sizeof(buf), "%.1f MB", b / (1024.0 * 1024));
    else snprintf(buf, sizeof(buf), "%.2f GB", b / (1024.0 * 1024 * 1024));
    return buf;
}

std::string baseName(const std::string& p) {
    size_t k = p.find_last_of("\\/");
    return k == std::string::npos ? p : p.substr(k + 1);
}

bool endsWithNoCase(const std::string& s, const char* suf) {
    size_t n = strlen(suf);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (tolower((unsigned char)s[s.size() - n + i]) != tolower((unsigned char)suf[i])) return false;
    return true;
}

}  // namespace

DeviceTab::DeviceTab() {
    downloadDir_ = downloadsFolder();
    thread_ = std::thread(&DeviceTab::worker, this);
}

DeviceTab::~DeviceTab() {
    {
        std::lock_guard<std::mutex> lk(m_);
        stop_ = true;
        queue_.clear();
    }
    cancel_ = true;
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    if (dialog_.joinable()) dialog_.join();
}

// ------------------------------------------------------------------ worker
void DeviceTab::enqueue(Job j) {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (!j.global) {
            if (serial_.empty()) {
                lines_.push_back("No headset selected: connect it with the USB cable or over Wi-Fi.");
                ++linesVersion_;
                return;
            }
            j.args = "-s " + winq(serial_) + " " + j.args;
        }
        queue_.push_back(std::move(j));
    }
    cv_.notify_all();
}

void DeviceTab::console(const std::string& text) {
    std::lock_guard<std::mutex> lk(m_);
    partial_ += text;
    size_t e;
    while ((e = partial_.find('\n')) != std::string::npos) {
        std::string l = partial_.substr(0, e);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines_.push_back(l);
        partial_.erase(0, e + 1);
    }
    if (lines_.size() > 3000) lines_.erase(lines_.begin(), lines_.begin() + (lines_.size() - 3000));
    ++linesVersion_;
}

void DeviceTab::worker() {
    for (;;) {
        Job j;
        {
            std::unique_lock<std::mutex> lk(m_);
            cv_.wait(lk, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            j = std::move(queue_.front());
            queue_.pop_front();
            busy_ = j.label;
        }
        cancel_ = false;
        for (int t = 0; t < j.delayMs / 50 && !cancel_; ++t) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        runJob(j);
        {
            std::lock_guard<std::mutex> lk(m_);
            busy_.clear();
        }
        if (j.refreshAfter) {
            std::string p;
            {
                std::lock_guard<std::mutex> lk(m_);
                p = path_;
            }
            list(p);
        }
    }
}

void DeviceTab::runJob(const Job& j) {
    std::string adb, configured;
    {
        std::lock_guard<std::mutex> lk(m_);
        adb = adb_;
        configured = configuredAdb_ == "?" ? std::string() : configuredAdb_;
    }
    if (adb.empty()) {
        adb = findAdb(configured);
        std::lock_guard<std::mutex> lk(m_);
        adb_ = adb;
    }
    if (adb.empty()) {
        console("adb.exe not found: put it next to the server or in PATH (Android SDK platform-tools).\n");
        return;
    }
    if (j.echo) console("> adb " + j.args + "\n");
    std::string out;
    int code = runProcessStream(winq(adb) + " " + j.args,
                                [&](const std::string& s) {
                                    out += s;
                                    if (j.echo) console(s);
                                },
                                cancel_);
    if (j.echo) {
        bool open;
        {
            std::lock_guard<std::mutex> lk(m_);
            open = !partial_.empty();
        }
        if (open) console("\n");
        if (cancel_) console("(stopped)\n");
        else if (code != 0) console("(exit code " + std::to_string(code) + ")\n");
    }

    if (j.post == POST_LIST) {
        std::vector<Entry> ents;
        std::string err;
        for (auto& l : splitLines(out)) {
            if (l.empty() || l.compare(0, 6, "total ") == 0) continue;
            if (l.compare(0, 3, "ls:") == 0) {
                if (err.empty()) err = l;
                continue;
            }
            // perms links owner group size date time name...
            size_t pos = 0;
            std::string tok[7];
            bool ok = true;
            for (int k = 0; k < 7 && ok; ++k) {
                size_t a = l.find_first_not_of(' ', pos);
                if (a == std::string::npos) {
                    ok = false;
                    break;
                }
                size_t b = l.find(' ', a);
                if (b == std::string::npos) {
                    ok = false;
                    break;
                }
                tok[k] = l.substr(a, b - a);
                pos = b;
            }
            if (!ok || tok[0].size() < 10) continue;
            if (tok[4].back() == ',') continue;  // device node ("major, minor")
            Entry e;
            e.name = l.substr(pos + 1);
            if (e.name.empty() || e.name == "." || e.name == "..") continue;
            e.dir = tok[0][0] == 'd';
            e.size = atoll(tok[4].c_str());
            e.date = tok[5] + " " + tok[6];
            ents.push_back(e);
        }
        if (cancel_) return;
        std::sort(ents.begin(), ents.end(), [](const Entry& a, const Entry& b) {
            if (a.dir != b.dir) return a.dir;
            std::string x = a.name, y = b.name;
            std::transform(x.begin(), x.end(), x.begin(), ::tolower);
            std::transform(y.begin(), y.end(), y.begin(), ::tolower);
            return x < y;
        });
        bool failed = ents.empty() && (!err.empty() || code != 0);
        std::lock_guard<std::mutex> lk(m_);
        if (failed) {
            std::string msg = !err.empty() ? err : trim(out);
            lines_.push_back("Cannot open " + j.extra + ": " + (msg.empty() ? "error" : msg));
            ++linesVersion_;
        } else {
            path_ = j.extra;
            entries_ = std::move(ents);
            listError_ = err;
        }
    } else if (j.post == POST_DEVICES) {
        std::vector<Device> devs;
        for (auto& l : splitLines(out)) {
            if (l.empty() || l.compare(0, 4, "List") == 0 || l[0] == '*') continue;
            size_t a = l.find_first_of(" \t");
            if (a == std::string::npos) continue;
            Device d;
            d.serial = l.substr(0, a);
            size_t b = l.find_first_not_of(" \t", a);
            if (b == std::string::npos) continue;
            size_t c = l.find_first_of(" \t", b);
            d.state = l.substr(b, c == std::string::npos ? std::string::npos : c - b);
            size_t m = l.find("model:");
            if (m != std::string::npos) {
                size_t e = l.find(' ', m);
                d.model = l.substr(m + 6, e == std::string::npos ? std::string::npos : e - m - 6);
                std::replace(d.model.begin(), d.model.end(), '_', ' ');
            }
            devs.push_back(d);
        }
        bool relist = false;
        {
            std::lock_guard<std::mutex> lk(m_);
            devices_ = devs;
            bool still = false;
            for (auto& d : devs)
                if (d.serial == serial_ && d.state == "device") still = true;
            if (!still) {
                std::string pick;
                for (auto& d : devs)
                    if (d.state == "device" && pick.empty()) pick = d.serial;
                // prefer the cable: its serial has no ':'
                for (auto& d : devs)
                    if (d.state == "device" && d.serial.find(':') == std::string::npos) {
                        pick = d.serial;
                        break;
                    }
                relist = !pick.empty() && pick != serial_;
                serial_ = pick;
                if (pick.empty()) entries_.clear();
            }
        }
        if (relist) list("/sdcard");
    } else if (j.post == POST_WIFI_IP) {
        std::string ip;
        size_t k = out.find("inet ");
        if (k != std::string::npos) {
            size_t e = out.find_first_of("/ ", k + 5);
            ip = out.substr(k + 5, e == std::string::npos ? std::string::npos : e - k - 5);
        }
        if (ip.empty()) {
            console("The headset is not on Wi-Fi (no address on wlan0).\n");
            return;
        }
        console("Headset address: " + ip + "\n");
        Job t{"Enabling adb over Wi-Fi", "tcpip 5555"};
        enqueue(t);
        Job c{"Connecting over Wi-Fi", "connect " + ip + ":5555"};
        c.global = true;
        c.delayMs = 2500;  // adbd restarts on the headset
        enqueue(c);
        refreshDevices();
    } else if (j.post == POST_DONE_PULL) {
        if (code == 0 && !cancel_) {
            console("Saved in " + j.extra + "\n");
            std::lock_guard<std::mutex> lk(m_);
            lastPullDir_ = j.extra;
        }
    }
    if (j.label.compare(0, 10, "Connecting") == 0 || j.args.compare(0, 7, "connect") == 0 ||
        j.args.compare(0, 10, "disconnect") == 0)
        refreshDevices();
}

// ------------------------------------------------------------------ actions
void DeviceTab::refreshDevices() {
    Job j{"Looking for headsets", "devices -l"};
    j.global = true;
    j.echo = false;
    j.post = POST_DEVICES;
    enqueue(j);
}

void DeviceTab::list(const std::string& path) {
    Job j{"Reading " + path, "shell " + winq("ls -lAL " + shq(path == "/" ? path : path + "/"))};
    j.echo = false;
    j.post = POST_LIST;
    j.extra = path;
    enqueue(j);
}

// dir: the folder snapshot the GUI is showing (path_ itself is written by the worker thread).
static std::string joinPath(const std::string& dir, const std::string& name) {
    return dir == "/" ? "/" + name : dir + "/" + name;
}

void DeviceTab::sendFiles(const std::vector<std::string>& files) {
    std::string dir;
    {
        std::lock_guard<std::mutex> lk(m_);
        dir = path_;
    }
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string& f = files[i];
        bool last = i + 1 == files.size();
        if (installApks_ && endsWithNoCase(f, ".apk")) {
            Job j{"Installing " + baseName(f), "install -r " + winq(f)};
            enqueue(j);
        } else {
            char lbl[64];
            snprintf(lbl, sizeof(lbl), " (%zu of %zu)", i + 1, files.size());
            Job j{"Sending " + baseName(f) + (files.size() > 1 ? lbl : ""), "push " + winq(f) + " " + winq(dir + "/")};
            j.refreshAfter = last;
            enqueue(j);
        }
    }
}

void DeviceTab::dropFile(const std::string& localPath) { sendFiles({localPath}); }

void DeviceTab::runUserCommand(const std::string& lineIn) {
    std::string line = trim(lineIn);
    if (line.compare(0, 4, "adb ") == 0) line = trim(line.substr(4));
    if (line.empty()) return;
    std::string first = line.substr(0, line.find(' '));
    static const char* globalCmds[] = {"devices", "connect", "disconnect", "pair", "kill-server", "start-server",
                                       "version", "help", "mdns", "-s", "-t", "-d", "-e", "-H", "-P"};
    bool global = false;
    for (auto g : globalCmds)
        if (first == g) global = true;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (serial_.empty()) global = true;
    }
    Job j{"adb " + line, line};
    j.global = global;
    j.refreshAfter = !global;
    enqueue(j);
}

// ------------------------------------------------------------------ GUI
void DeviceTab::draw(float scale, const std::string& configuredAdb) {
    if (configuredAdb != configuredAdb_) {
        {
            std::lock_guard<std::mutex> lk(m_);
            configuredAdb_ = configuredAdb;
            adb_.clear();
        }
        refreshDevices();
    }
    // a file dialog has finished
    if (dialog_.joinable() && dialogDone_) {
        dialog_.join();
        if (dialogKind_ == 3) {
            if (!dialogFolder_.empty()) downloadDir_ = dialogFolder_;
        } else if (!dialogFiles_.empty()) {
            bool keep = installApks_;
            if (dialogKind_ == 2) installApks_ = true;
            sendFiles(dialogFiles_);
            installApks_ = keep;
        }
    }

    drawDevices(scale);
    ImGui::Spacing();
    float avail = ImGui::GetContentRegionAvail().y;
    ImGui::BeginChild("browser", ImVec2(-1, avail * 0.62f), ImGuiChildFlags_None);
    drawBrowser(scale);
    ImGui::EndChild();
    drawConsole(scale);
}

void DeviceTab::drawDevices(float scale) {
    std::vector<Device> devs;
    std::string serial, adb;
    {
        std::lock_guard<std::mutex> lk(m_);
        devs = devices_;
        serial = serial_;
        adb = adb_;
    }
    ImGui::SeparatorText("Headset");
    auto label = [](const Device& d) {
        std::string s = (d.model.empty() ? std::string("Device") : d.model) + "  (" + d.serial + ")";
        if (d.serial.find(':') != std::string::npos) s += "  Wi-Fi";
        else s += "  USB";
        if (d.state != "device") s += "  - " + d.state;
        return s;
    };
    std::string cur = "No headset found";
    for (auto& d : devs)
        if (d.serial == serial) cur = label(d);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
    if (ImGui::BeginCombo("##dev", cur.c_str())) {
        for (auto& d : devs) {
            bool usable = d.state == "device";
            if (!usable) ImGui::BeginDisabled();
            if (ImGui::Selectable(label(d).c_str(), d.serial == serial) && usable) {
                {
                    std::lock_guard<std::mutex> lk(m_);
                    serial_ = d.serial;
                }
                selected_.clear();
                list("/sdcard");
            }
            if (!usable) ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) refreshDevices();
    ImGui::SameLine();
    bool usb = !serial.empty() && serial.find(':') == std::string::npos;
    if (!usb) ImGui::BeginDisabled();
    if (ImGui::Button("Switch to Wi-Fi")) {
        Job j{"Reading the headset address", "shell ip -f inet addr show wlan0"};
        j.echo = false;
        j.post = POST_WIFI_IP;
        enqueue(j);
    }
    if (!usb) ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("With the USB cable plugged in: lets adb reach the headset over Wi-Fi,\n"
                          "so the cable can be removed (until the headset restarts).");

    ImGui::SetNextItemWidth(160 * scale);
    bool go = ImGui::InputTextWithHint("##wifi", "IP address of the headset", wifiBuf_, sizeof(wifiBuf_),
                                       ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::Button("Connect over Wi-Fi") || go) && wifiBuf_[0]) {
        std::string ip = trim(wifiBuf_);
        if (ip.find(':') == std::string::npos) ip += ":5555";
        Job j{"Connecting to " + ip, "connect " + ip};
        j.global = true;
        enqueue(j);
    }
    if (adb.empty() && configuredAdb_ != "?")
        ImGui::TextColored(kWarnC, "adb.exe is needed: put it next to the server or in PATH (Android SDK platform-tools).");
}

void DeviceTab::drawBrowser(float scale) {
    std::vector<Entry> ents;
    std::string path, serial, busy, pulled;
    {
        std::lock_guard<std::mutex> lk(m_);
        ents = entries_;
        path = path_;
        serial = serial_;
        busy = busy_;
        pulled = lastPullDir_;
    }
    if (path != shownPath_) {
        shownPath_ = path;
        snprintf(pathBuf_, sizeof(pathBuf_), "%s", path.c_str());
        selected_.clear();
    }
    bool none = serial.empty();
    ImGui::SeparatorText("Files on the headset");
    if (none) {
        ImGui::TextColored(kMutedC, "Connect the headset with the USB cable (or over Wi-Fi) with developer mode enabled.");
        return;
    }
    auto parentOf = [](const std::string& p) {
        size_t k = p.find_last_of('/');
        return k == 0 || k == std::string::npos ? std::string("/") : p.substr(0, k);
    };
    if (ImGui::ArrowButton("##up", ImGuiDir_Up)) list(parentOf(path));
    ImGui::SameLine();
    if (ImGui::Button("Home")) list("/sdcard");
    ImGui::SameLine();
    if (ImGui::Button("Download")) list("/sdcard/Download");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 80 * scale);
    if (ImGui::InputText("##path", pathBuf_, sizeof(pathBuf_), ImGuiInputTextFlags_EnterReturnsTrue)) {
        std::string p = trim(pathBuf_);
        while (p.size() > 1 && p.back() == '/') p.pop_back();
        if (!p.empty()) list(p);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload")) list(path);

    // actions
    if (ImGui::Button("Send files...") && !dialog_.joinable()) {
        dialogKind_ = 1;
        dialogDone_ = false;
        dialog_ = std::thread([this] {
            dialogFiles_ = pickFiles("Send files to the headset");
            dialogDone_ = true;
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Install APK...") && !dialog_.joinable()) {
        dialogKind_ = 2;
        dialogDone_ = false;
        dialog_ = std::thread([this] {
            dialogFiles_ = pickFiles("Install APKs on the headset");
            dialogDone_ = true;
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("New folder")) {
        folderBuf_[0] = 0;
        ImGui::OpenPopup("newfolder");
    }
    ImGui::SameLine();
    int nsel = (int)selected_.size();
    if (!nsel) ImGui::BeginDisabled();
    char lbl[64];
    snprintf(lbl, sizeof(lbl), "Save to PC (%d)", nsel);
    if (ImGui::Button(lbl)) {
        for (auto& n : selected_) {
            Job j{"Receiving " + n, "pull " + winq(joinPath(path, n)) + " " + winq(downloadDir_)};
            j.post = POST_DONE_PULL;
            j.extra = downloadDir_;
            enqueue(j);
        }
    }
    ImGui::SameLine();
    snprintf(lbl, sizeof(lbl), "Delete (%d)", nsel);
    if (ImGui::Button(lbl)) ImGui::OpenPopup("delete");
    if (!nsel) ImGui::EndDisabled();

    ImGui::TextColored(kMutedC, "Save to: %s", downloadDir_.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Change...") && !dialog_.joinable()) {
        dialogKind_ = 3;
        dialogDone_ = false;
        std::string start = downloadDir_;
        dialog_ = std::thread([this, start] {
            dialogFolder_ = pickFolder("Where to save files from the headset", start);
            dialogDone_ = true;
        });
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Open")) openInFileManager(pulled.empty() ? downloadDir_ : pulled);
    ImGui::Checkbox("Install APKs instead of copying them", &installApks_);
    ImGui::SameLine();
    ImGui::TextColored(kMutedC, "  Tip: drop files on this window to send them here.");

    // popups
    if (ImGui::BeginPopup("newfolder")) {
        ImGui::TextUnformatted("New folder in this place:");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool ok = ImGui::InputText("##nf", folderBuf_, sizeof(folderBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
        if ((ImGui::Button("Create") || ok) && trim(folderBuf_).size()) {
            Job j{"Creating folder", "shell " + winq("mkdir -p " + shq(joinPath(path, trim(folderBuf_))))};
            j.refreshAfter = true;
            enqueue(j);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("delete")) {
        ImGui::Text("Delete %d item%s from the headset? This cannot be undone.", nsel, nsel == 1 ? "" : "s");
        if (ImGui::Button("Delete")) {
            std::string cmd = "rm -rf";
            for (auto& n : selected_) cmd += " " + shq(joinPath(path, n));
            Job j{"Deleting", "shell " + winq(cmd)};
            j.refreshAfter = true;
            enqueue(j);
            selected_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // listing
    ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersOuter |
                         ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("files", 3, tf, ImVec2(-1, -1))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("Modified", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableHeadersRow();
        std::string open;
        for (auto& e : ents) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool sel = selected_.count(e.name) > 0;
            if (e.dir) ImGui::PushStyleColor(ImGuiCol_Text, kDirC);
            std::string text = (e.dir ? "[ ] " : "    ") + e.name + (e.dir ? "/" : "");
            if (e.dir) text[1] = '+';
            if (ImGui::Selectable((text + "##" + e.name).c_str(), sel,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    if (e.dir) open = e.name;
                } else if (ImGui::GetIO().KeyCtrl) {
                    if (sel) selected_.erase(e.name);
                    else selected_.insert(e.name);
                } else {
                    selected_.clear();
                    selected_.insert(e.name);
                }
            }
            if (e.dir) ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            if (!e.dir) ImGui::TextUnformatted(humanSize(e.size).c_str());
            ImGui::TableNextColumn();
            ImGui::TextColored(kMutedC, "%s", e.date.c_str());
        }
        if (ents.empty()) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled(busy.empty() ? "(empty folder)" : "...");
        }
        ImGui::EndTable();
        if (!open.empty()) list(joinPath(path, open));
    }
}

void DeviceTab::drawConsole(float scale) {
    std::string busy;
    size_t queued;
    std::vector<std::string> lines;
    uint64_t ver;
    {
        std::lock_guard<std::mutex> lk(m_);
        busy = busy_;
        queued = queue_.size();
        ver = linesVersion_;
        if (ver != seenLines_) lines = lines_;
    }
    ImGui::SeparatorText("adb commands");
    if (ImGui::Button("Battery")) runUserCommand("shell dumpsys battery");
    ImGui::SameLine();
    if (ImGui::Button("Storage")) runUserCommand("shell df -h /sdcard");
    ImGui::SameLine();
    if (ImGui::Button("Installed apps")) runUserCommand("shell pm list packages -3");
    ImGui::SameLine();
    if (ImGui::Button("Screenshot")) {
        char name[64];
        time_t t = time(nullptr);
        strftime(name, sizeof(name), "mirroar_%Y%m%d_%H%M%S.png", localtime(&t));
        std::string remote = std::string("/sdcard/Pictures/") + name;
        Job a{"Taking a screenshot", "shell " + winq("screencap -p " + shq(remote))};
        enqueue(a);
        Job b{"Receiving the screenshot", "pull " + winq(remote) + " " + winq(downloadDir_)};
        b.post = POST_DONE_PULL;
        b.extra = downloadDir_;
        enqueue(b);
        Job c{"Cleaning up", "shell " + winq("rm -f " + shq(remote))};
        c.echo = false;
        enqueue(c);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reboot")) ImGui::OpenPopup("reboot");
    if (ImGui::BeginPopup("reboot")) {
        ImGui::TextUnformatted("Restart the headset?");
        if (ImGui::Button("Restart")) {
            runUserCommand("reboot");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        std::lock_guard<std::mutex> lk(m_);
        lines_.clear();
        ++linesVersion_;
    }

    float inputH = ImGui::GetFrameHeightWithSpacing() * 1.2f;
    ImGui::BeginChild("console", ImVec2(-1, -inputH), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    static std::vector<std::string> shown;
    if (ver != seenLines_) shown = lines;
    for (auto& l : shown) ImGui::TextUnformatted(l.c_str());
    if (ver != seenLines_) {
        ImGui::SetScrollHereY(1.0f);
        seenLines_ = ver;
    }
    ImGui::EndChild();

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("adb");
    ImGui::SameLine();
    float right = busy.empty() ? 60 * scale : 260 * scale;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - right);
    auto histCb = [](ImGuiInputTextCallbackData* d) -> int {
        auto* self = (DeviceTab*)d->UserData;
        if (d->EventFlag != ImGuiInputTextFlags_CallbackHistory || self->history_.empty()) return 0;
        int n = (int)self->history_.size();
        if (d->EventKey == ImGuiKey_UpArrow) self->historyPos_ = self->historyPos_ < 0 ? n - 1 : std::max(0, self->historyPos_ - 1);
        else if (d->EventKey == ImGuiKey_DownArrow && self->historyPos_ >= 0) self->historyPos_ = std::min(n, self->historyPos_ + 1);
        d->DeleteChars(0, d->BufTextLen);
        if (self->historyPos_ >= 0 && self->historyPos_ < n) d->InsertChars(0, self->history_[self->historyPos_].c_str());
        return 0;
    };
    bool run = ImGui::InputTextWithHint("##cmd", "shell ls /sdcard   |   install app.apk   |   logcat -d", cmdBuf_,
                                        sizeof(cmdBuf_),
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
                                        histCb, this);
    ImGui::SameLine();
    run |= ImGui::Button("Run");
    if (run && trim(cmdBuf_).size()) {
        history_.push_back(trim(cmdBuf_));
        historyPos_ = -1;
        runUserCommand(cmdBuf_);
        cmdBuf_[0] = 0;
        ImGui::SetKeyboardFocusHere(-1);
    }
    if (!busy.empty()) {
        ImGui::SameLine();
        std::string b = busy;
        if (queued) b += " (+" + std::to_string(queued) + ")";
        if (b.size() > 26) b = b.substr(0, 25) + "...";
        ImGui::TextColored(kGoodC, "%s", b.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop")) cancel_ = true;
    }
}
