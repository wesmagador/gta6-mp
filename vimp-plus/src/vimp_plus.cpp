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

enum VoiceMode : int {
    VOICE_OFF = 0,
    VOICE_PTT = 1,
    VOICE_OPEN = 2,
    VOICE_COUNT = 3,
};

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
std::string g_plusIniPath;
std::string g_kvpPath;
std::string g_serverHost = "cloud.kaliw.com.br";
std::string g_serverPort = "7757";
std::string g_playerName = "Player";
uint32_t g_clientId = 0;

std::atomic<bool> g_running{false};
std::atomic<bool> g_menuOpen{false};    // F4 Teleport Menu
std::atomic<bool> g_f3MenuOpen{false};  // F3 Online & Config Menu
std::atomic<bool> g_chatTyping{false};
std::atomic<bool> g_chatSubmitReq{false};
std::atomic<bool> g_localSpeaking{false};
std::atomic<bool> g_localInVeh{false};
std::atomic<float> g_localX{0.0f};
std::atomic<float> g_localY{0.0f};
std::atomic<float> g_localZ{0.0f};

// Live & INI Settings (editable from F3 menu)
std::atomic<bool> g_onlineEnabled{true};
std::atomic<bool> g_showPlayersHud{true};
std::atomic<bool> g_showServerHud{true};
std::atomic<bool> g_showTags{true};
std::atomic<bool> g_showChat{true};
std::atomic<int> g_voiceMode{VOICE_PTT};
std::atomic<int> g_tagRange{150};
std::atomic<float> g_uiScale{1.0f};
std::atomic<bool> g_iniNotices{true};
std::atomic<int> g_iniMoveIdx{0};  // 0=lead, 1=task, 2=blend, 3=set
std::atomic<int> g_iniDelayMs{160};
std::atomic<int> g_iniTeleportM{15};
std::atomic<bool> g_iniFreeroam{true};
std::atomic<bool> g_iniFreeroamWanted{false};

constexpr const char* kMoveModes[] = {"lead", "task", "blend", "set"};
constexpr int kMoveModeCount = 4;
constexpr float kUiScales[] = {0.75f, 1.00f, 1.25f, 1.50f};
constexpr int kUiScaleCount = 4;
constexpr int kF3MenuItems = 14;

int g_f3MenuCursor = 0;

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

void savePlusConfig() {
    if (g_plusIniPath.empty()) return;
    WritePrivateProfileStringA("vimp_plus", "online_enabled", g_onlineEnabled.load() ? "1" : "0", g_plusIniPath.c_str());
    WritePrivateProfileStringA("vimp_plus", "show_players_hud", g_showPlayersHud.load() ? "1" : "0", g_plusIniPath.c_str());
    WritePrivateProfileStringA("vimp_plus", "show_server_hud", g_showServerHud.load() ? "1" : "0", g_plusIniPath.c_str());
    WritePrivateProfileStringA("vimp_plus", "show_tags", g_showTags.load() ? "1" : "0", g_plusIniPath.c_str());
    WritePrivateProfileStringA("vimp_plus", "show_chat", g_showChat.load() ? "1" : "0", g_plusIniPath.c_str());
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%d", g_voiceMode.load());
    WritePrivateProfileStringA("vimp_plus", "voice_mode", buf, g_plusIniPath.c_str());
}

