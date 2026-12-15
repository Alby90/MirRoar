// MirRoar server - "Headset files & adb" tab: browse the headset storage, send/receive files,
// install APKs and run adb commands. Every adb call runs on a worker thread.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

class DeviceTab {
public:
    DeviceTab();
    ~DeviceTab();
    // configuredAdb: the adb path from the settings (empty = search for it)
    void draw(float scale, const std::string& configuredAdb);
    // A file dropped on the window: sent to the folder being shown (APKs are installed if enabled).
    void dropFile(const std::string& localPath);

private:
    struct Entry {
        std::string name;
        bool dir = false;
        long long size = 0;
        std::string date;
    };
    struct Device {
        std::string serial, state, model;
    };
    enum Post { POST_NONE, POST_LIST, POST_DEVICES, POST_WIFI_IP, POST_DONE_PULL };
    struct Job {
        std::string label;
        std::string args;       // after "adb" (and "-s SERIAL" unless global)
        bool global = false;    // no -s
        bool echo = true;       // write the command and its output to the console
        Post post = POST_NONE;
        bool refreshAfter = false;
        int delayMs = 0;        // wait before running
        std::string extra;      // POST_LIST: the listed folder; POST_DONE_PULL: the local folder
    };

    void enqueue(Job j);
    void worker();
    void runJob(const Job& j);
    void console(const std::string& text);
    void refreshDevices();
    void list(const std::string& path);
    void sendFiles(const std::vector<std::string>& files);
    void runUserCommand(const std::string& line);

    void drawDevices(float scale);
    void drawBrowser(float scale);
    void drawConsole(float scale);

    // worker
    std::thread thread_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    bool stop_ = false;
    std::atomic<bool> cancel_{false};
    std::string busy_;  // label of the running job ("" = idle)

    // shared state (guarded by m_)
    std::string adb_;
    std::vector<Device> devices_;
    std::string serial_;
    std::string path_ = "/sdcard";
    std::vector<Entry> entries_;
    std::string listError_;
    std::vector<std::string> lines_;
    std::string partial_;
    uint64_t linesVersion_ = 0;
    std::string lastPullDir_;

    // GUI only
    std::string configuredAdb_ = "?";
    std::set<std::string> selected_;
    char pathBuf_[512] = {};
    std::string shownPath_;
    char cmdBuf_[512] = {};
    char folderBuf_[128] = {};
    char wifiBuf_[64] = {};
    std::string downloadDir_;
    bool installApks_ = true;
    uint64_t seenLines_ = 0;
    std::vector<std::string> history_;
    int historyPos_ = -1;
    // file dialogs run on their own thread so the window keeps drawing
    std::thread dialog_;
    std::atomic<bool> dialogDone_{false};
    int dialogKind_ = 0;  // 1 send, 2 install, 3 download folder
    std::vector<std::string> dialogFiles_;
    std::string dialogFolder_;
};
