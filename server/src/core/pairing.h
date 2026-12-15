// MirRoar server - identity key of this PC, headsets the user has paired, and pairing requests waiting
// for an answer in the GUI. Thread-safe.
#pragma once
#include <stdint.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

#include "../../../common/secure_channel.h"

class PairingStore {
public:
    // Loads (or creates) <dir>/identity.key and <dir>/paired_headsets.txt.
    void load(const std::string& dir);
    const mirroar::KeyPair& identity() const { return identity_; }

    bool isPaired(const uint8_t key[32]);
    void add(const uint8_t key[32], const std::string& name);
    void forget(const std::string& keyHex);

    struct Entry {
        std::string keyHex, name, fingerprint;
    };
    std::vector<Entry> list();

    struct Request {
        uint64_t id;
        std::string name, peer, code, fingerprint;
    };
    // A headset asks to pair: shown in the GUI until answered, cancelled or timed out.
    uint64_t request(const uint8_t key[32], const std::string& name, const std::string& peer, uint32_t code);
    // 1 = allowed, 0 = denied, -1 = timed out or `alive` became false.
    int waitAnswer(uint64_t id, int timeoutMs, const std::atomic<bool>& alive);
    void answer(uint64_t id, bool allow);
    std::vector<Request> pending();
    // Refused in the last 10 minutes: refused again without bothering the user.
    bool recentlyDenied(const uint8_t key[32]);
    // Already waiting for an answer (the same headset reconnected): don't stack a second popup.
    bool pendingFor(const uint8_t key[32]);

private:
    void save();

    std::mutex m_;
    std::condition_variable cv_;
    std::string path_;
    mirroar::KeyPair identity_{};
    struct Paired {
        uint8_t key[32];
        std::string name;
    };
    std::vector<Paired> paired_;
    struct Pending {
        Request req;
        std::array<uint8_t, 32> key{};
        int answer = -1;
    };
    std::vector<Pending> pending_;
    struct Denied {
        std::array<uint8_t, 32> key;
        std::chrono::steady_clock::time_point at;
    };
    std::vector<Denied> denied_;
    uint64_t nextId_ = 1;
};