void saveVimpIniSettings() {
    if (g_iniPath.empty()) return;
    char buf[32]{};

    std::snprintf(buf, sizeof(buf), "%d", g_tagRange.load());
    WritePrivateProfileStringA("vimp", "tag_range", buf, g_iniPath.c_str());

    std::snprintf(buf, sizeof(buf), "%.2f", g_uiScale.load());
    WritePrivateProfileStringA("vimp", "ui_scale", buf, g_iniPath.c_str());

    WritePrivateProfileStringA("vimp", "notices", g_iniNotices.load() ? "1" : "0", g_iniPath.c_str());
    WritePrivateProfileStringA("vimp", "move", kMoveModes[std::clamp(g_iniMoveIdx.load(), 0, kMoveModeCount - 1)], g_iniPath.c_str());

    std::snprintf(buf, sizeof(buf), "%d", g_iniDelayMs.load());
    WritePrivateProfileStringA("vimp", "delay_ms", buf, g_iniPath.c_str());

    std::snprintf(buf, sizeof(buf), "%d", g_iniTeleportM.load());
    WritePrivateProfileStringA("vimp", "teleport_m", buf, g_iniPath.c_str());

    WritePrivateProfileStringA("vimp", "freeroam", g_iniFreeroam.load() ? "1" : "0", g_iniPath.c_str());
    WritePrivateProfileStringA("vimp", "freeroam_wanted", g_iniFreeroamWanted.load() ? "1" : "0", g_iniPath.c_str());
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
    g_plusIniPath = g_baseDir + "ViMPPlus.ini";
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

    // Load vimp.ini editable options
    g_tagRange.store(std::clamp<int>(GetPrivateProfileIntA("vimp", "tag_range", 150, g_iniPath.c_str()), 50, 500));
    char scaleBuf[32]{};
    GetPrivateProfileStringA("vimp", "ui_scale", "1.0", scaleBuf, sizeof(scaleBuf), g_iniPath.c_str());
    float sc = static_cast<float>(std::atof(scaleBuf));
    if (sc < 0.5f || sc > 2.0f) sc = 1.0f;
    g_uiScale.store(std::clamp(sc, 0.75f, 1.50f));
    g_iniNotices.store(GetPrivateProfileIntA("vimp", "notices", 1, g_iniPath.c_str()) != 0);

    char moveBuf[32]{};
    GetPrivateProfileStringA("vimp", "move", "lead", moveBuf, sizeof(moveBuf), g_iniPath.c_str());
    int mIdx = 0;
    for (int i = 0; i < kMoveModeCount; ++i) {
        if (_stricmp(trimCopy(moveBuf).c_str(), kMoveModes[i]) == 0) {
            mIdx = i;
            break;
        }
    }
    g_iniMoveIdx.store(mIdx);
    g_iniDelayMs.store(std::clamp<int>(GetPrivateProfileIntA("vimp", "delay_ms", 160, g_iniPath.c_str()), 60, 260));
    g_iniTeleportM.store(std::clamp<int>(GetPrivateProfileIntA("vimp", "teleport_m", 15, g_iniPath.c_str()), 5, 30));
    g_iniFreeroam.store(GetPrivateProfileIntA("vimp", "freeroam", 1, g_iniPath.c_str()) != 0);
    g_iniFreeroamWanted.store(GetPrivateProfileIntA("vimp", "freeroam_wanted", 0, g_iniPath.c_str()) != 0);

    // Load ViMPPlus.ini
    if (GetFileAttributesA(g_plusIniPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        savePlusConfig();
    } else {
        g_onlineEnabled.store(GetPrivateProfileIntA("vimp_plus", "online_enabled", 1, g_plusIniPath.c_str()) != 0);
        g_showPlayersHud.store(GetPrivateProfileIntA("vimp_plus", "show_players_hud", 1, g_plusIniPath.c_str()) != 0);
        g_showServerHud.store(GetPrivateProfileIntA("vimp_plus", "show_server_hud", 1, g_plusIniPath.c_str()) != 0);
        g_showTags.store(GetPrivateProfileIntA("vimp_plus", "show_tags", 1, g_plusIniPath.c_str()) != 0);
        g_showChat.store(GetPrivateProfileIntA("vimp_plus", "show_chat", 1, g_plusIniPath.c_str()) != 0);
        g_voiceMode.store(std::clamp<int>(
            GetPrivateProfileIntA("vimp_plus", "voice_mode", VOICE_PTT, g_plusIniPath.c_str()), 0, VOICE_COUNT - 1));
    }

    g_clientId = (GetCurrentProcessId() * 2654435761u) ^ static_cast<uint32_t>(GetTickCount64());
    if (g_clientId == 0) g_clientId = 0x564D5031u;
}

// ---------------------------------------------------------------------------
// Runtime IAT Hook Manager for vimp.asi (Online toggle, HUD filters, F3 capture)
// ---------------------------------------------------------------------------
namespace VimpHooks {

using PfnDrawRect = void (*)(float, float, float, float, uint32_t);
using PfnDrawText = void (*)(const char*, float, float, float, uint32_t, int);
using PfnDrawImage = void (*)(int, float, float, float, float, float);
using PfnGetAsyncKeyState = SHORT(WINAPI*)(int);
using PfnSendTo = int(WSAAPI*)(SOCKET, const char*, int, int, const struct sockaddr*, int);
using PfnSend = int(WSAAPI*)(SOCKET, const char*, int, int);
using PfnRecvFrom = int(WSAAPI*)(SOCKET, char*, int, int, struct sockaddr*, int*);
using PfnRecv = int(WSAAPI*)(SOCKET, char*, int, int);

struct PatchedSlot {
    void** slot = nullptr;
    void* orig = nullptr;
};

std::mutex g_hookMtx;
bool g_installed = false;
std::vector<PatchedSlot> g_patched;

PfnDrawRect g_origDrawRect = nullptr;
PfnDrawText g_origDrawText = nullptr;
PfnDrawImage g_origDrawImage = nullptr;
PfnGetAsyncKeyState g_origGetAsyncKeyState = nullptr;
PfnSendTo g_origSendTo = nullptr;
PfnSend g_origSend = nullptr;
PfnRecvFrom g_origRecvFrom = nullptr;
PfnRecv g_origRecv = nullptr;

bool shouldSuppressVimpDraw(float x, float y) {
    if (!g_onlineEnabled.load(std::memory_order_relaxed)) return true;
    if (!g_showPlayersHud.load(std::memory_order_relaxed) && x >= 0.55f && y <= 0.55f) return true;
    if (!g_showServerHud.load(std::memory_order_relaxed) && x <= 0.55f && y >= 0.85f) return true;
    return false;
}

void hookDrawRect(float x, float y, float w, float h, uint32_t rgba) {
    if (shouldSuppressVimpDraw(x, y)) return;
    if (g_origDrawRect) g_origDrawRect(x, y, w, h, rgba);
}

void hookDrawText(const char* utf8, float x, float y, float size, uint32_t rgba, int align) {
    if (shouldSuppressVimpDraw(x, y)) return;
    if (g_origDrawText) g_origDrawText(utf8, x, y, size, rgba, align);
}

void hookDrawImage(int tex, float x, float y, float w, float h, float opacity) {
    if (shouldSuppressVimpDraw(x, y)) return;
    if (g_origDrawImage) g_origDrawImage(tex, x, y, w, h, opacity);
}

SHORT WINAPI hookGetAsyncKeyState(int vKey) {
    if (vKey == VK_F3) return 0;
    if (g_f3MenuOpen.load(std::memory_order_relaxed) ||
        g_menuOpen.load(std::memory_order_relaxed) ||
        g_chatTyping.load(std::memory_order_relaxed)) {
        return 0;
    }
    return g_origGetAsyncKeyState ? g_origGetAsyncKeyState(vKey) : 0;
}

int WSAAPI hookSendTo(SOCKET s, const char* buf, int len, int flags, const struct sockaddr* to, int tolen) {
    if (!g_onlineEnabled.load(std::memory_order_relaxed)) return len;
    return g_origSendTo ? g_origSendTo(s, buf, len, flags, to, tolen) : SOCKET_ERROR;
}

int WSAAPI hookSend(SOCKET s, const char* buf, int len, int flags) {
    if (!g_onlineEnabled.load(std::memory_order_relaxed)) return len;
    return g_origSend ? g_origSend(s, buf, len, flags) : SOCKET_ERROR;
}

int WSAAPI hookRecvFrom(SOCKET s, char* buf, int len, int flags, struct sockaddr* from, int* fromlen) {
    if (!g_onlineEnabled.load(std::memory_order_relaxed)) {
        WSASetLastError(WSAEWOULDBLOCK);
        return SOCKET_ERROR;
    }
    return g_origRecvFrom ? g_origRecvFrom(s, buf, len, flags, from, fromlen) : SOCKET_ERROR;
}

int WSAAPI hookRecv(SOCKET s, char* buf, int len, int flags) {
    if (!g_onlineEnabled.load(std::memory_order_relaxed)) {
        WSASetLastError(WSAEWOULDBLOCK);
        return SOCKET_ERROR;
    }
    return g_origRecv ? g_origRecv(s, buf, len, flags) : SOCKET_ERROR;
}

bool patchSlot(void** slot, void* newFn, void** outOrig) {
    if (!slot || !newFn) return false;
    void* cur = *slot;
    if (cur == newFn) return false;
    DWORD oldProt = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) return false;
    if (outOrig && !*outOrig) *outOrig = cur;
    *slot = newFn;
    DWORD tmp = 0;
    VirtualProtect(slot, sizeof(void*), oldProt, &tmp);
    g_patched.push_back(PatchedSlot{slot, cur});
    return true;
}

void ensureInstalled() {
    if (g_installed) return;
    HMODULE vimpMod = GetModuleHandleA("vimp.asi");
    if (!vimpMod) return;

    std::lock_guard<std::mutex> lk(g_hookMtx);
    if (g_installed) return;

    auto* base = reinterpret_cast<uint8_t*>(vimpMod);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0 || dir.Size == 0) return;

    HMODULE vhMod = GetModuleHandleA("ViceHook.dll");
    HMODULE u32Mod = GetModuleHandleA("USER32.dll");
    HMODULE wsMod = GetModuleHandleA("WS2_32.dll");

    void* addrDrawRect = vhMod ? reinterpret_cast<void*>(GetProcAddress(vhMod, "drawRect")) : nullptr;
    void* addrDrawText = vhMod ? reinterpret_cast<void*>(GetProcAddress(vhMod, "drawText")) : nullptr;
    void* addrDrawImg = vhMod ? reinterpret_cast<void*>(GetProcAddress(vhMod, "drawImage")) : nullptr;
    void* addrKey = u32Mod ? reinterpret_cast<void*>(GetProcAddress(u32Mod, "GetAsyncKeyState")) : nullptr;
    void* addrSendTo = wsMod ? reinterpret_cast<void*>(GetProcAddress(wsMod, "sendto")) : nullptr;
    void* addrSend = wsMod ? reinterpret_cast<void*>(GetProcAddress(wsMod, "send")) : nullptr;
    void* addrRecvFrom = wsMod ? reinterpret_cast<void*>(GetProcAddress(wsMod, "recvfrom")) : nullptr;
    void* addrRecv = wsMod ? reinterpret_cast<void*>(GetProcAddress(wsMod, "recv")) : nullptr;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name != 0; ++desc) {
        if (desc->FirstThunk == 0) continue;
        auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->FirstThunk);
        for (; thunk->u1.Function != 0; ++thunk) {
            void* fn = reinterpret_cast<void*>(thunk->u1.Function);
            auto** slot = reinterpret_cast<void**>(&thunk->u1.Function);

            if (addrDrawRect && fn == addrDrawRect) {
                patchSlot(slot, reinterpret_cast<void*>(&hookDrawRect), reinterpret_cast<void**>(&g_origDrawRect));
            } else if (addrDrawText && fn == addrDrawText) {
                patchSlot(slot, reinterpret_cast<void*>(&hookDrawText), reinterpret_cast<void**>(&g_origDrawText));
            } else if (addrDrawImg && fn == addrDrawImg) {
                patchSlot(slot, reinterpret_cast<void*>(&hookDrawImage), reinterpret_cast<void**>(&g_origDrawImage));
            } else if (addrKey && fn == addrKey) {
                patchSlot(slot, reinterpret_cast<void*>(&hookGetAsyncKeyState), reinterpret_cast<void**>(&g_origGetAsyncKeyState));
            } else if (addrSendTo && fn == addrSendTo) {
                patchSlot(slot, reinterpret_cast<void*>(&hookSendTo), reinterpret_cast<void**>(&g_origSendTo));
            } else if (addrSend && fn == addrSend) {
                patchSlot(slot, reinterpret_cast<void*>(&hookSend), reinterpret_cast<void**>(&g_origSend));
            } else if (addrRecvFrom && fn == addrRecvFrom) {
                patchSlot(slot, reinterpret_cast<void*>(&hookRecvFrom), reinterpret_cast<void**>(&g_origRecvFrom));
            } else if (addrRecv && fn == addrRecv) {
                patchSlot(slot, reinterpret_cast<void*>(&hookRecv), reinterpret_cast<void**>(&g_origRecv));
            }
        }
    }

    g_installed = true;
}

