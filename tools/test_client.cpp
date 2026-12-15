// MirRoar - desktop test client (Windows): handshake, encryption, pairing and video stream check.
// Build (MSYS2 MinGW):
//   gcc -O2 -c common/crypto/monocypher.c -o monocypher.o
//   g++ -std=c++17 -O2 -Icommon tools/test_client.cpp monocypher.o -o test_client.exe -lws2_32 -lbcrypt
// Usage: test_client [ip=127.0.0.1] [port=47800] [seconds=5] [codecMask=3 (bit0 H.264, bit1 HEVC, bit2 AV1)] [tamper=0]
// From 127.0.0.1 the server allows the client without a code (like USB) and remembers it as "Test client":
// remove it afterwards with Forget in the server window.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include "protocol.h"
#include "secure_channel.h"

namespace mirroar {
void randomBytes(uint8_t* out, size_t n) { BCryptGenRandom(nullptr, out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG); }
}
using namespace mirroar;

static bool recvAll(SOCKET s, void* b, size_t n) {
    char* p = (char*)b;
    while (n) {
        int r = recv(s, p, (int)n, 0);
        if (r <= 0) return false;
        p += r;
        n -= r;
    }
    return true;
}
static bool sendAll(SOCKET s, const void* b, size_t n) {
    const char* p = (const char*)b;
    while (n) {
        int r = send(s, p, (int)n, 0);
        if (r <= 0) return false;
        p += r;
        n -= r;
    }
    return true;
}

int main(int argc, char** argv) {
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    const char* ip = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : 47800;
    int secs = argc > 3 ? atoi(argv[3]) : 5;
    uint32_t codecMask = argc > 4 ? (uint32_t)atoi(argv[4]) : 3;
    bool tamper = argc > 5 && atoi(argv[5]) != 0;
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    inet_pton(AF_INET, ip, &a.sin_addr);
    if (connect(s, (sockaddr*)&a, sizeof(a)) != 0) {
        printf("connect failed\n");
        return 1;
    }
    DWORD to = 8000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
    MsgHeader h;
    SHello sh{};
    if (!recvAll(s, &h, sizeof(h)) || h.type != S_HELLO || h.size != sizeof(sh) || !recvAll(s, &sh, sizeof(sh))) {
        printf("bad hello\n");
        return 1;
    }
    printf("S_HELLO v%u from '%s' key %s\n", sh.version, sh.name, keyFingerprint(sh.serverKey).c_str());
    KeyPair id, eph;
    id.generate();
    eph.generate();
    CKeys ck{};
    memcpy(ck.clientKey, id.pub, 32);
    memcpy(ck.ephemeralKey, eph.pub, 32);
    h = {sizeof(ck), C_KEYS, 0};
    sendAll(s, &h, sizeof(h));
    sendAll(s, &ck, sizeof(ck));
    SKeys sk{};
    if (!recvAll(s, &h, sizeof(h)) || h.type != S_KEYS || !recvAll(s, &sk, sizeof(sk))) {
        printf("bad S_KEYS\n");
        return 1;
    }
    uint8_t c[32];
    commitment(c, sk.ephemeralKey);
    printf("commitment %s\n", crypto_verify32(c, sh.commitment) == 0 ? "OK" : "MISMATCH");
    uint8_t ee[32], se[32], es[32];
    crypto_x25519(ee, eph.secret, sk.ephemeralKey);
    crypto_x25519(se, eph.secret, sh.serverKey);
    crypto_x25519(es, id.secret, sk.ephemeralKey);
    SessionKeys keys;
    deriveKeys((uint8_t*)&sh, sizeof(sh), (uint8_t*)&ck, sizeof(ck), (uint8_t*)&sk, sizeof(sk), ee, se, es, keys);
    if (tamper) keys.clientToServer[0] ^= 1;
    printf("pairing code %s\n", formatCode(keys.code).c_str());
    CipherState tx, rx;
    tx.init(keys.clientToServer);
    rx.init(keys.serverToClient);
    auto sendMsg = [&](uint16_t type, const void* d, size_t n) {
        std::vector<uint8_t> b(CipherState::kOverhead + sizeof(MsgHeader) + n);
        MsgHeader mh{(uint32_t)n, type, 0};
        memcpy(b.data() + CipherState::kOverhead, &mh, sizeof(mh));
        memcpy(b.data() + CipherState::kOverhead + sizeof(mh), d, n);
        tx.seal(b.data(), sizeof(mh) + n);
        sendAll(s, b.data(), b.size());
    };
    CHello ch{};
    ch.version = kProtocolVersion;
    strcpy(ch.deviceName, "Test client");
    ch.monitorMask = 1;
    ch.codecMask = codecMask;
    sendMsg(C_HELLO, &ch, sizeof(ch));
    // an input message before being trusted: must be ignored by the server
    CMouseMove mm{0, 0.5f, 0.5f};
    sendMsg(C_MOUSE_MOVE, &mm, sizeof(mm));

    DWORD end = GetTickCount() + secs * 1000;
    int frames = 0, keyFrames = 0;
    size_t bytes = 0;
    while (GetTickCount() < end) {
        uint8_t head[CipherState::kOverhead];
        if (!recvAll(s, head, sizeof(head))) {
            printf("connection closed\n");
            break;
        }
        uint32_t len;
        memcpy(&len, head, 4);
        std::vector<uint8_t> b(len);
        if (!recvAll(s, b.data(), len)) break;
        if (!rx.open(head, head + 4, b.data(), len)) {
            printf("MAC FAILED\n");
            return 1;
        }
        memcpy(&h, b.data(), sizeof(h));
        const uint8_t* p = b.data() + sizeof(h);
        switch (h.type) {
            case S_PAIR_STATUS:
                printf("S_PAIR_STATUS %u\n", ((const SPairStatus*)p)->status);
                break;
            case S_MONITOR_LIST:
                printf("S_MONITOR_LIST %u monitors\n", ((const SMonitorList*)p)->count);
                break;
            case S_VIDEO_CONFIG: {
                auto* v = (const SVideoConfig*)p;
                printf("S_VIDEO_CONFIG stream %u codec %s %ux%u\n", v->stream, codecName(v->codec), v->width, v->height);
                break;
            }
            case S_VIDEO_FRAME: {
                auto* f = (const SVideoFrame*)p;
                ++frames;
                bytes += h.size;
                if (f->flags & FRAME_KEY) {
                    const uint8_t* d = p + sizeof(SVideoFrame);
                    int nal = -1;
                    for (size_t i = 0; i + 3 < h.size - sizeof(SVideoFrame); ++i)
                        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) {
                            nal = d[i + 3];
                            break;
                        }
                    if (keyFrames++ < 2) printf("key frame %u bytes, first NAL byte %02x\n", h.size, nal);
                }
                break;
            }
            default:
                break;
        }
    }
    printf("%d frames, %d key, %zu bytes\n", frames, keyFrames, bytes);
    return 0;
}
