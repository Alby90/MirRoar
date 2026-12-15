#include "pairing.h"

#include <stdio.h>

#include <algorithm>
#include <chrono>

#include "log.h"

using namespace mirroar;

// False at the end of the file or on a read error.
static bool readLine(FILE* f, std::string& s) {
    char buf[512];
    if (!fgets(buf, sizeof(buf), f)) return false;
    s = buf;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return true;
}

void PairingStore::load(const std::string& dir) {
    std::lock_guard<std::mutex> lk(m_);
    path_ = dir + "/paired_headsets.txt";
    std::string idPath = dir + "/identity.key";
    bool ok = false;
    if (FILE* f = fopen(idPath.c_str(), "rb")) {
        uint8_t secret[32];
        std::string line;
        if (readLine(f, line) && fromHex(line, secret, 32)) {
            identity_.fromSecret(secret);
            ok = true;
        }
        crypto_wipe(secret, 32);
        fclose(f);
    }
    if (!ok) {
        identity_.generate();
        if (FILE* f = fopen(idPath.c_str(), "wb")) {
            fprintf(f, "%s\n", toHex(identity_.secret, 32).c_str());
            fclose(f);
            logf("Created the identity key of this PC (%s)", keyFingerprint(identity_.pub).c_str());
        } else {
            logf("Cannot save %s: headsets will have to pair again after a restart", idPath.c_str());
        }
    }
    paired_.clear();
    if (FILE* f = fopen(path_.c_str(), "rb")) {
        for (std::string line; readLine(f, line);) {
            Paired p;
            if (line.size() < 64 || !fromHex(line, p.key, 32)) continue;
            p.name = line.size() > 65 ? line.substr(65) : "Headset";
            paired_.push_back(p);
        }
        fclose(f);
    }
}

void PairingStore::save() {
    FILE* f = fopen(path_.c_str(), "wb");
    if (!f) return;
    for (auto& p : paired_) fprintf(f, "%s %s\n", toHex(p.key, 32).c_str(), p.name.c_str());
    fclose(f);
}

bool PairingStore::isPaired(const uint8_t key[32]) {
    std::lock_guard<std::mutex> lk(m_);
    for (auto& p : paired_)
        if (crypto_verify32(p.key, key) == 0) return true;
    return false;
}

void PairingStore::add(const uint8_t key[32], const std::string& name) {
    std::lock_guard<std::mutex> lk(m_);
    for (auto& p : paired_)
        if (crypto_verify32(p.key, key) == 0) return;
    Paired p;
    memcpy(p.key, key, 32);
    p.name = name.empty() ? "Headset" : name;
    for (char& c : p.name)
        if (c == '\n' || c == '\r') c = ' ';
    paired_.push_back(p);
    save();
}

void PairingStore::forget(const std::string& keyHex) {
    std::lock_guard<std::mutex> lk(m_);
    paired_.erase(std::remove_if(paired_.begin(), paired_.end(),
                                 [&](const Paired& p) { return toHex(p.key, 32) == keyHex; }),
                  paired_.end());
    save();
}

std::vector<PairingStore::Entry> PairingStore::list() {
    std::lock_guard<std::mutex> lk(m_);
    std::vector<Entry> out;
    for (auto& p : paired_) out.push_back({toHex(p.key, 32), p.name, keyFingerprint(p.key)});
    return out;
}

uint64_t PairingStore::request(const uint8_t key[32], const std::string& name, const std::string& peer, uint32_t code) {
    std::lock_guard<std::mutex> lk(m_);
    Pending p;
    p.req = {nextId_++, name, peer, formatCode(code), keyFingerprint(key)};
    memcpy(p.key.data(), key, 32);
    pending_.push_back(p);
    return p.req.id;
}

int PairingStore::waitAnswer(uint64_t id, int timeoutMs, const std::atomic<bool>& alive) {
    std::unique_lock<std::mutex> lk(m_);
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    int result = -1;
    for (;;) {
        auto it = std::find_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return p.req.id == id; });
        if (it == pending_.end()) break;
        if (it->answer >= 0 || !alive || std::chrono::steady_clock::now() >= until) {
            result = it->answer;
            pending_.erase(it);
            break;
        }
        cv_.wait_for(lk, std::chrono::milliseconds(200));
    }
    return result;
}

void PairingStore::answer(uint64_t id, bool allow) {
    std::lock_guard<std::mutex> lk(m_);
    for (auto& p : pending_)
        if (p.req.id == id) {
            p.answer = allow ? 1 : 0;
            if (!allow) denied_.push_back({p.key, std::chrono::steady_clock::now()});
        }
    cv_.notify_all();
}

bool PairingStore::recentlyDenied(const uint8_t key[32]) {
    std::lock_guard<std::mutex> lk(m_);
    auto now = std::chrono::steady_clock::now();
    denied_.erase(std::remove_if(denied_.begin(), denied_.end(),
                                 [&](const Denied& d) { return now - d.at > std::chrono::minutes(10); }),
                  denied_.end());
    for (auto& d : denied_)
        if (memcmp(d.key.data(), key, 32) == 0) return true;
    return false;
}

bool PairingStore::pendingFor(const uint8_t key[32]) {
    std::lock_guard<std::mutex> lk(m_);
    for (auto& p : pending_)
        if (p.answer < 0 && memcmp(p.key.data(), key, 32) == 0) return true;
    return false;
}

std::vector<PairingStore::Request> PairingStore::pending() {
    std::lock_guard<std::mutex> lk(m_);
    std::vector<Request> out;
    for (auto& p : pending_)
        if (p.answer < 0) out.push_back(p.req);
    return out;
}