void restore() {
    std::lock_guard<std::mutex> lk(g_hookMtx);
    if (!GetModuleHandleA("vimp.asi")) {
        g_patched.clear();
        g_installed = false;
        return;
    }
    for (const auto& ps : g_patched) {
        DWORD oldProt = 0;
        if (VirtualProtect(ps.slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            *ps.slot = ps.orig;
            DWORD tmp = 0;
            VirtualProtect(ps.slot, sizeof(void*), oldProt, &tmp);
        }
    }
    g_patched.clear();
    g_installed = false;
}

}  // namespace VimpHooks

// ---------------------------------------------------------------------------
// Dynamic Voice Engine (winmm.dll + G.711 u-law 8kHz mono, PTT 'Y' / Open Mic)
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
    if (!ulawData || count == 0 || !g_onlineEnabled.load() || g_voiceMode.load() == VOICE_OFF) return;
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

    ULONGLONG hangoverUntilMs = 0;

    while (g_running.load()) {
        WaitForSingleObject(ev, 60);
        if (!g_running.load()) break;

        int vmode = g_voiceMode.load();
        bool online = g_onlineEnabled.load();

        for (int i = 0; i < kNumBufs; ++i) {
            if ((hdrs[i].dwFlags & WHDR_DONE) == 0) continue;

            uint32_t sc = static_cast<uint32_t>(hdrs[i].dwBytesRecorded / sizeof(int16_t));
            if (sc > kVoiceFrameSamples) sc = static_cast<uint32_t>(kVoiceFrameSamples);

            bool active = false;
            ULONGLONG tNow = GetTickCount64();
            if (online && sc > 0 && vmode == VOICE_PTT) {
                active = gameHasFocus() && !g_chatTyping.load() && !g_menuOpen.load() && !g_f3MenuOpen.load() &&
                         ((GetAsyncKeyState('Y') & 0x8000) != 0);
            } else if (online && sc > 0 && vmode == VOICE_OPEN) {
                double sumSq = 0.0;
                for (uint32_t s = 0; s < sc; ++s) {
                    double v = static_cast<double>(bufs[i][s]);
                    sumSq += v * v;
                }
                double rms = std::sqrt(sumSq / static_cast<double>(sc));
                if (rms >= 420.0) {
                    hangoverUntilMs = tNow + 320;
                    active = true;
                } else if (tNow < hangoverUntilMs) {
                    active = true;
                }
            }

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
        if (!g_onlineEnabled.load() || g_voiceMode.load() == VOICE_OFF) {
            {
                std::lock_guard<std::mutex> lk(g_rxMtx);
                g_rxAudio.clear();
            }
            Sleep(50);
            continue;
        }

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
    bool wasOnline = g_onlineEnabled.load();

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

    auto sendLeavePacket = [&]() {
        if (sock != INVALID_SOCKET && serverAddrLen > 0) {
            VmpLeave lv{};
            std::memcpy(lv.h.magic, "VMP+", 4);
            lv.h.ver = VMP_PROTO_VER;
            lv.h.type = TYPE_LEAVE;
            lv.clientId = g_clientId;
            sendto(sock, reinterpret_cast<const char*>(&lv), sizeof(lv), 0,
                   reinterpret_cast<const sockaddr*>(&serverAddr), serverAddrLen);
        }
    };

    uint8_t rxBuf[2048]{};
    while (g_running.load()) {
        bool online = g_onlineEnabled.load();
        if (!online) {
            if (wasOnline) {
                wasOnline = false;
                sendLeavePacket();
                {
                    std::lock_guard<std::mutex> lk(g_rosterMtx);
                    g_vmpRoster.clear();
                }
                {
                    std::lock_guard<std::mutex> lk(g_outMtx);
                    g_outChats.clear();
                    g_outVoice.clear();
                }
            }
            if (sock != INVALID_SOCKET) {
                int n = 0;
                while (recvfrom(sock, reinterpret_cast<char*>(rxBuf), sizeof(rxBuf), 0, nullptr, nullptr) > 0 && n++ < 16) {}
            }
            Sleep(100);
            continue;
        }
        wasOnline = true;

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

    sendLeavePacket();
    if (sock != INVALID_SOCKET) closesocket(sock);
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
        if (!g_onlineEnabled.load()) {
            Sleep(400);
            continue;
        }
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
    if (!g_onlineEnabled.load()) return out;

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
// F3 Menu Adjustment Helper
// ---------------------------------------------------------------------------
void adjustF3MenuItem(int item, int dir) {
    switch (item) {
        case 0: {
            bool next = !g_onlineEnabled.load();
            g_onlineEnabled.store(next);
            if (!next) {
                g_menuOpen.store(false);
                g_chatTyping.store(false);
            }
            savePlusConfig();
            showNotification(next ? "Online VI:MP ATIVADO (reconectando...)" : "Online VI:MP DESATIVADO (modo offline)");
            break;
        }
        case 1:
            g_showPlayersHud.store(!g_showPlayersHud.load());
            savePlusConfig();
            break;
        case 2:
            g_showServerHud.store(!g_showServerHud.load());
            savePlusConfig();
            break;
        case 3:
            g_showTags.store(!g_showTags.load());
            savePlusConfig();
            break;
        case 4:
            g_tagRange.store(std::clamp(g_tagRange.load() + dir * 25, 50, 500));
            saveVimpIniSettings();
            break;
        case 5:
            g_showChat.store(!g_showChat.load());
            if (!g_showChat.load()) g_chatTyping.store(false);
            savePlusConfig();
            break;
        case 6: {
            int cur = g_voiceMode.load();
            int next = (cur + dir + VOICE_COUNT) % VOICE_COUNT;
            g_voiceMode.store(next);
            savePlusConfig();
            break;
        }
        case 7: {
            float cur = g_uiScale.load();
            int idx = 1;
            float best = 999.0f;
            for (int i = 0; i < kUiScaleCount; ++i) {
                float d = std::fabs(kUiScales[i] - cur);
                if (d < best) {
                    best = d;
                    idx = i;
                }
            }
            int nextIdx = (idx + dir + kUiScaleCount) % kUiScaleCount;
            g_uiScale.store(kUiScales[nextIdx]);
            saveVimpIniSettings();
            break;
        }
        case 8:
            g_iniNotices.store(!g_iniNotices.load());
            saveVimpIniSettings();
            break;
        case 9:
            g_iniMoveIdx.store((g_iniMoveIdx.load() + dir + kMoveModeCount) % kMoveModeCount);
            saveVimpIniSettings();
            break;
        case 10:
            g_iniDelayMs.store(std::clamp(g_iniDelayMs.load() + dir * 20, 60, 260));
            saveVimpIniSettings();
            break;
        case 11:
            g_iniTeleportM.store(std::clamp(g_iniTeleportM.load() + dir * 2, 5, 30));
            saveVimpIniSettings();
            break;
        case 12:
            g_iniFreeroam.store(!g_iniFreeroam.load());
            saveVimpIniSettings();
            break;
        case 13:
            g_iniFreeroamWanted.store(!g_iniFreeroamWanted.load());
            saveVimpIniSettings();
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// HUD Rendering: Name Tags, Chat (T), Voice Indicator (Y), Menus (F3 & F4)
// ---------------------------------------------------------------------------
void drawNameTags(const std::vector<RemotePlayerView>& players, float mx, float my, float mz) {
    if (!g_onlineEnabled.load() || !g_showTags.load()) return;

    float maxDist = static_cast<float>(g_tagRange.load());
    float sc = g_uiScale.load();

    for (const auto& p : players) {
        float dx = p.x - mx;
        float dy = p.y - my;
        float dz = p.z - mz;
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > maxDist) continue;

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
        float boxW = std::clamp((0.036f + textLen * 0.0062f) * sc, 0.065f, 0.280f);
        float boxH = 0.023f * sc;
        float bx = sx - boxW * 0.5f;
        float by = sy - boxH * 0.5f;

        drawRect(bx, by, boxW, boxH, 0x090D18D4u);
        drawRect(bx, by, boxW, 0.0022f, p.speaking ? 0x22C55EFFu : 0x38BDF8FFu);
        drawText(label, sx, by + 0.0025f * sc, 0.0145f * sc, p.speaking ? 0x4ADE80FFu : 0xF8FAFCFFu, 1);
    }
}

void drawChatAndVoiceHud(const std::vector<RemotePlayerView>& players) {
    if (!g_onlineEnabled.load()) return;

    ULONGLONG now = GetTickCount64();
    bool typing = g_chatTyping.load();
    bool serverHud = g_showServerHud.load();
    float sc = g_uiScale.load();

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
    float vy = serverHud ? 0.875f : 0.925f;
    if (localSpk) {
        const char* micTag = (g_voiceMode.load() == VOICE_OPEN) ? "VOZ ATIVA [MIC]" : "VOZ ATIVA [Y]";
        drawRect(vx, vy, 0.145f * sc, 0.024f * sc, 0x0B1F14E6u);
        drawRect(vx, vy, 0.003f, 0.024f * sc, 0x22C55EFFu);
        drawText(micTag, vx + 0.008f, vy + 0.003f * sc, 0.0145f * sc, 0x4ADE80FFu, 0);
    } else if (!remoteSpk.empty()) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "FALANDO: %s", remoteSpk.c_str());
        drawRect(vx, vy, 0.190f * sc, 0.024f * sc, 0x0B1526E6u);
        drawRect(vx, vy, 0.003f, 0.024f * sc, 0x38BDF8FFu);
        drawText(buf, vx + 0.008f, vy + 0.003f * sc, 0.0145f * sc, 0x38BDF8FFu, 0);
    } else if (serverHud) {
        const char* hint = (g_voiceMode.load() == VOICE_OPEN)
                               ? "[F3] Menu  [F4] TP  [T] Chat  [MIC]"
                               : "[F3] Menu  [F4] TP  [T] Chat  [Y] Voz";
        drawRect(vx, vy, 0.215f * sc, 0.021f * sc, 0x090D18A8u);
        drawText(hint, vx + 0.007f, vy + 0.002f * sc, 0.0130f * sc, 0xCBD5E1FFu, 0);
    }

    if (!g_showChat.load() && !typing) return;

    // Chat Messages + Input Box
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
        float rowH = 0.021f * sc;
        float chatW = 0.340f * sc;
        float baseBottomY = (serverHud ? 0.865f : 0.915f) - (typing ? 0.032f : 0.0f);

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
                         0.0138f * sc, 0xF1F5F9FFu, 0);
            }
        }

        if (typing) {
            float iy = baseBottomY + 0.005f;
            drawRect(cx, iy, chatW, 0.028f * sc, 0x0F172AF0u);
            drawRect(cx, iy, chatW, 0.002f, 0x38BDF8FFu);
            std::string prompt = "CHAT> " + inputSnap + "_";
            drawText(prompt.c_str(), cx + 0.008f, iy + 0.0045f * sc, 0.0145f * sc, 0xFFFFFFFFu, 0);
        }
    }
}

