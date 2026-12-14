#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../../sdk/inc/main.h"
#include "../../sdk/inc/types.h"
#include "../../sdk/inc/natives.h"

namespace {

// ---------------------------------------------------------------------------
// Wire Protocol ("VMP+" v1 over UDP port 7757, multiplexed by vimp-mux)
// ---------------------------------------------------------------------------
constexpr uint8_t VMP_PROTO_VER = 1;
constexpr uint8_t TYPE_STATE = 1;
constexpr uint8_t TYPE_CHAT = 2;
constexpr uint8_t TYPE_VOICE = 3;
constexpr uint8_t TYPE_LEAVE = 4;
constexpr uint8_t TYPE_ROSTER = 10;

constexpr size_t kVoiceSampleRate = 8000;
constexpr size_t kVoiceFrameSamples = 160;  // 20 ms at 8 kHz
constexpr size_t kMaxRosterEntries = 24;

#pragma pack(push, 1)
struct VmpHeader {
    char magic[4];
    uint8_t ver;
    uint8_t type;
};

struct VmpState {
    VmpHeader h;
    uint32_t clientId;
    float x;
    float y;
    float z;
    uint8_t inVeh;
    uint8_t speaking;
    char name[32];
};

struct VmpRosterEntry {
    uint32_t id;
    float x;
    float y;
    float z;
    uint8_t inVeh;
    uint8_t speaking;
    char name[32];
};

struct VmpRoster {
    VmpHeader h;
    uint8_t count;
    VmpRosterEntry entries[kMaxRosterEntries];
};

struct VmpChat {
    VmpHeader h;
    uint32_t clientId;
    char sender[32];
    char text[160];
};

struct VmpVoice {
    VmpHeader h;
    uint32_t clientId;
    uint32_t seq;
    uint16_t sampleCount;
    char sender[32];
    uint8_t ulaw[320];
};

struct VmpLeave {
    VmpHeader h;
    uint32_t clientId;
};
#pragma pack(pop)

// ---------------------------------------------------------------------------
// Shared State & Config
// ---------------------------------------------------------------------------
HMODULE g_module = nullptr;
std::string g_baseDir;
std::string g_iniPath;
std::string g_kvpPath;
std::string g_serverHost = "cloud.kaliw.com.br";
std::string g_serverPort = "7757";
std::string g_playerName = "Player";
uint32_t g_clientId = 0;

std::atomic<bool> g_running{false};
std::atomic<bool> g_menuOpen{false};
std::atomic<bool> g_chatTyping{false};
std::atomic<bool> g_chatSubmitReq{false};
std::atomic<bool> g_localSpeaking{false};
std::atomic<bool> g_localInVeh{false};
std::atomic<float> g_localX{0.0f};
std::atomic<float> g_localY{0.0f};
std::atomic<float> g_localZ{0.0f};

struct RemotePlayerView {
    uint32_t id = 0;
    bool fromVmp = false;
    std::string name;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float targetX = 0.0f;
    float targetY = 0.0f;
    float targetZ = 0.0f;
    bool inVeh = false;
    bool speaking = false;
    ULONGLONG lastSeenMs = 0;
    ULONGLONG speakUntilMs = 0;
};

struct ChatLine {
    std::string sender;
    std::string text;
    ULONGLONG recvMs = 0;
};

struct TeleportReq {
    bool pending = false;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    std::string name;
};

std::mutex g_rosterMtx;
std::unordered_map<uint32_t, RemotePlayerView> g_vmpRoster;
std::vector<RemotePlayerView> g_kvpRoster;
int g_kvpMyId = -1;
int g_menuIdx = 0;
TeleportReq g_tpReq{};

std::mutex g_chatMtx;
std::string g_chatInput;
std::vector<ChatLine> g_chatLines;
ULONGLONG g_lastChatRxMs = 0;

std::mutex g_outMtx;
std::vector<VmpChat> g_outChats;
std::vector<VmpVoice> g_outVoice;

std::thread g_netThread;
std::thread g_kvpThread;
std::thread g_capThread;
std::thread g_playThread;

bool gameHasFocus() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return fg != nullptr && pid == GetCurrentProcessId();
}

std::string trimCopy(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

void popLastUtf8Char(std::string& s) {
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) {
        s.pop_back();
    }
    if (!s.empty()) {
        s.pop_back();
    }
}

void loadIniConfig(HMODULE mod) {
    char buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameA(mod, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::string p(buf, n);
        size_t s = p.find_last_of("\\/");
        g_baseDir = (s == std::string::npos) ? "" : p.substr(0, s + 1);
    }
    g_iniPath = g_baseDir + "vimp.ini";
    g_kvpPath = g_baseDir + "vimp-kvp-tp-amigo.txt";

    char userBuf[64]{};
    DWORD userLen = sizeof(userBuf);
    if (GetUserNameA(userBuf, &userLen) && userBuf[0]) {
        g_playerName = userBuf;
    }

    char iniName[64]{};
    GetPrivateProfileStringA("vimp", "name", "", iniName, sizeof(iniName), g_iniPath.c_str());
    std::string cleanName = trimCopy(iniName);
    if (!cleanName.empty()) {
        if (cleanName.size() > 31) cleanName.resize(31);
        g_playerName = cleanName;
    }

    char iniSrv[128]{};
    GetPrivateProfileStringA("vimp", "server", "cloud.kaliw.com.br:7757", iniSrv, sizeof(iniSrv), g_iniPath.c_str());
    std::string srv = trimCopy(iniSrv);
    if (!srv.empty()) {
        size_t colon = srv.rfind(':');
        if (colon != std::string::npos && colon > 0 && colon + 1 < srv.size()) {
            g_serverHost = srv.substr(0, colon);
            g_serverPort = srv.substr(colon + 1);
        } else {
            g_serverHost = srv;
            g_serverPort = "7757";
        }
    }

    g_clientId = (GetCurrentProcessId() * 2654435761u) ^ static_cast<uint32_t>(GetTickCount64());
    if (g_clientId == 0) g_clientId = 0x564D5031u;
}

