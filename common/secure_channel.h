// MirRoar - authenticated key exchange and encrypted records, shared by the PC server and the Quest client.
//
// Handshake (plaintext, framed as MsgHeader + payload):
//   server -> S_HELLO  : version, PC name, server static key, commitment = BLAKE2b(server ephemeral key)
//   client -> C_KEYS   : client static key, client ephemeral key
//   server -> S_KEYS   : server ephemeral key (the client checks it against the commitment)
// Both sides then mix three X25519 results (ephemeral-ephemeral, server static-client ephemeral,
// server ephemeral-client static) with the transcript hash into one key per direction.
//
// The commitment fixes both ephemeral keys before either side sees the other one, so a man in the middle
// can't search for keys that give both victims the same 6-digit pairing code. Once a headset and a PC know
// each other's static key (after the user approved the code once), only the real owners of those keys can
// derive the session keys: no code is needed again.
//
// Records after the handshake: u32 length | 16-byte MAC | ciphertext (XChaCha20-Poly1305, counter nonces).
// The plaintext of a record is one MsgHeader + payload.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>

extern "C" {
#include "crypto/monocypher.h"
}

#ifndef _WIN32
#include <stdlib.h>
#endif

namespace mirroar {

#ifdef _WIN32
void randomBytes(uint8_t* out, size_t n);  // system_win.cpp (BCryptGenRandom)
#else
inline void randomBytes(uint8_t* out, size_t n) { arc4random_buf(out, n); }
#endif

struct KeyPair {
    uint8_t secret[32];
    uint8_t pub[32];
    void generate() {
        randomBytes(secret, 32);
        crypto_x25519_public_key(pub, secret);
    }
    void fromSecret(const uint8_t s[32]) {
        memcpy(secret, s, 32);
        crypto_x25519_public_key(pub, secret);
    }
    void wipe() { crypto_wipe(secret, 32); }
};

inline std::string toHex(const uint8_t* d, size_t n) {
    static const char* k = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s += k[d[i] >> 4];
        s += k[d[i] & 15];
    }
    return s;
}

inline bool fromHex(const std::string& s, uint8_t* out, size_t n) {
    if (s.size() < n * 2) return false;
    auto v = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; ++i) {
        int a = v(s[i * 2]), b = v(s[i * 2 + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = (uint8_t)(a * 16 + b);
    }
    return true;
}

// Short fingerprint of a static key, for lists in the UI.
inline std::string keyFingerprint(const uint8_t pub[32]) {
    uint8_t h[8];
    crypto_blake2b(h, sizeof(h), pub, 32);
    std::string x = toHex(h, 4);
    return x.substr(0, 4) + "-" + x.substr(4);
}

inline void commitment(uint8_t out[32], const uint8_t ephemeralPub[32]) {
    static const char kTag[] = "MirRoar commit v5";
    crypto_blake2b_ctx c;
    crypto_blake2b_init(&c, 32);
    crypto_blake2b_update(&c, (const uint8_t*)kTag, sizeof(kTag));
    crypto_blake2b_update(&c, ephemeralPub, 32);
    crypto_blake2b_final(&c, out);
}

struct SessionKeys {
    uint8_t serverToClient[32];
    uint8_t clientToServer[32];
    uint32_t code;  // 6-digit pairing code (same on both sides unless someone is in the middle)
    void wipe() {
        crypto_wipe(serverToClient, 32);
        crypto_wipe(clientToServer, 32);
    }
};

// transcript: the S_HELLO, C_KEYS and S_KEYS payloads, in order.
// dhEE = X25519(eph, peer eph); dhSE = X25519(server static, client eph); dhES = X25519(server eph, client static)
inline void deriveKeys(const uint8_t* hello, size_t helloLen, const uint8_t* ckeys, size_t ckeysLen,
                       const uint8_t* skeys, size_t skeysLen, const uint8_t dhEE[32], const uint8_t dhSE[32],
                       const uint8_t dhES[32], SessionKeys& out) {
    static const char kTag[] = "MirRoar handshake v5";
    uint8_t h[64];
    crypto_blake2b_ctx c;
    crypto_blake2b_init(&c, 64);
    crypto_blake2b_update(&c, (const uint8_t*)kTag, sizeof(kTag));
    crypto_blake2b_update(&c, hello, helloLen);
    crypto_blake2b_update(&c, ckeys, ckeysLen);
    crypto_blake2b_update(&c, skeys, skeysLen);
    crypto_blake2b_final(&c, h);

    uint8_t okm[64];
    crypto_blake2b_keyed_init(&c, 64, h, 64);
    crypto_blake2b_update(&c, dhEE, 32);
    crypto_blake2b_update(&c, dhSE, 32);
    crypto_blake2b_update(&c, dhES, 32);
    crypto_blake2b_final(&c, okm);
    memcpy(out.serverToClient, okm, 32);
    memcpy(out.clientToServer, okm + 32, 32);

    // The code depends only on the public transcript: both sides see the same one only if they saw the same keys.
    uint8_t sas[8];
    static const char kSas[] = "MirRoar pairing code";
    crypto_blake2b_keyed(sas, sizeof(sas), h, 64, (const uint8_t*)kSas, sizeof(kSas));
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | sas[i];
    out.code = (uint32_t)(v % 1000000);
    crypto_wipe(okm, sizeof(okm));
    crypto_wipe(h, sizeof(h));
}

inline std::string formatCode(uint32_t code) {
    char b[16];
    snprintf(b, sizeof(b), "%03u %03u", code / 1000, code % 1000);
    return b;
}

// One direction of the encrypted stream.
class CipherState {
public:
    static constexpr size_t kOverhead = 4 + 16;  // length + MAC

    void init(const uint8_t key[32]) {
        memcpy(key_, key, 32);
        counter_ = 0;
        ready_ = true;
    }
    void wipe() {
        crypto_wipe(key_, 32);
        ready_ = false;
    }
    bool ready() const { return ready_; }

    // Encrypts buf[kOverhead .. kOverhead+len) in place and fills in the length and MAC in front.
    void seal(uint8_t* buf, size_t len) {
        uint32_t l = (uint32_t)len;
        memcpy(buf, &l, 4);
        uint8_t nonce[24];
        nextNonce(nonce);
        crypto_aead_lock(buf + kOverhead, buf + 4, key_, nonce, buf, 4, buf + kOverhead, len);
    }
    // Decrypts in place. lenField: the 4 length bytes as received; mac: the 16 MAC bytes.
    bool open(const uint8_t lenField[4], const uint8_t mac[16], uint8_t* data, size_t len) {
        uint8_t nonce[24];
        nextNonce(nonce);
        return crypto_aead_unlock(data, mac, key_, nonce, lenField, 4, data, len) == 0;
    }

private:
    void nextNonce(uint8_t nonce[24]) {
        memset(nonce, 0, 24);
        uint64_t n = counter_++;
        memcpy(nonce, &n, 8);
    }
    uint8_t key_[32] = {};
    uint64_t counter_ = 0;
    bool ready_ = false;
};

}  // namespace mirroar