void drawTeleportMenu(const std::vector<RemotePlayerView>& players, float mx, float my, float mz) {
    if (!g_menuOpen.load() || !g_onlineEnabled.load()) return;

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

void drawF3ConfigMenu() {
    if (!g_f3MenuOpen.load()) return;

    float mw = 0.340f;
    float rowH = 0.027f;
    float headerH = 0.040f;
    float footerH = 0.030f;
    float totalH = headerH + static_cast<float>(kF3MenuItems) * rowH + footerH;
    float x = 0.5f - mw * 0.5f;
    float y = 0.16f;

    drawRect(x, y, mw, totalH, 0x090D18EDu);
    drawRect(x, y, mw, headerH, 0x161F36F5u);
    drawRect(x, y, mw, 0.003f, 0x38BDF8FFu);
    drawText("MENU ONLINE VI:MP [F3]", x + mw * 0.5f, y + 0.009f, 0.0170f, 0xF8FAFCFFu, 1);

    float ry = y + headerH + 0.004f;
    for (int i = 0; i < kF3MenuItems; ++i) {
        bool sel = (i == g_f3MenuCursor);
        if (sel) {
            drawRect(x + 0.005f, ry, mw - 0.010f, rowH - 0.002f, 0x38BDF844u);
            drawRect(x + 0.005f, ry, 0.003f, rowH - 0.002f, 0xEC4899FFu);
        }

        const char* left = "";
        char right[48]{};
        uint32_t rightCol = 0x38BDF8FFu;

        switch (i) {
            case 0:
                left = "Modo Online";
                std::snprintf(right, sizeof(right), "%s", g_onlineEnabled.load() ? "ATIVO" : "DESATIVADO");
                rightCol = g_onlineEnabled.load() ? 0x4ADE80FFu : 0xF87171FFu;
                break;
            case 1:
                left = "HUD Players (Topo Dir.)";
                std::snprintf(right, sizeof(right), "%s", g_showPlayersHud.load() ? "MOSTRAR" : "OCULTAR");
                rightCol = g_showPlayersHud.load() ? 0x4ADE80FFu : 0xFBBF24FFu;
                break;
            case 2:
                left = "HUD Servidor (Baixo Esq.)";
                std::snprintf(right, sizeof(right), "%s", g_showServerHud.load() ? "MOSTRAR" : "OCULTAR");
                rightCol = g_showServerHud.load() ? 0x4ADE80FFu : 0xFBBF24FFu;
                break;
            case 3:
                left = "Nomes na Cabeca (Tags)";
                std::snprintf(right, sizeof(right), "%s", g_showTags.load() ? "MOSTRAR" : "OCULTAR");
                rightCol = g_showTags.load() ? 0x4ADE80FFu : 0xFBBF24FFu;
                break;
            case 4:
                left = "Alcance das Tags";
                std::snprintf(right, sizeof(right), "%d m", g_tagRange.load());
                break;
            case 5:
                left = "Chat de Texto [T]";
                std::snprintf(right, sizeof(right), "%s", g_showChat.load() ? "ATIVO" : "OCULTO");
                rightCol = g_showChat.load() ? 0x4ADE80FFu : 0xFBBF24FFu;
                break;
            case 6: {
                left = "Chat de Voz";
                int vm = g_voiceMode.load();
                if (vm == VOICE_PTT) {
                    std::snprintf(right, sizeof(right), "PTT [Y]");
                    rightCol = 0x4ADE80FFu;
                } else if (vm == VOICE_OPEN) {
                    std::snprintf(right, sizeof(right), "MIC ABERTO");
                    rightCol = 0x38BDF8FFu;
                } else {
                    std::snprintf(right, sizeof(right), "DESLIGADO");
                    rightCol = 0xF87171FFu;
                }
                break;
            }
            case 7:
                left = "Escala UI ViMP+";
                std::snprintf(right, sizeof(right), "%.2fx", g_uiScale.load());
                break;
            case 8:
                left = "Avisos / Notices (INI)";
                std::snprintf(right, sizeof(right), "%s", g_iniNotices.load() ? "SIM" : "NAO");
                rightCol = 0xCBD5E1FFu;
                break;
            case 9:
                left = "Movimento (INI)";
                std::snprintf(right, sizeof(right), "%s", kMoveModes[std::clamp(g_iniMoveIdx.load(), 0, kMoveModeCount - 1)]);
                rightCol = 0xCBD5E1FFu;
                break;
            case 10:
                left = "Atraso Interp. (INI)";
                std::snprintf(right, sizeof(right), "%d ms", g_iniDelayMs.load());
                rightCol = 0xCBD5E1FFu;
                break;
            case 11:
                left = "Dist. Teleporte (INI)";
                std::snprintf(right, sizeof(right), "%d m", g_iniTeleportM.load());
                rightCol = 0xCBD5E1FFu;
                break;
            case 12:
                left = "Freeroam / Spawn (INI)";
                std::snprintf(right, sizeof(right), "%s", g_iniFreeroam.load() ? "LIGADO" : "DESLIGADO");
                rightCol = 0xCBD5E1FFu;
                break;
            case 13:
                left = "Policia Freeroam (INI)";
                std::snprintf(right, sizeof(right), "%s", g_iniFreeroamWanted.load() ? "LIGADA" : "DESLIGADA");
                rightCol = 0xCBD5E1FFu;
                break;
        }

        char leftTxt[64]{};
        std::snprintf(leftTxt, sizeof(leftTxt), "%s %s", sel ? ">" : " ", left);
        drawText(leftTxt, x + 0.012f, ry + 0.004f, 0.0142f, sel ? 0xFFFFFFFFu : 0xE2E8F0FFu, 0);
        drawText(right, x + mw - 0.012f, ry + 0.004f, 0.0140f, rightCol, 2);
        ry += rowH;
    }

    drawText("Setas: Ajustar  |  F3/ESC: Fechar  |  (INI) aplica ao reconectar",
             x + mw * 0.5f, y + totalH - 0.023f, 0.0122f, 0x94A3B8FFu, 1);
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

    if (g_f3MenuOpen.load()) {
        if (key == VK_F3 || key == VK_ESCAPE || key == VK_BACK) {
            g_f3MenuOpen.store(false);
        } else if (key == VK_UP) {
            g_f3MenuCursor = (g_f3MenuCursor - 1 + kF3MenuItems) % kF3MenuItems;
        } else if (key == VK_DOWN) {
            g_f3MenuCursor = (g_f3MenuCursor + 1) % kF3MenuItems;
        } else if (key == VK_LEFT) {
            adjustF3MenuItem(g_f3MenuCursor, -1);
        } else if (key == VK_RIGHT || key == VK_RETURN) {
            adjustF3MenuItem(g_f3MenuCursor, 1);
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

    if (key == VK_F3) {
        g_menuOpen.store(false);
        g_f3MenuOpen.store(true);
    } else if (key == VK_F4) {
        if (g_onlineEnabled.load()) {
            g_menuIdx = 0;
            g_menuOpen.store(true);
        } else {
            showNotification("Modo Online desativado (ative no menu F3)");
        }
    } else if (key == 'T') {
        if (!g_onlineEnabled.load()) return;
        if (!g_showChat.load()) {
            showNotification("Chat oculto (ative no menu F3)");
            return;
        }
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
    showNotification("ViMP+ ativo: [F3] Menu  |  [F4] TP  |  [T] Chat  |  [Y] Voz");

    while (g_running.load()) {
        VimpHooks::ensureInstalled();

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

        if (g_chatTyping.load() || g_menuOpen.load() || g_f3MenuOpen.load()) {
            blockGameInput(VH_BLOCK_KEYBOARD);
        }

        if (g_chatSubmitReq.exchange(false) && g_onlineEnabled.load()) {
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
        if (req.pending && g_onlineEnabled.load() && me.valid()) {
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
        drawF3ConfigMenu();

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
        VimpHooks::restore();
        if (g_capThread.joinable()) g_capThread.join();
        if (g_playThread.joinable()) g_playThread.join();
        if (g_netThread.joinable()) g_netThread.join();
        if (g_kvpThread.joinable()) g_kvpThread.join();
        keyboardHandlerUnregister(onKeyboard);
        scriptUnregister(hMod);
    }
    return TRUE;
}