// ---------------------------------------------------------------------------
// Dynamic Voice Engine (winmm.dll + G.711 u-law 8kHz mono, Push-to-Talk 'Y')
// ---------------------------------------------------------------------------
namespace VoiceEngine {

inline uint8_t pcm16ToUlaw(int16_t sample) {
    int sign = (sample < 0) ? 0x80 : 0;
    int pcm = (sample < 0) ? -static_cast<int>(sample) : static_cast<int>(sample);
    if (pcm > 32635) pcm = 32635;
    pcm += 0x84;

    int exp = 7;
    for (int mask = 0x4000; (pcm & mask) == 0 && exp > 0; --exp, mask >>= 1) {}
    int mant = (pcm >> (exp + 3)) & 0x0F;
    return static_cast<uint8_t>(~(sign | (exp << 4) | mant));
}

inline int16_t ulawToPcm16(uint8_t u) {
    u = static_cast<uint8_t>(~u);
    int sign = u & 0x80;
    int exp = (u >> 4) & 0x07;
    int mant = u & 0x0F;
    int mag = ((mant << 3) + 0x84) << exp;
    int sample = sign ? (0x84 - mag) : (mag - 0x84);
    return static_cast<int16_t>(std::clamp(sample, -32768, 32767));
}

using PfnWaveInOpen = MMRESULT(WINAPI*)(LPHWAVEIN, UINT, LPCWAVEFORMATEX, DWORD_PTR, DWORD_PTR, DWORD);
using PfnWaveInPrepareHeader = MMRESULT(WINAPI*)(HWAVEIN, LPWAVEHDR, UINT);
using PfnWaveInUnprepareHeader = MMRESULT(WINAPI*)(HWAVEIN, LPWAVEHDR, UINT);
using PfnWaveInAddBuffer = MMRESULT(WINAPI*)(HWAVEIN, LPWAVEHDR, UINT);
using PfnWaveInStart = MMRESULT(WINAPI*)(HWAVEIN);
using PfnWaveInStop = MMRESULT(WINAPI*)(HWAVEIN);
using PfnWaveInReset = MMRESULT(WINAPI*)(HWAVEIN);
using PfnWaveInClose = MMRESULT(WINAPI*)(HWAVEIN);

using PfnWaveOutOpen = MMRESULT(WINAPI*)(LPHWAVEOUT, UINT, LPCWAVEFORMATEX, DWORD_PTR, DWORD_PTR, DWORD);
using PfnWaveOutPrepareHeader = MMRESULT(WINAPI*)(HWAVEOUT, LPWAVEHDR, UINT);
using PfnWaveOutUnprepareHeader = MMRESULT(WINAPI*)(HWAVEOUT, LPWAVEHDR, UINT);
using PfnWaveOutWrite = MMRESULT(WINAPI*)(HWAVEOUT, LPWAVEHDR, UINT);
using PfnWaveOutReset = MMRESULT(WINAPI*)(HWAVEOUT);
using PfnWaveOutClose = MMRESULT(WINAPI*)(HWAVEOUT);

struct WinMmApi {
    HMODULE mod = nullptr;
    PfnWaveInOpen inOpen = nullptr;
    PfnWaveInPrepareHeader inPrep = nullptr;
    PfnWaveInUnprepareHeader inUnprep = nullptr;
    PfnWaveInAddBuffer inAdd = nullptr;
    PfnWaveInStart inStart = nullptr;
    PfnWaveInStop inStop = nullptr;
    PfnWaveInReset inReset = nullptr;
    PfnWaveInClose inClose = nullptr;

    PfnWaveOutOpen outOpen = nullptr;
    PfnWaveOutPrepareHeader outPrep = nullptr;
    PfnWaveOutUnprepareHeader outUnprep = nullptr;
    PfnWaveOutWrite outWrite = nullptr;
    PfnWaveOutReset outReset = nullptr;
    PfnWaveOutClose outClose = nullptr;

    bool load() {
        if (mod && inOpen && outOpen) return true;
        if (!mod) mod = GetModuleHandleA("winmm.dll");
        if (!mod) mod = LoadLibraryA("winmm.dll");
        if (!mod) return false;

        inOpen = reinterpret_cast<PfnWaveInOpen>(GetProcAddress(mod, "waveInOpen"));
        inPrep = reinterpret_cast<PfnWaveInPrepareHeader>(GetProcAddress(mod, "waveInPrepareHeader"));
        inUnprep = reinterpret_cast<PfnWaveInUnprepareHeader>(GetProcAddress(mod, "waveInUnprepareHeader"));
        inAdd = reinterpret_cast<PfnWaveInAddBuffer>(GetProcAddress(mod, "waveInAddBuffer"));
        inStart = reinterpret_cast<PfnWaveInStart>(GetProcAddress(mod, "waveInStart"));
        inStop = reinterpret_cast<PfnWaveInStop>(GetProcAddress(mod, "waveInStop"));
        inReset = reinterpret_cast<PfnWaveInReset>(GetProcAddress(mod, "waveInReset"));
        inClose = reinterpret_cast<PfnWaveInClose>(GetProcAddress(mod, "waveInClose"));

        outOpen = reinterpret_cast<PfnWaveOutOpen>(GetProcAddress(mod, "waveOutOpen"));
        outPrep = reinterpret_cast<PfnWaveOutPrepareHeader>(GetProcAddress(mod, "waveOutPrepareHeader"));
        outUnprep = reinterpret_cast<PfnWaveOutUnprepareHeader>(GetProcAddress(mod, "waveOutUnprepareHeader"));
        outWrite = reinterpret_cast<PfnWaveOutWrite>(GetProcAddress(mod, "waveOutWrite"));
        outReset = reinterpret_cast<PfnWaveOutReset>(GetProcAddress(mod, "waveOutReset"));
        outClose = reinterpret_cast<PfnWaveOutClose>(GetProcAddress(mod, "waveOutClose"));

        return inOpen && inPrep && inUnprep && inAdd && inStart && inStop && inReset && inClose &&
               outOpen && outPrep && outUnprep && outWrite && outReset && outClose;
    }
};

struct SpeakerBuffer {
    std::vector<int16_t> samples;
    ULONGLONG lastActiveMs = 0;
};

WinMmApi g_mm;
std::mutex g_rxMtx;
std::unordered_map<uint32_t, SpeakerBuffer> g_rxAudio;
uint32_t g_voiceSeq = 1;

void enqueueRemoteAudio(uint32_t playerId, const uint8_t* ulawData, uint16_t count) {
    if (!ulawData || count == 0) return;
    if (count > kVoiceFrameSamples) count = static_cast<uint16_t>(kVoiceFrameSamples);

    std::lock_guard<std::mutex> lk(g_rxMtx);
    auto& spk = g_rxAudio[playerId];
    spk.lastActiveMs = GetTickCount64();
    if (spk.samples.size() > kVoiceSampleRate) {
        spk.samples.erase(spk.samples.begin(),
                          spk.samples.begin() + static_cast<ptrdiff_t>(spk.samples.size() - kVoiceFrameSamples * 4));
    }
    spk.samples.reserve(spk.samples.size() + count);
    for (uint16_t i = 0; i < count; ++i) {
        spk.samples.push_back(ulawToPcm16(ulawData[i]));
    }
}

void captureThreadEntry() {
    if (!g_mm.load()) return;

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = static_cast<DWORD>(kVoiceSampleRate);
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    constexpr int kNumBufs = 4;
    HWAVEIN hIn = nullptr;
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    int16_t bufs[kNumBufs][kVoiceFrameSamples]{};
    WAVEHDR hdrs[kNumBufs]{};

    if (!ev || g_mm.inOpen(&hIn, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(ev), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        if (ev) CloseHandle(ev);
        return;
    }

    for (int i = 0; i < kNumBufs; ++i) {
        std::memset(&hdrs[i], 0, sizeof(WAVEHDR));
        hdrs[i].lpData = reinterpret_cast<LPSTR>(bufs[i]);
        hdrs[i].dwBufferLength = static_cast<DWORD>(kVoiceFrameSamples * sizeof(int16_t));
        g_mm.inPrep(hIn, &hdrs[i], sizeof(WAVEHDR));
        g_mm.inAdd(hIn, &hdrs[i], sizeof(WAVEHDR));
    }
    g_mm.inStart(hIn);

    while (g_running.load()) {
        WaitForSingleObject(ev, 60);
        if (!g_running.load()) break;

        for (int i = 0; i < kNumBufs; ++i) {
            if ((hdrs[i].dwFlags & WHDR_DONE) == 0) continue;

            uint32_t sc = static_cast<uint32_t>(hdrs[i].dwBytesRecorded / sizeof(int16_t));
            if (sc > kVoiceFrameSamples) sc = static_cast<uint32_t>(kVoiceFrameSamples);

            bool active = (sc > 0) && gameHasFocus() && !g_chatTyping.load() && !g_menuOpen.load() &&
                          ((GetAsyncKeyState('Y') & 0x8000) != 0);
            g_localSpeaking.store(active);

            if (active && sc > 0) {
                VmpVoice vp{};
                std::memcpy(vp.h.magic, "VMP+", 4);
                vp.h.ver = VMP_PROTO_VER;
                vp.h.type = TYPE_VOICE;
                vp.clientId = g_clientId;
                vp.seq = g_voiceSeq++;
                vp.sampleCount = static_cast<uint16_t>(sc);
                std::snprintf(vp.sender, sizeof(vp.sender), "%s", g_playerName.c_str());
                for (uint32_t s = 0; s < sc; ++s) {
                    vp.ulaw[s] = pcm16ToUlaw(bufs[i][s]);
                }

                std::lock_guard<std::mutex> lk(g_outMtx);
                if (g_outVoice.size() < 24) {
                    g_outVoice.push_back(vp);
                }
            }

            hdrs[i].dwFlags &= ~WHDR_DONE;
            hdrs[i].dwBytesRecorded = 0;
            g_mm.inAdd(hIn, &hdrs[i], sizeof(WAVEHDR));
        }
    }

    g_localSpeaking.store(false);
    g_mm.inStop(hIn);
    g_mm.inReset(hIn);
    for (int i = 0; i < kNumBufs; ++i) {
        if (hdrs[i].dwFlags & WHDR_PREPARED) {
            g_mm.inUnprep(hIn, &hdrs[i], sizeof(WAVEHDR));
        }
    }
    g_mm.inClose(hIn);
    CloseHandle(ev);
}

void playbackThreadEntry() {
    if (!g_mm.load()) return;

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = static_cast<DWORD>(kVoiceSampleRate);
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    constexpr int kNumBufs = 4;
    HWAVEOUT hOut = nullptr;
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    int16_t bufs[kNumBufs][kVoiceFrameSamples]{};
    WAVEHDR hdrs[kNumBufs]{};

    if (!ev || g_mm.outOpen(&hOut, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(ev), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        if (ev) CloseHandle(ev);
        return;
    }

    for (int i = 0; i < kNumBufs; ++i) {
        std::memset(&hdrs[i], 0, sizeof(WAVEHDR));
        hdrs[i].lpData = reinterpret_cast<LPSTR>(bufs[i]);
        hdrs[i].dwBufferLength = static_cast<DWORD>(kVoiceFrameSamples * sizeof(int16_t));
        g_mm.outPrep(hOut, &hdrs[i], sizeof(WAVEHDR));
        hdrs[i].dwFlags |= WHDR_DONE;
    }

    while (g_running.load()) {
        int freeSlot = -1;
        for (int i = 0; i < kNumBufs; ++i) {
            if (hdrs[i].dwFlags & WHDR_DONE) {
                freeSlot = i;
                break;
            }
        }
        if (freeSlot < 0) {
            WaitForSingleObject(ev, 25);
            continue;
        }

        int32_t mix[kVoiceFrameSamples]{};
        bool hasAny = false;
        ULONGLONG tNow = GetTickCount64();
        {
            std::lock_guard<std::mutex> lk(g_rxMtx);
            for (auto it = g_rxAudio.begin(); it != g_rxAudio.end();) {
                auto& q = it->second.samples;
                if (!q.empty()) {
                    hasAny = true;
                    size_t take = std::min(q.size(), kVoiceFrameSamples);
                    for (size_t s = 0; s < take; ++s) {
                        mix[s] += q[s];
                    }
                    q.erase(q.begin(), q.begin() + static_cast<ptrdiff_t>(take));
                }
                if (q.empty() && (tNow - it->second.lastActiveMs > 3000)) {
                    it = g_rxAudio.erase(it);
                } else {
                    ++it;
                }
            }
        }

        if (!hasAny) {
            Sleep(15);
            continue;
        }

        for (size_t s = 0; s < kVoiceFrameSamples; ++s) {
            bufs[freeSlot][s] = static_cast<int16_t>(std::clamp<int32_t>(mix[s], -32768, 32767));
        }
        hdrs[freeSlot].dwFlags &= ~WHDR_DONE;
        hdrs[freeSlot].dwBufferLength = static_cast<DWORD>(kVoiceFrameSamples * sizeof(int16_t));
        g_mm.outWrite(hOut, &hdrs[freeSlot], sizeof(WAVEHDR));
    }

    g_mm.outReset(hOut);
    for (int i = 0; i < kNumBufs; ++i) {
        if (hdrs[i].dwFlags & WHDR_PREPARED) {
            g_mm.outUnprep(hOut, &hdrs[i], sizeof(WAVEHDR));
        }
    }
    g_mm.outClose(hOut);
    CloseHandle(ev);
}

}  // namespace VoiceEngine

// ---------------------------------------------------------------------------
// Networking Thread ("VMP+" UDP client) + KVP Fallback Reader Thread
// ---------------------------------------------------------------------------
void networkThreadEntry() {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return;

    SOCKET sock = INVALID_SOCKET;
    sockaddr_storage serverAddr{};
    int serverAddrLen = 0;
    ULONGLONG lastResolveMs = 0;
    ULONGLONG lastStateMs = 0;

    auto ensureSocket = [&]() -> bool {
        if (sock != INVALID_SOCKET && serverAddrLen > 0) return true;
        ULONGLONG now = GetTickCount64();
        if (now - lastResolveMs < 2000) return false;
        lastResolveMs = now;

        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        hints.ai_protocol = IPPROTO_UDP;
        addrinfo* res = nullptr;
        if (getaddrinfo(g_serverHost.c_str(), g_serverPort.c_str(), &hints, &res) != 0 || !res) {
            return false;
        }

        sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        if (sock != INVALID_SOCKET) {
            u_long nb = 1;
            ioctlsocket(sock, FIONBIO, &nb);
            std::memcpy(&serverAddr, res->ai_addr, res->ai_addrlen);
            serverAddrLen = static_cast<int>(res->ai_addrlen);
        }
        freeaddrinfo(res);
        return sock != INVALID_SOCKET;
    };

    uint8_t rxBuf[2048]{};
    while (g_running.load()) {
        if (!ensureSocket()) {
            Sleep(250);
            continue;
        }

        ULONGLONG now = GetTickCount64();
        if (now - lastStateMs >= 100) {
            lastStateMs = now;
            VmpState st{};
            std::memcpy(st.h.magic, "VMP+", 4);
            st.h.ver = VMP_PROTO_VER;
            st.h.type = TYPE_STATE;
            st.clientId = g_clientId;
            st.x = g_localX.load();
            st.y = g_localY.load();
            st.z = g_localZ.load();
            st.inVeh = g_localInVeh.load() ? 1 : 0;
            st.speaking = g_localSpeaking.load() ? 1 : 0;
            std::snprintf(st.name, sizeof(st.name), "%s", g_playerName.c_str());
            sendto(sock, reinterpret_cast<const char*>(&st), sizeof(st), 0,
                   reinterpret_cast<const sockaddr*>(&serverAddr), serverAddrLen);
        }

        {
            std::vector<VmpChat> chats;
            std::vector<VmpVoice> voices;
            {
                std::lock_guard<std::mutex> lk(g_outMtx);
                chats.swap(g_outChats);
                voices.swap(g_outVoice);
            }
            for (const auto& c : chats) {
                sendto(sock, reinterpret_cast<const char*>(&c), sizeof(c), 0,
                       reinterpret_cast<const sockaddr*>(&serverAddr), serverAddrLen);
            }
            for (const auto& v : voices) {
                int len = static_cast<int>(sizeof(VmpHeader) + 4 + 4 + 2 + 32 + v.sampleCount);
                sendto(sock, reinterpret_cast<const char*>(&v), len, 0,
                       reinterpret_cast<const sockaddr*>(&serverAddr), serverAddrLen);
            }
        }

        for (int i = 0; i < 32; ++i) {
            sockaddr_storage from{};
            int fromLen = sizeof(from);
            int n = recvfrom(sock, reinterpret_cast<char*>(rxBuf), sizeof(rxBuf), 0,
                             reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n <= 0) break;
            if (n < static_cast<int>(sizeof(VmpHeader))) continue;
            if (std::memcmp(rxBuf, "VMP+", 4) != 0 || rxBuf[4] != VMP_PROTO_VER) continue;

            uint8_t typ = rxBuf[5];
            ULONGLONG rxNow = GetTickCount64();

            if (typ == TYPE_ROSTER && n >= static_cast<int>(sizeof(VmpHeader) + 1)) {
                uint8_t count = rxBuf[sizeof(VmpHeader)];
                if (count > kMaxRosterEntries) count = static_cast<uint8_t>(kMaxRosterEntries);
                int needed = static_cast<int>(sizeof(VmpHeader) + 1 + count * sizeof(VmpRosterEntry));
                if (n >= needed) {
                    const auto* entries = reinterpret_cast<const VmpRosterEntry*>(rxBuf + sizeof(VmpHeader) + 1);
                    std::lock_guard<std::mutex> lk(g_rosterMtx);
                    for (uint8_t k = 0; k < count; ++k) {
                        const auto& e = entries[k];
                        if (e.id == 0 || e.id == g_clientId) continue;
                        auto& r = g_vmpRoster[e.id];
                        bool isNew = (r.id == 0);
                        r.id = e.id;
                        r.fromVmp = true;
                        char nm[33]{};
                        std::memcpy(nm, e.name, 31);
                        r.name = nm[0] ? nm : ("Player " + std::to_string(e.id));
                        r.targetX = e.x;
                        r.targetY = e.y;
                        r.targetZ = e.z;
                        if (isNew) {
                            r.x = e.x;
                            r.y = e.y;
                            r.z = e.z;
                        }
                        r.inVeh = (e.inVeh != 0);
                        if (e.speaking) {
                            r.speaking = true;
                            r.speakUntilMs = rxNow + 450;
                        } else if (rxNow > r.speakUntilMs) {
                            r.speaking = false;
                        }
                        r.lastSeenMs = rxNow;
                    }
                    for (auto it = g_vmpRoster.begin(); it != g_vmpRoster.end();) {
                        if (rxNow - it->second.lastSeenMs > 5000) {
                            it = g_vmpRoster.erase(it);
                        } else {
                            ++it;
                        }
                    }
                }
            } else if (typ == TYPE_CHAT && n >= static_cast<int>(sizeof(VmpChat))) {
                const auto* c = reinterpret_cast<const VmpChat*>(rxBuf);
                char snd[33]{};
                char txt[161]{};
                std::memcpy(snd, c->sender, 31);
                std::memcpy(txt, c->text, 159);
                if (txt[0]) {
                    std::lock_guard<std::mutex> lk(g_chatMtx);
                    g_chatLines.push_back(ChatLine{snd[0] ? snd : "Player", txt, rxNow});
                    if (g_chatLines.size() > 24) {
                        g_chatLines.erase(g_chatLines.begin());
                    }
                    g_lastChatRxMs = rxNow;
                }
            } else if (typ == TYPE_VOICE && n >= static_cast<int>(sizeof(VmpHeader) + 4 + 4 + 2 + 32)) {
                const auto* vp = reinterpret_cast<const VmpVoice*>(rxBuf);
                if (vp->clientId != g_clientId) {
                    int payloadAvail = n - static_cast<int>(sizeof(VmpHeader) + 4 + 4 + 2 + 32);
                    uint16_t cnt = vp->sampleCount;
                    if (cnt > payloadAvail) cnt = static_cast<uint16_t>(std::max(0, payloadAvail));
                    if (cnt > 0) {
                        VoiceEngine::enqueueRemoteAudio(vp->clientId, vp->ulaw, cnt);
                        std::lock_guard<std::mutex> lk(g_rosterMtx);
                        auto it = g_vmpRoster.find(vp->clientId);
                        if (it != g_vmpRoster.end()) {
                            it->second.speaking = true;
                            it->second.speakUntilMs = rxNow + 450;
                        }
                    }
                }
            }
        }

        Sleep(15);
    }

    if (sock != INVALID_SOCKET && serverAddrLen > 0) {
        VmpLeave lv{};
        std::memcpy(lv.h.magic, "VMP+", 4);
        lv.h.ver = VMP_PROTO_VER;
        lv.h.type = TYPE_LEAVE;
        lv.clientId = g_clientId;
        sendto(sock, reinterpret_cast<const char*>(&lv), sizeof(lv), 0,
               reinterpret_cast<const sockaddr*>(&serverAddr), serverAddrLen);
        closesocket(sock);
    }
    WSACleanup();
}

void parseKvpFile() {
    FILE* f = std::fopen(g_kvpPath.c_str(), "rb");
    if (!f) return;
    std::string content;
    char tmp[1024]{};
    while (size_t r = std::fread(tmp, 1, sizeof(tmp), f)) {
        content.append(tmp, r);
        if (content.size() > 65536) break;
    }
    std::fclose(f);

    int parsedMyId = -1;
    size_t myPos = content.find("my_id");
    if (myPos != std::string::npos) {
        for (size_t i = myPos; i < std::min(content.size(), myPos + 40); ++i) {
            if (content[i] >= '0' && content[i] <= '9') {
                parsedMyId = std::atoi(&content[i]);
                break;
            }
        }
    }

    size_t bPos = content.find("VIMP_BEGIN|");
    size_t ePos = (bPos != std::string::npos) ? content.find("|VIMP_END", bPos) : std::string::npos;
    std::vector<RemotePlayerView> parsed;
    if (bPos != std::string::npos && ePos != std::string::npos) {
        std::string body = content.substr(bPos + 11, ePos - (bPos + 11));
        size_t start = 0;
        while (start < body.size()) {
            size_t semi = body.find(';', start);
            std::string row = (semi == std::string::npos) ? body.substr(start) : body.substr(start, semi - start);
            start = (semi == std::string::npos) ? body.size() : semi + 1;
            if (row.empty()) continue;

            std::vector<std::string> cols;
            size_t c0 = 0;
            while (c0 <= row.size()) {
                size_t comma = row.find(',', c0);
                if (comma == std::string::npos) {
                    cols.push_back(row.substr(c0));
                    break;
                }
                cols.push_back(row.substr(c0, comma - c0));
                c0 = comma + 1;
            }
            if (cols.size() >= 8) {
                RemotePlayerView p{};
                p.id = static_cast<uint32_t>(std::strtoul(cols[0].c_str(), nullptr, 10));
                p.fromVmp = false;
                p.name = cols[1];
                p.x = static_cast<float>(std::atof(cols[4].c_str()));
                p.y = static_cast<float>(std::atof(cols[5].c_str()));
                p.z = static_cast<float>(std::atof(cols[6].c_str()));
                p.targetX = p.x;
                p.targetY = p.y;
                p.targetZ = p.z;
                p.inVeh = (std::atoi(cols[7].c_str()) != 0);
                p.lastSeenMs = GetTickCount64();
                if (p.x != 0.0f || p.y != 0.0f || p.z != 0.0f) {
                    parsed.push_back(p);
                }
            }
        }
    }

    std::lock_guard<std::mutex> lk(g_rosterMtx);
    if (parsedMyId >= 0) g_kvpMyId = parsedMyId;
    g_kvpRoster.swap(parsed);
}

void kvpThreadEntry() {
    FILETIME lastFt{};
    while (g_running.load()) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExA(g_kvpPath.c_str(), GetFileExInfoStandard, &fad)) {
            if (fad.ftLastWriteTime.dwLowDateTime != lastFt.dwLowDateTime ||
                fad.ftLastWriteTime.dwHighDateTime != lastFt.dwHighDateTime) {
                lastFt = fad.ftLastWriteTime;
                parseKvpFile();
            }
        }
        Sleep(400);
    }
}

std::vector<RemotePlayerView> buildMergedRoster(bool advanceInterp) {
    std::vector<RemotePlayerView> out;
    ULONGLONG now = GetTickCount64();
    std::lock_guard<std::mutex> lk(g_rosterMtx);

    for (auto& kv : g_vmpRoster) {
        auto& r = kv.second;
        if (advanceInterp) {
            float dx = r.targetX - r.x;
            float dy = r.targetY - r.y;
            float dz = r.targetZ - r.z;
            if ((dx * dx + dy * dy + dz * dz) > 900.0f) {
                r.x = r.targetX;
                r.y = r.targetY;
                r.z = r.targetZ;
            } else {
                r.x += dx * 0.25f;
                r.y += dy * 0.25f;
                r.z += dz * 0.25f;
            }
        }
        if (r.speaking && now > r.speakUntilMs) {
            r.speaking = false;
        }
        out.push_back(r);
    }

    for (const auto& k : g_kvpRoster) {
        if (g_kvpMyId >= 0 && static_cast<int>(k.id) == g_kvpMyId) continue;
        bool already = false;
        for (const auto& v : out) {
            if (_stricmp(v.name.c_str(), k.name.c_str()) == 0) {
                already = true;
                break;
            }
        }
        if (!already) {
            out.push_back(k);
        }
    }

    std::sort(out.begin(), out.end(), [](const RemotePlayerView& a, const RemotePlayerView& b) {
        return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return out;
}

// ---------------------------------------------------------------------------
// HUD Rendering: Name Tags, Chat (T), Voice Indicator (Y), Teleport Menu (F4)
// ---------------------------------------------------------------------------
void drawNameTags(const std::vector<RemotePlayerView>& players, float mx, float my, float mz) {
    for (const auto& p : players) {
        float dx = p.x - mx;
        float dy = p.y - my;
        float dz = p.z - mz;
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > 180.0f) continue;

        Vector3 headPos{p.x, p.y, p.z + (p.inVeh ? 1.05f : 1.12f), 0.0f};
        float sx = 0.0f, sy = 0.0f;
        BOOL onScreen = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(
            headPos, reinterpret_cast<Any>(&sx), reinterpret_cast<Any>(&sy));
        if (!onScreen || sx < 0.02f || sx > 0.98f || sy < 0.02f || sy > 0.95f) continue;

        char label[64]{};
        if (p.speaking) {
            std::snprintf(label, sizeof(label), "[VOZ] %s (%.0fm)", p.name.c_str(), dist);
        } else {
            std::snprintf(label, sizeof(label), "%s (%.0fm)", p.name.c_str(), dist);
        }

        float textLen = static_cast<float>(std::strlen(label));
        float boxW = std::clamp(0.036f + textLen * 0.0062f, 0.065f, 0.220f);
        float boxH = 0.023f;
        float bx = sx - boxW * 0.5f;
        float by = sy - boxH * 0.5f;

        drawRect(bx, by, boxW, boxH, 0x090D18D4u);
        drawRect(bx, by, boxW, 0.0022f, p.speaking ? 0x22C55EFFu : 0x38BDF8FFu);
        drawText(label, sx, by + 0.0025f, 0.0145f, p.speaking ? 0x4ADE80FFu : 0xF8FAFCFFu, 1);
    }
}

void drawChatAndVoiceHud(const std::vector<RemotePlayerView>& players) {
    ULONGLONG now = GetTickCount64();
    bool typing = g_chatTyping.load();

    // Voice Indicator (Bottom-Left)
    bool localSpk = g_localSpeaking.load();
    std::string remoteSpk;
    for (const auto& p : players) {
        if (p.speaking) {
            if (!remoteSpk.empty()) remoteSpk += ", ";
            remoteSpk += p.name;
        }
    }

    float vx = 0.015f;
    float vy = 0.875f;
    if (localSpk) {
        drawRect(vx, vy, 0.145f, 0.024f, 0x0B1F14E6u);
        drawRect(vx, vy, 0.003f, 0.024f, 0x22C55EFFu);
        drawText("VOZ ATIVA [Y]", vx + 0.008f, vy + 0.003f, 0.0145f, 0x4ADE80FFu, 0);
    } else if (!remoteSpk.empty()) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "FALANDO: %s", remoteSpk.c_str());
        drawRect(vx, vy, 0.190f, 0.024f, 0x0B1526E6u);
        drawRect(vx, vy, 0.003f, 0.024f, 0x38BDF8FFu);
        drawText(buf, vx + 0.008f, vy + 0.003f, 0.0145f, 0x38BDF8FFu, 0);
    } else {
        drawRect(vx, vy, 0.175f, 0.021f, 0x090D18A8u);
        drawText("[T] Chat   [Y] Voz   [F4] TP", vx + 0.007f, vy + 0.002f, 0.0130f, 0xCBD5E1FFu, 0);
    }

    // Chat Messages + Input Box (Above bottom-left badge)
    std::vector<ChatLine> lines;
    std::string inputSnap;
    ULONGLONG lastRx = 0;
    {
        std::lock_guard<std::mutex> lk(g_chatMtx);
        lines = g_chatLines;
        inputSnap = g_chatInput;
        lastRx = g_lastChatRxMs;
    }

    bool showFeed = typing || (!lines.empty() && (now - lastRx) < 14000);
    if (showFeed) {
        size_t maxShow = 8;
        size_t startIdx = (lines.size() > maxShow) ? (lines.size() - maxShow) : 0;
        size_t visCount = lines.size() - startIdx;

        float cx = 0.015f;
        float rowH = 0.021f;
        float chatW = 0.340f;
        float baseBottomY = typing ? 0.835f : 0.865f;

        if (visCount > 0) {
            float boxH = static_cast<float>(visCount) * rowH + 0.008f;
            float topY = baseBottomY - boxH;
            drawRect(cx, topY, chatW, boxH, 0x080C17CCu);
            drawRect(cx, topY, 0.003f, boxH, 0xEC4899FFu);

            for (size_t i = 0; i < visCount; ++i) {
                const auto& l = lines[startIdx + i];
                char formatted[200]{};
                std::snprintf(formatted, sizeof(formatted), "%s: %s", l.sender.c_str(), l.text.c_str());
                drawText(formatted, cx + 0.008f, topY + 0.003f + static_cast<float>(i) * rowH,
                         0.0138f, 0xF1F5F9FFu, 0);
            }
        }

        if (typing) {
            float iy = 0.840f;
            drawRect(cx, iy, chatW, 0.028f, 0x0F172AF0u);
            drawRect(cx, iy, chatW, 0.002f, 0x38BDF8FFu);
            std::string prompt = "CHAT> " + inputSnap + "_";
            drawText(prompt.c_str(), cx + 0.008f, iy + 0.0045f, 0.0145f, 0xFFFFFFFFu, 0);
        }
    }
}

void drawTeleportMenu(const std::vector<RemotePlayerView>& players, float mx, float my, float mz) {
    if (!g_menuOpen.load()) return;

    int total = static_cast<int>(players.size());
    if (total > 0 && g_menuIdx >= total) g_menuIdx = total - 1;
    if (g_menuIdx < 0) g_menuIdx = 0;

    int visRows = std::max(1, std::min(total, 10));
    float mw = 0.310f;
    float rowH = 0.030f;
    float headerH = 0.038f;
    float footerH = 0.028f;
    float totalH = headerH + static_cast<float>(visRows) * rowH + footerH;
    float x = 0.5f - mw * 0.5f;
    float y = 0.24f;

    drawRect(x, y, mw, totalH, 0x090D18EBu);
    drawRect(x, y, mw, headerH, 0x161F36F2u);
    drawRect(x, y, mw, 0.003f, 0xEC4899FFu);
    drawText("TELEPORTE PARA JOGADOR [F4]", x + mw * 0.5f, y + 0.008f, 0.0165f, 0xF8FAFCFFu, 1);

    float ry = y + headerH + 0.004f;
    if (total == 0) {
        drawText("Nenhum outro jogador online no momento.", x + mw * 0.5f, ry + 0.004f,
                 0.0145f, 0x94A3B8FFu, 1);
    } else {
        for (int i = 0; i < visRows; ++i) {
            const auto& p = players[i];
            bool sel = (i == g_menuIdx);
            if (sel) {
                drawRect(x + 0.005f, ry, mw - 0.010f, rowH - 0.003f, 0xEC489955u);
                drawRect(x + 0.005f, ry, 0.003f, rowH - 0.003f, 0x38BDF8FFu);
            }

            float dx = p.x - mx;
            float dy = p.y - my;
            float dz = p.z - mz;
            float dist = std::sqrt(dx * dx + dy * dy + dz * dz);

            char leftTxt[64]{};
            std::snprintf(leftTxt, sizeof(leftTxt), "%s %s", sel ? ">" : " ", p.name.c_str());
            drawText(leftTxt, x + 0.014f, ry + 0.005f, 0.0148f, sel ? 0xFFFFFFFFu : 0xCBD5E1FFu, 0);

            char rightTxt[48]{};
            if (dist >= 1000.0f) {
                std::snprintf(rightTxt, sizeof(rightTxt), "%.1f km  [%s]", dist / 1000.0f, p.inVeh ? "CARRO" : "A PE");
            } else {
                std::snprintf(rightTxt, sizeof(rightTxt), "%.0f m  [%s]", dist, p.inVeh ? "CARRO" : "A PE");
            }
            drawText(rightTxt, x + mw - 0.012f, ry + 0.005f, 0.0138f, 0x38BDF8FFu, 2);
            ry += rowH;
        }
    }

    drawText("Setas: Escolher  |  Enter: Ir  |  F4/ESC: Fechar",
             x + mw * 0.5f, y + totalH - 0.022f, 0.0128f, 0x94A3B8FFu, 1);
}

// ---------------------------------------------------------------------------
// Keyboard Input Handler
// ---------------------------------------------------------------------------
void onKeyboard(DWORD key, WORD, BYTE scanCode, BOOL, BOOL, BOOL wasDownBefore, BOOL isUpNow) {
    if (isUpNow || !g_running.load()) return;

    if (g_chatTyping.load()) {
        if (key == VK_ESCAPE) {
            g_chatTyping.store(false);
            std::lock_guard<std::mutex> lk(g_chatMtx);
            g_chatInput.clear();
            return;
        }
        if (key == VK_RETURN) {
            g_chatTyping.store(false);
            g_chatSubmitReq.store(true);
            return;
        }
        if (key == VK_BACK) {
            std::lock_guard<std::mutex> lk(g_chatMtx);
            popLastUtf8Char(g_chatInput);
            return;
        }

        BYTE kbState[256]{};
        if (GetKeyboardState(kbState)) {
            if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) kbState[VK_SHIFT] |= 0x80;
            if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) kbState[VK_CONTROL] |= 0x80;
            if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) kbState[VK_MENU] |= 0x80;
            wchar_t wbuf[8]{};
            int count = ToUnicode(static_cast<UINT>(key), scanCode, kbState, wbuf, 8, 0);
            if (count > 0) {
                char u8[32]{};
                int bytes = WideCharToMultiByte(CP_UTF8, 0, wbuf, count, u8, sizeof(u8) - 1, nullptr, nullptr);
                if (bytes > 0) {
                    std::lock_guard<std::mutex> lk(g_chatMtx);
                    for (int i = 0; i < bytes; ++i) {
                        unsigned char ch = static_cast<unsigned char>(u8[i]);
                        if (ch >= 32 && g_chatInput.size() < 145) {
                            g_chatInput.push_back(static_cast<char>(ch));
                        }
                    }
                }
            }
        }
        return;
    }

    if (g_menuOpen.load()) {
        auto list = buildMergedRoster(false);
        int total = static_cast<int>(list.size());
        if (key == VK_F4 || key == VK_ESCAPE || key == VK_BACK) {
            g_menuOpen.store(false);
        } else if (key == VK_UP) {
            if (total > 0) g_menuIdx = (g_menuIdx - 1 + total) % total;
        } else if (key == VK_DOWN) {
            if (total > 0) g_menuIdx = (g_menuIdx + 1) % total;
        } else if (key == VK_RETURN || key == VK_RIGHT) {
            if (total > 0) {
                int idx = std::clamp(g_menuIdx, 0, total - 1);
                std::lock_guard<std::mutex> lk(g_rosterMtx);
                g_tpReq.x = list[idx].x;
                g_tpReq.y = list[idx].y;
                g_tpReq.z = list[idx].z;
                g_tpReq.name = list[idx].name;
                g_tpReq.pending = true;
            }
            g_menuOpen.store(false);
        }
        return;
    }

    if (wasDownBefore) return;

    if (key == VK_F4) {
        g_menuIdx = 0;
        g_menuOpen.store(true);
    } else if (key == 'T') {
        {
            std::lock_guard<std::mutex> lk(g_chatMtx);
            g_chatInput.clear();
        }
        g_chatTyping.store(true);
    }
}

// ---------------------------------------------------------------------------
// Main Script Fiber
// ---------------------------------------------------------------------------
void scriptMain() {
    showNotification("ViMP+ ativo: [T] Chat  |  [Y] Voz  |  [F4] Teleporte");

    while (g_running.load()) {
        Ped me = PLAYER::PLAYER_PED_ID();
        Vector3 myPos{};
        bool inVeh = false;
        if (me.valid()) {
            myPos = ENTITY::GET_ENTITY_COORDS(me, TRUE);
            g_localX.store(myPos.x);
            g_localY.store(myPos.y);
            g_localZ.store(myPos.z);
            inVeh = (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) != 0);
            g_localInVeh.store(inVeh);
        }

        if (g_chatTyping.load() || g_menuOpen.load()) {
            blockGameInput(VH_BLOCK_KEYBOARD);
        }

        if (g_chatSubmitReq.exchange(false)) {
            std::string msg;
            {
                std::lock_guard<std::mutex> lk(g_chatMtx);
                msg = trimCopy(g_chatInput);
                g_chatInput.clear();
            }
            if (!msg.empty()) {
                VmpChat cp{};
                std::memcpy(cp.h.magic, "VMP+", 4);
                cp.h.ver = VMP_PROTO_VER;
                cp.h.type = TYPE_CHAT;
                cp.clientId = g_clientId;
                std::snprintf(cp.sender, sizeof(cp.sender), "%s", g_playerName.c_str());
                std::snprintf(cp.text, sizeof(cp.text), "%s", msg.c_str());
                std::lock_guard<std::mutex> lk(g_outMtx);
                if (g_outChats.size() < 16) {
                    g_outChats.push_back(cp);
                }
            }
        }

        TeleportReq req{};
        {
            std::lock_guard<std::mutex> lk(g_rosterMtx);
            if (g_tpReq.pending) {
                req = g_tpReq;
                g_tpReq.pending = false;
            }
        }
        if (req.pending && me.valid()) {
            Entity ent = me;
            if (inVeh) {
                Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
                if (veh.valid()) ent = veh;
            }
            Vector3 dest{req.x + 2.5f, req.y + 2.5f, req.z + 1.2f, 0.0f};
            STREAMING::REQUEST_COLLISION_AT_COORD(dest);
            ENTITY::FREEZE_ENTITY_POSITION(ent, TRUE);
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(ent, dest, FALSE, FALSE, FALSE, -1.0f);
            WAIT(250);
            STREAMING::REQUEST_COLLISION_AT_COORD(dest);
            ENTITY::FREEZE_ENTITY_POSITION(ent, FALSE);
            char note[96]{};
            std::snprintf(note, sizeof(note), "Teleportado ate %s!", req.name.c_str());
            showNotification(note);
        }

        auto players = buildMergedRoster(true);
        drawNameTags(players, myPos.x, myPos.y, myPos.z);
        drawChatAndVoiceHud(players);
        drawTeleportMenu(players, myPos.x, myPos.y, myPos.z);

        WAIT(0);
    }
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = hMod;
        DisableThreadLibraryCalls(hMod);
        loadIniConfig(hMod);
        g_running.store(true);

        scriptRegister(hMod, scriptMain);
        keyboardHandlerRegister(onKeyboard);

        g_netThread = std::thread(networkThreadEntry);
        g_kvpThread = std::thread(kvpThreadEntry);
        g_capThread = std::thread(VoiceEngine::captureThreadEntry);
        g_playThread = std::thread(VoiceEngine::playbackThreadEntry);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running.store(false);
        if (g_capThread.joinable()) g_capThread.join();
        if (g_playThread.joinable()) g_playThread.join();
        if (g_netThread.joinable()) g_netThread.join();
        if (g_kvpThread.joinable()) g_kvpThread.join();
        keyboardHandlerUnregister(onKeyboard);
        scriptUnregister(hMod);
    }
    return TRUE;
}
