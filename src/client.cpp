#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <xinput.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../sdk/inc/natives.h"
#include "protocol.h"

#pragma comment(lib, "ws2_32.lib")

namespace {

constexpr uint64_t kSpawnCooldownMs = 3000;
constexpr uint64_t kSendIntervalMs = 40;     // ~25 Hz
constexpr uint64_t kPingIntervalMs = 2000;   // 2 s
constexpr uint64_t kHelloRetryMs = 1500;     // 1.5 s
constexpr float kSnapDistance = 8.0f;
constexpr float kMaxSpawnDistance = 300.0f;
constexpr float kDegToRad = 0.0174532925f;

// ---------------------------------------------------------------------------
// Dynamic XInput Loader (zero extra link dependency)
// ---------------------------------------------------------------------------
using PfnXInputGetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

bool readPad(DWORD slot, XINPUT_STATE* out) {
    static HMODULE xmod = nullptr;
    static PfnXInputGetState fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        xmod = GetModuleHandleA("xinput1_4.dll");
        if (!xmod) xmod = LoadLibraryA("xinput1_4.dll");
        if (!xmod) xmod = LoadLibraryA("xinput9_1_0.dll");
        if (xmod) fn = reinterpret_cast<PfnXInputGetState>(GetProcAddress(xmod, "XInputGetState"));
    }
    if (!fn || !out) return false;
    std::memset(out, 0, sizeof(*out));
    return fn(slot, out) == ERROR_SUCCESS;
}

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------
struct Config {
    std::string serverIp = "127.0.0.1";
    uint16_t port = dmp::kDefaultPort;
    std::string playerName = "Wesley";
    bool autoConnect = false;
    bool syncClock = true;
    bool showHud = true;
    bool showNametags = true;
    int voiceMode = 1;      // 0 = Off, 1 = PTT, 2 = Open Mic
    int voicePttKey = 'V';  // Default 'V'
    int voiceVolume = 100;  // 25..100
};

std::string getIniPath() {
    HMODULE mod = GetModuleHandleA("ViceHook.dll");
    char path[MAX_PATH]{};
    if (mod && GetModuleFileNameA(mod, path, MAX_PATH) > 0) {
        std::string s(path);
        size_t slash = s.find_last_of("\\/");
        if (slash != std::string::npos) {
            return s.substr(0, slash + 1) + "ViceMP.ini";
        }
    }
    return "ViceMP.ini";
}

void ensureIniExists(const std::string& path) {
    DWORD attrs = GetFileAttributesA(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) return;

    FILE* f = std::fopen(path.c_str(), "w");
    if (f) {
        std::fprintf(f,
                     "[ViceMP]\n"
                     "; IP do servidor (127.0.0.1 para teste local, ou IP do Radmin/Tailscale/ZeroTier do amigo)\n"
                     "ServerIP=127.0.0.1\n"
                     "Port=7777\n"
                     "PlayerName=Wesley\n"
                     "AutoConnect=0\n"
                     "SyncClock=1\n"
                     "ShowHUD=1\n"
                     "ShowNametags=1\n"
                     "VoiceMode=1\n"
                     "VoicePTTKey=86\n"
                     "VoiceVolume=100\n");
        std::fclose(f);
    }
}

void saveVoiceConfig(int mode, int pttKey, int volume) {
    std::string path = getIniPath();
    ensureIniExists(path);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%d", mode);
    WritePrivateProfileStringA("ViceMP", "VoiceMode", buf, path.c_str());
    std::snprintf(buf, sizeof(buf), "%d", pttKey);
    WritePrivateProfileStringA("ViceMP", "VoicePTTKey", buf, path.c_str());
    std::snprintf(buf, sizeof(buf), "%d", volume);
    WritePrivateProfileStringA("ViceMP", "VoiceVolume", buf, path.c_str());
}

Config loadConfig() {
    std::string path = getIniPath();
    ensureIniExists(path);

    Config cfg{};
    char ipBuf[128]{};
    GetPrivateProfileStringA("ViceMP", "ServerIP", "127.0.0.1", ipBuf, sizeof(ipBuf), path.c_str());
    cfg.serverIp = ipBuf[0] ? ipBuf : "127.0.0.1";

    int p = GetPrivateProfileIntA("ViceMP", "Port", dmp::kDefaultPort, path.c_str());
    if (p > 0 && p <= 65535) cfg.port = static_cast<uint16_t>(p);

    char nameBuf[64]{};
    GetPrivateProfileStringA("ViceMP", "PlayerName", "Wesley", nameBuf, sizeof(nameBuf), path.c_str());
    cfg.playerName = nameBuf[0] ? nameBuf : "Wesley";
    if (cfg.playerName.size() > 31) cfg.playerName.resize(31);

    cfg.autoConnect = GetPrivateProfileIntA("ViceMP", "AutoConnect", 0, path.c_str()) != 0;
    cfg.syncClock = GetPrivateProfileIntA("ViceMP", "SyncClock", 1, path.c_str()) != 0;
    cfg.showHud = GetPrivateProfileIntA("ViceMP", "ShowHUD", 1, path.c_str()) != 0;
    cfg.showNametags = GetPrivateProfileIntA("ViceMP", "ShowNametags", 1, path.c_str()) != 0;
    cfg.voiceMode = std::clamp<int>(GetPrivateProfileIntA("ViceMP", "VoiceMode", 1, path.c_str()), 0, 2);
    int vk = GetPrivateProfileIntA("ViceMP", "VoicePTTKey", 'V', path.c_str());
    cfg.voicePttKey = (vk > 0 && vk < 256) ? vk : 'V';
    cfg.voiceVolume = std::clamp<int>(GetPrivateProfileIntA("ViceMP", "VoiceVolume", 100, path.c_str()), 25, 100);
    return cfg;
}

// ---------------------------------------------------------------------------
// Math & Native Helpers
// ---------------------------------------------------------------------------
inline uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        unsigned char c = static_cast<unsigned char>(*s);
        if (c >= 'A' && c <= 'Z') c += 32;
        h += c;
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

inline uint64_t getEntityModel64(Entity e) {
    return vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, e);
}

inline Vector3 makeVec(float x, float y, float z) {
    return Vector3{x, y, z, 0.0f};
}

inline float dist3D(const Vector3& a, const Vector3& b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline Vector3 lerpVec(const Vector3& a, const Vector3& b, float t) {
    return makeVec(a.x + (b.x - a.x) * t,
                   a.y + (b.y - a.y) * t,
                   a.z + (b.z - a.z) * t);
}

inline float wrapAngleDiff(float fromDeg, float toDeg) {
    return std::fmod(toDeg - fromDeg + 540.0f, 360.0f) - 180.0f;
}

inline float lerpAngle(float fromDeg, float toDeg, float t) {
    return fromDeg + wrapAngleDiff(fromDeg, toDeg) * t;
}

void logMsg(const char* fmt, ...) {
    char buf[512]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logLine(buf);
}

bool gameHasFocus() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return fg != nullptr && pid == GetCurrentProcessId();
}

void deleteEntitySafe(Entity& e) {
    if (!e.valid()) return;
    if (ENTITY::DOES_ENTITY_EXIST(e)) {
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&e));
    }
    e = Entity{};
}

void configureRemotePed(Ped ped) {
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(ped, TRUE, TRUE);
    ENTITY::SET_ENTITY_INVINCIBLE(ped, TRUE);
    ENTITY::SET_ENTITY_VISIBLE(ped, TRUE);
    ENTITY::FREEZE_ENTITY_POSITION(ped, FALSE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, TRUE);
    PED::SET_PED_CAN_RAGDOLL(ped, FALSE);
}

void configureRemoteVehicle(Vehicle veh) {
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(veh, TRUE, TRUE);
    ENTITY::SET_ENTITY_INVINCIBLE(veh, TRUE);
}

// ---------------------------------------------------------------------------
// Shared Network, Chat, Voice & Event State
// ---------------------------------------------------------------------------
struct RemoteNetState {
    uint32_t playerId = 0;
    std::string name;
    bool hasState = false;
    dmp::PktState state{};
    uint64_t lastPacketMs = 0;
    uint64_t lastVoiceMs = 0;
};

struct LocalSnapshot {
    bool valid = false;
    dmp::PktState state{};
};

struct ChatLine {
    std::string sender;
    std::string text;
    bool isSystem = false;
    uint64_t timeMs = 0;
};

enum VoiceMode {
    VOICE_OFF = 0,
    VOICE_PTT = 1,
    VOICE_OPEN = 2,
    VOICE_MODE_COUNT
};

const char* kVoiceModeNames[VOICE_MODE_COUNT] = {
    "Desligado",
    "Apertar Botao (PTT)",
    "Mic Aberto"
};

std::mutex g_netMutex;
std::unordered_map<uint32_t, RemoteNetState> g_remotes;
uint32_t g_localPlayerId = 0;
bool g_welcomeReceived = false;
int g_pingMs = -1;
std::string g_netStatus = "Desconectado";
uint8_t g_serverHour = 12;
uint8_t g_serverMinute = 0;
bool g_hasServerClock = false;

std::mutex g_localMutex;
LocalSnapshot g_localSnap;

std::mutex g_outMutex;
std::vector<dmp::PktChat> g_outChat;
std::vector<dmp::PktVoice> g_outVoice;
std::vector<dmp::PktEventCreate> g_outEvtCreate;
std::vector<dmp::PktEventAction> g_outEvtAction;
std::vector<dmp::PktEventProgress> g_outEvtProgress;

std::mutex g_chatMutex;
std::vector<ChatLine> g_chatHistory;
std::string g_chatInput;
std::atomic<bool> g_chatTyping{false};
std::atomic<bool> g_chatSubmitReq{false};

std::mutex g_evtNetMutex;
bool g_hasNetEventSync = false;
dmp::PktEventSync g_netEventSync{};
uint32_t g_lastNotifiedEvtId = 0;
uint8_t g_lastNotifiedEvtPhase = 0;

std::atomic<bool> g_netRunning{false};
std::thread* g_netThread = nullptr;

// Hotkeys, Voice & Raw Key State
std::atomic<bool> g_keyDown[256]{};
std::atomic<bool> g_reqToggleConnect{false};
std::atomic<bool> g_reqTeleportNearest{false};
std::atomic<bool> g_showHud{true};
std::atomic<bool> g_menuOpen{false};

std::atomic<int> g_voiceMode{VOICE_PTT};
std::atomic<int> g_voicePttKey{'V'};
std::atomic<int> g_voiceVolume{100};
std::atomic<bool> g_localSpeaking{false};
std::atomic<bool> g_bindingPttKey{false};

enum MenuNavAction {
    NAV_NONE = 0,
    NAV_UP,
    NAV_DOWN,
    NAV_LEFT,
    NAV_RIGHT,
    NAV_SELECT,
    NAV_CLOSE
};
std::mutex g_navMutex;
std::vector<MenuNavAction> g_navQueue;

Config g_cfg{};

void pushChatLine(const char* sender, const char* text, bool isSystem) {
    if (!text || !text[0]) return;
    std::lock_guard<std::mutex> lk(g_chatMutex);
    ChatLine line{};
    line.sender = sender ? sender : "";
    line.text = text;
    line.isSystem = isSystem;
    line.timeMs = GetTickCount64();
    g_chatHistory.push_back(std::move(line));
    if (g_chatHistory.size() > 32) {
        g_chatHistory.erase(g_chatHistory.begin());
    }
}

std::string vkToName(int vk) {
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F12) return "F" + std::to_string(vk - VK_F1 + 1);
    switch (vk) {
        case VK_SPACE: return "Espaco";
        case VK_TAB: return "Tab";
        case VK_CAPITAL: return "CapsLock";
        case VK_SHIFT:
        case VK_LSHIFT: return "Shift Esq";
        case VK_RSHIFT: return "Shift Dir";
        case VK_CONTROL:
        case VK_LCONTROL: return "Ctrl Esq";
        case VK_RCONTROL: return "Ctrl Dir";
        case VK_MENU:
        case VK_LMENU: return "Alt Esq";
        case VK_RMENU: return "Alt Dir";
        case VK_MBUTTON: return "Mouse Meio";
        case VK_XBUTTON1: return "Mouse 4";
        case VK_XBUTTON2: return "Mouse 5";
        case VK_OEM_COMMA: return ",";
        case VK_OEM_PERIOD: return ".";
        case VK_OEM_3: return "'";
        case VK_GAMEPAD_LEFT_SHOULDER: return "Pad LB";
        case VK_GAMEPAD_RIGHT_SHOULDER: return "Pad RB";
        case VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON: return "Pad L3";
        case VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON: return "Pad R3";
        case VK_GAMEPAD_VIEW: return "Pad Back";
        default: {
            char buf[24]{};
            std::snprintf(buf, sizeof(buf), "Tecla 0x%02X", vk & 0xFF);
            return std::string(buf);
        }
    }
}

// ---------------------------------------------------------------------------
// Voice Engine (Dynamic winmm.dll + G.711 u-law 8kHz mono)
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
    uint64_t lastActiveMs = 0;
};

WinMmApi g_mm;
std::atomic<bool> g_running{false};
std::thread* g_capThread = nullptr;
std::thread* g_playThread = nullptr;
std::mutex g_rxAudioMutex;
std::unordered_map<uint32_t, SpeakerBuffer> g_rxAudio;
uint32_t g_voiceSeq = 1;

void enqueueRemoteAudio(uint32_t playerId, const uint8_t* ulawData, uint16_t count) {
    if (!ulawData || count == 0 || g_voiceMode.load() == VOICE_OFF) return;
    if (count > dmp::kVoiceFrameSamples) count = static_cast<uint16_t>(dmp::kVoiceFrameSamples);

    std::lock_guard<std::mutex> lk(g_rxAudioMutex);
    auto& spk = g_rxAudio[playerId];
    spk.lastActiveMs = GetTickCount64();
    if (spk.samples.size() > dmp::kVoiceSampleRate) {
        spk.samples.erase(spk.samples.begin(), spk.samples.begin() + static_cast<ptrdiff_t>(spk.samples.size() - dmp::kVoiceFrameSamples * 4));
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
    wfx.nSamplesPerSec = static_cast<DWORD>(dmp::kVoiceSampleRate);
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    constexpr int kNumBufs = 4;
    HWAVEIN hIn = nullptr;
    HANDLE ev = nullptr;
    int16_t bufs[kNumBufs][dmp::kVoiceFrameSamples]{};
    WAVEHDR hdrs[kNumBufs]{};
    bool started = false;
    uint64_t hangoverUntilMs = 0;

    auto closeMic = [&]() {
        g_localSpeaking.store(false);
        if (hIn) {
            g_mm.inStop(hIn);
            g_mm.inReset(hIn);
            for (int i = 0; i < kNumBufs; ++i) {
                if (hdrs[i].dwFlags & WHDR_PREPARED) {
                    g_mm.inUnprep(hIn, &hdrs[i], sizeof(WAVEHDR));
                }
            }
            g_mm.inClose(hIn);
            hIn = nullptr;
        }
        if (ev) {
            CloseHandle(ev);
            ev = nullptr;
        }
        started = false;
    };

    auto openMic = [&]() -> bool {
        ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!ev) return false;
        if (g_mm.inOpen(&hIn, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(ev), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
            CloseHandle(ev);
            ev = nullptr;
            hIn = nullptr;
            return false;
        }
        for (int i = 0; i < kNumBufs; ++i) {
            std::memset(&hdrs[i], 0, sizeof(WAVEHDR));
            hdrs[i].lpData = reinterpret_cast<LPSTR>(bufs[i]);
            hdrs[i].dwBufferLength = static_cast<DWORD>(dmp::kVoiceFrameSamples * sizeof(int16_t));
            g_mm.inPrep(hIn, &hdrs[i], sizeof(WAVEHDR));
            g_mm.inAdd(hIn, &hdrs[i], sizeof(WAVEHDR));
        }
        if (g_mm.inStart(hIn) != MMSYSERR_NOERROR) {
            closeMic();
            return false;
        }
        started = true;
        return true;
    };

    while (g_running.load()) {
        int vmode = g_voiceMode.load();
        bool needMic = (vmode != VOICE_OFF) && g_netRunning.load();
        if (!needMic) {
            if (started) closeMic();
            Sleep(80);
            continue;
        }
        if (!started) {
            if (!openMic()) {
                Sleep(1500);
                continue;
            }
        }

        WaitForSingleObject(ev, 80);
        if (!g_running.load()) break;

        for (int i = 0; i < kNumBufs; ++i) {
            if ((hdrs[i].dwFlags & WHDR_DONE) == 0) continue;

            uint32_t sampleCount = static_cast<uint32_t>(hdrs[i].dwBytesRecorded / sizeof(int16_t));
            if (sampleCount > dmp::kVoiceFrameSamples) sampleCount = static_cast<uint32_t>(dmp::kVoiceFrameSamples);

            bool active = false;
            uint64_t tNow = GetTickCount64();
            if (sampleCount > 0 && vmode == VOICE_PTT) {
                int vk = g_voicePttKey.load();
                active = gameHasFocus() && !g_chatTyping.load() && !g_bindingPttKey.load() &&
                         ((GetAsyncKeyState(vk) & 0x8000) != 0);
            } else if (sampleCount > 0 && vmode == VOICE_OPEN) {
                double sumSq = 0.0;
                for (uint32_t s = 0; s < sampleCount; ++s) {
                    double v = static_cast<double>(bufs[i][s]);
                    sumSq += v * v;
                }
                double rms = std::sqrt(sumSq / static_cast<double>(sampleCount));
                if (rms >= 420.0) {
                    hangoverUntilMs = tNow + 320;
                    active = true;
                } else if (tNow < hangoverUntilMs) {
                    active = true;
                }
            }

            g_localSpeaking.store(active);
            if (active && sampleCount > 0 && g_netRunning.load()) {
                dmp::PktVoice vp{};
                vp.seq = g_voiceSeq++;
                vp.sampleRate = static_cast<uint16_t>(dmp::kVoiceSampleRate);
                vp.sampleCount = static_cast<uint16_t>(sampleCount);
                for (uint32_t s = 0; s < sampleCount; ++s) {
                    vp.data[s] = pcm16ToUlaw(bufs[i][s]);
                }
                std::lock_guard<std::mutex> lk(g_outMutex);
                if (g_outVoice.size() < 16) {
                    g_outVoice.push_back(vp);
                }
            }

            hdrs[i].dwFlags &= ~WHDR_DONE;
            hdrs[i].dwBytesRecorded = 0;
            g_mm.inAdd(hIn, &hdrs[i], sizeof(WAVEHDR));
        }
    }

    closeMic();
}

void playbackThreadEntry() {
    if (!g_mm.load()) return;

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = static_cast<DWORD>(dmp::kVoiceSampleRate);
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    constexpr int kNumBufs = 4;
    HWAVEOUT hOut = nullptr;
    HANDLE ev = nullptr;
    int16_t bufs[kNumBufs][dmp::kVoiceFrameSamples]{};
    WAVEHDR hdrs[kNumBufs]{};
    bool started = false;

    auto closeOut = [&]() {
        if (hOut) {
            g_mm.outReset(hOut);
            for (int i = 0; i < kNumBufs; ++i) {
                if (hdrs[i].dwFlags & WHDR_PREPARED) {
                    g_mm.outUnprep(hOut, &hdrs[i], sizeof(WAVEHDR));
                }
            }
            g_mm.outClose(hOut);
            hOut = nullptr;
        }
        if (ev) {
            CloseHandle(ev);
            ev = nullptr;
        }
        started = false;
    };

    auto openOut = [&]() -> bool {
        ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!ev) return false;
        if (g_mm.outOpen(&hOut, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(ev), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
            CloseHandle(ev);
            ev = nullptr;
            hOut = nullptr;
            return false;
        }
        for (int i = 0; i < kNumBufs; ++i) {
            std::memset(&hdrs[i], 0, sizeof(WAVEHDR));
            hdrs[i].lpData = reinterpret_cast<LPSTR>(bufs[i]);
            hdrs[i].dwBufferLength = static_cast<DWORD>(dmp::kVoiceFrameSamples * sizeof(int16_t));
            g_mm.outPrep(hOut, &hdrs[i], sizeof(WAVEHDR));
            hdrs[i].dwFlags |= WHDR_DONE;
        }
        started = true;
        return true;
    };

    while (g_running.load()) {
        if (g_voiceMode.load() == VOICE_OFF || !g_netRunning.load()) {
            {
                std::lock_guard<std::mutex> lk(g_rxAudioMutex);
                g_rxAudio.clear();
            }
            if (started) closeOut();
            Sleep(80);
            continue;
        }

        if (!started) {
            if (!openOut()) {
                Sleep(1500);
                continue;
            }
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

        int32_t mix[dmp::kVoiceFrameSamples]{};
        bool hasAny = false;
        uint64_t tNow = GetTickCount64();
        {
            std::lock_guard<std::mutex> lk(g_rxAudioMutex);
            for (auto it = g_rxAudio.begin(); it != g_rxAudio.end();) {
                auto& q = it->second.samples;
                if (!q.empty()) {
                    hasAny = true;
                    size_t take = (std::min)(q.size(), dmp::kVoiceFrameSamples);
                    for (size_t s = 0; s < take; ++s) {
                        mix[s] += q[s];
                    }
                    q.erase(q.begin(), q.begin() + static_cast<ptrdiff_t>(take));
                }
                if (q.empty() && (tNow - it->second.lastActiveMs > 5000)) {
                    it = g_rxAudio.erase(it);
                } else {
                    ++it;
                }
            }
        }

        if (!hasAny) {
            Sleep(12);
            continue;
        }

        float vol = static_cast<float>(std::clamp(g_voiceVolume.load(), 0, 100)) / 100.0f;
        for (size_t s = 0; s < dmp::kVoiceFrameSamples; ++s) {
            int scaled = static_cast<int>(static_cast<float>(mix[s]) * vol);
            bufs[freeSlot][s] = static_cast<int16_t>(std::clamp(scaled, -32768, 32767));
        }
        hdrs[freeSlot].dwFlags &= ~WHDR_DONE;
        hdrs[freeSlot].dwBufferLength = static_cast<DWORD>(dmp::kVoiceFrameSamples * sizeof(int16_t));
        g_mm.outWrite(hOut, &hdrs[freeSlot], sizeof(WAVEHDR));
    }

    closeOut();
}

void start() {
    if (g_running.load()) return;
    g_running.store(true);
    g_capThread = new std::thread(captureThreadEntry);
    g_playThread = new std::thread(playbackThreadEntry);
}

void stop() {
    if (!g_running.load() && !g_capThread && !g_playThread) return;
    g_running.store(false);
    g_localSpeaking.store(false);
    if (g_capThread) {
        if (g_capThread->joinable()) g_capThread->join();
        delete g_capThread;
        g_capThread = nullptr;
    }
    if (g_playThread) {
        if (g_playThread->joinable()) g_playThread->join();
        delete g_playThread;
        g_playThread = nullptr;
    }
}

}  // namespace VoiceEngine

// ---------------------------------------------------------------------------
// Network Thread (WinSock2 UDP)
// ---------------------------------------------------------------------------
void netThreadEntry(Config cfg) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::lock_guard<std::mutex> lk(g_netMutex);
        g_netStatus = "Erro WinSock2";
        g_netRunning.store(false);
        return;
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    char portStr[16]{};
    std::snprintf(portStr, sizeof(portStr), "%u", cfg.port);

    addrinfo* res = nullptr;
    if (getaddrinfo(cfg.serverIp.c_str(), portStr, &hints, &res) != 0 || !res) {
        std::lock_guard<std::mutex> lk(g_netMutex);
        g_netStatus = "IP invalido";
        g_netRunning.store(false);
        WSACleanup();
        return;
    }

    sockaddr_in serverAddr{};
    std::memcpy(&serverAddr, res->ai_addr, sizeof(serverAddr));
    freeaddrinfo(res);

    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        std::lock_guard<std::mutex> lk(g_netMutex);
        g_netStatus = "Erro Socket";
        g_netRunning.store(false);
        WSACleanup();
        return;
    }

    u_long nonBlocking = 1;
    ioctlsocket(sock, FIONBIO, &nonBlocking);

    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        g_netStatus = "Conectando...";
        g_welcomeReceived = false;
        g_localPlayerId = 0;
        g_pingMs = -1;
        g_remotes.clear();
    }
    {
        std::lock_guard<std::mutex> lk(g_evtNetMutex);
        g_hasNetEventSync = false;
        g_lastNotifiedEvtId = 0;
        g_lastNotifiedEvtPhase = 0;
    }

    auto sendToServer = [&](const void* data, int len) {
        sendto(sock, reinterpret_cast<const char*>(data), len, 0,
               reinterpret_cast<const sockaddr*>(&serverAddr), sizeof(serverAddr));
    };

    uint64_t lastHelloMs = 0;
    uint64_t lastSendMs = 0;
    uint64_t lastPingMs = 0;
    uint32_t seq = 1;
    bool notifiedConnect = false;
    char rxBuf[4096]{};

    while (g_netRunning.load()) {
        uint64_t tNow = GetTickCount64();

        bool welcomed = false;
        uint32_t myId = 0;
        {
            std::lock_guard<std::mutex> lk(g_netMutex);
            welcomed = g_welcomeReceived;
            myId = g_localPlayerId;
        }

        if (!welcomed) {
            if (tNow - lastHelloMs >= kHelloRetryMs) {
                lastHelloMs = tNow;
                dmp::PktHello hello{};
                dmp::copyName(hello.name, cfg.playerName.c_str());
                {
                    std::lock_guard<std::mutex> lk(g_localMutex);
                    hello.pedModelKey = g_localSnap.valid && g_localSnap.state.pedModelKey != 0
                                            ? g_localSnap.state.pedModelKey
                                            : dmp::kDefaultPedModelKey;
                }
                sendToServer(&hello, sizeof(hello));
            }
        } else {
            if (!notifiedConnect) {
                notifiedConnect = true;
                showNotification(("ViceMP: Conectado em " + cfg.serverIp).c_str());
                pushChatLine("SISTEMA", "Conectado! T = Chat | F8 = Eventos e Voz", true);
            }

            if (tNow - lastSendMs >= kSendIntervalMs) {
                lastSendMs = tNow;
                dmp::PktState st{};
                bool valid = false;
                {
                    std::lock_guard<std::mutex> lk(g_localMutex);
                    valid = g_localSnap.valid;
                    if (valid) st = g_localSnap.state;
                }
                if (valid) {
                    st.playerId = myId;
                    st.seq = seq++;
                    sendToServer(&st, sizeof(st));
                }
            }

            // Flush outbound Chat, Voice & Event queues
            std::vector<dmp::PktChat> outChat;
            std::vector<dmp::PktVoice> outVoice;
            std::vector<dmp::PktEventCreate> outEvtCreate;
            std::vector<dmp::PktEventAction> outEvtAction;
            std::vector<dmp::PktEventProgress> outEvtProg;
            {
                std::lock_guard<std::mutex> lk(g_outMutex);
                if (!g_outChat.empty()) outChat.swap(g_outChat);
                if (!g_outVoice.empty()) outVoice.swap(g_outVoice);
                if (!g_outEvtCreate.empty()) outEvtCreate.swap(g_outEvtCreate);
                if (!g_outEvtAction.empty()) outEvtAction.swap(g_outEvtAction);
                if (!g_outEvtProgress.empty()) outEvtProg.swap(g_outEvtProgress);
            }
            for (auto& c : outChat) {
                c.playerId = myId;
                sendToServer(&c, sizeof(c));
            }
            for (auto& v : outVoice) {
                v.playerId = myId;
                int pktLen = static_cast<int>(sizeof(dmp::PktVoice) - dmp::kVoiceFrameSamples + v.sampleCount);
                sendToServer(&v, pktLen);
            }
            for (auto& ec : outEvtCreate) {
                ec.hostId = myId;
                sendToServer(&ec, sizeof(ec));
            }
            for (auto& ea : outEvtAction) {
                ea.playerId = myId;
                sendToServer(&ea, sizeof(ea));
            }
            for (auto& ep : outEvtProg) {
                ep.playerId = myId;
                sendToServer(&ep, sizeof(ep));
            }

            if (tNow - lastPingMs >= kPingIntervalMs) {
                lastPingMs = tNow;
                dmp::PktPingPong ping{};
                ping.hdr.type = dmp::PKT_PING;
                ping.timestampMs = tNow;
                sendToServer(&ping, sizeof(ping));
            }
        }

        for (int batch = 0; batch < 128; ++batch) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            int n = recvfrom(sock, rxBuf, sizeof(rxBuf), 0,
                             reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n == SOCKET_ERROR) break;

            dmp::PacketHeader hdr{};
            if (!dmp::validHeader(rxBuf, n, &hdr)) continue;

            if (hdr.type == dmp::PKT_WELCOME && n >= static_cast<int>(sizeof(dmp::PktWelcome))) {
                dmp::PktWelcome w{};
                std::memcpy(&w, rxBuf, sizeof(w));
                {
                    std::lock_guard<std::mutex> lk(g_netMutex);
                    g_localPlayerId = w.playerId;
                    g_welcomeReceived = true;
                    g_serverHour = w.clockHour;
                    g_serverMinute = w.clockMinute;
                    g_hasServerClock = true;
                    g_netStatus = "Conectado";
                }
                logMsg("ViceMP: WELCOME recebido (ID=%u)", w.playerId);
            } else if (hdr.type == dmp::PKT_PONG && n >= static_cast<int>(sizeof(dmp::PktPingPong))) {
                dmp::PktPingPong pong{};
                std::memcpy(&pong, rxBuf, sizeof(pong));
                uint64_t rtt = (tNow >= pong.timestampMs) ? (tNow - pong.timestampMs) : 0;
                std::lock_guard<std::mutex> lk(g_netMutex);
                g_pingMs = static_cast<int>(rtt);
            } else if (hdr.type == dmp::PKT_PLAYER_JOIN && n >= static_cast<int>(sizeof(dmp::PktPlayerJoin))) {
                dmp::PktPlayerJoin j{};
                std::memcpy(&j, rxBuf, sizeof(j));
                j.name[31] = '\0';
                bool isOther = false;
                {
                    std::lock_guard<std::mutex> lk(g_netMutex);
                    if (j.playerId != g_localPlayerId) {
                        auto& rp = g_remotes[j.playerId];
                        rp.playerId = j.playerId;
                        rp.name = j.name[0] ? j.name : "Jogador";
                        rp.lastPacketMs = tNow;
                        isOther = true;
                    }
                }
                if (isOther) {
                    const char* pname = j.name[0] ? j.name : "Jogador";
                    pushChatLine("SISTEMA", (std::string(pname) + " entrou na sessao.").c_str(), true);
                    logMsg("ViceMP: PLAYER_JOIN ID=%u nome='%s'", j.playerId, pname);
                }
            } else if (hdr.type == dmp::PKT_PLAYER_LEAVE && n >= static_cast<int>(sizeof(dmp::PktPlayerLeave))) {
                dmp::PktPlayerLeave l{};
                std::memcpy(&l, rxBuf, sizeof(l));
                std::string leftName;
                {
                    std::lock_guard<std::mutex> lk(g_netMutex);
                    auto it = g_remotes.find(l.playerId);
                    if (it != g_remotes.end()) {
                        leftName = it->second.name;
                        g_remotes.erase(it);
                    }
                }
                if (!leftName.empty()) {
                    pushChatLine("SISTEMA", (leftName + " saiu da sessao.").c_str(), true);
                }
                logMsg("ViceMP: PLAYER_LEAVE ID=%u", l.playerId);
            } else if (hdr.type == dmp::PKT_STATE && n >= static_cast<int>(sizeof(dmp::PktState))) {
                dmp::PktState st{};
                std::memcpy(&st, rxBuf, sizeof(st));
                std::lock_guard<std::mutex> lk(g_netMutex);
                if (st.playerId != g_localPlayerId) {
                    auto& rp = g_remotes[st.playerId];
                    if (rp.playerId == 0) {
                        rp.playerId = st.playerId;
                        rp.name = "Jogador " + std::to_string(st.playerId);
                    }
                    if (!rp.hasState || st.seq >= rp.state.seq || (rp.state.seq - st.seq) > 1000) {
                        rp.state = st;
                        rp.hasState = true;
                        rp.lastPacketMs = tNow;
                    }
                    g_serverHour = st.clockHour;
                    g_serverMinute = st.clockMinute;
                    g_hasServerClock = true;
                }
            } else if (hdr.type == dmp::PKT_CHAT && n >= static_cast<int>(sizeof(dmp::PktChat))) {
                dmp::PktChat chat{};
                std::memcpy(&chat, rxBuf, sizeof(chat));
                chat.sender[sizeof(chat.sender) - 1] = '\0';
                chat.text[sizeof(chat.text) - 1] = '\0';
                pushChatLine(chat.sender, chat.text, chat.flags != 0);
            } else if (hdr.type == dmp::PKT_VOICE && n >= static_cast<int>(sizeof(dmp::PacketHeader) + 12)) {
                dmp::PktVoice vp{};
                std::memcpy(&vp, rxBuf, (std::min)(n, static_cast<int>(sizeof(vp))));
                if (vp.sampleCount > 0 && vp.sampleCount <= dmp::kVoiceFrameSamples) {
                    int pktLen = static_cast<int>(sizeof(dmp::PktVoice) - dmp::kVoiceFrameSamples + vp.sampleCount);
                    if (n >= pktLen && vp.playerId != myId) {
                        {
                            std::lock_guard<std::mutex> lk(g_netMutex);
                            auto it = g_remotes.find(vp.playerId);
                            if (it != g_remotes.end()) {
                                it->second.lastVoiceMs = tNow;
                            }
                        }
                        VoiceEngine::enqueueRemoteAudio(vp.playerId, vp.data, vp.sampleCount);
                    }
                }
            } else if (hdr.type == dmp::PKT_EVENT_SYNC && n >= static_cast<int>(sizeof(dmp::PktEventSync))) {
                dmp::PktEventSync sync{};
                std::memcpy(&sync, rxBuf, sizeof(sync));
                sync.title[sizeof(sync.title) - 1] = '\0';
                for (size_t i = 0; i < dmp::kMaxEventEntries; ++i) {
                    sync.entries[i].name[31] = '\0';
                }
                bool notifyInvite = false;
                {
                    std::lock_guard<std::mutex> lk(g_evtNetMutex);
                    g_netEventSync = sync;
                    g_hasNetEventSync = true;
                    if (sync.phase == dmp::EVT_PHASE_LOBBY && sync.eventId != g_lastNotifiedEvtId) {
                        g_lastNotifiedEvtId = sync.eventId;
                        notifyInvite = true;
                    }
                    g_lastNotifiedEvtPhase = sync.phase;
                }
                if (notifyInvite) {
                    showNotification((std::string("Convite Evento: ") + sync.title + " (Aperte Y)").c_str());
                }
            }
        }

        Sleep(5);
    }

    {
        uint32_t myId = 0;
        bool welcomed = false;
        {
            std::lock_guard<std::mutex> lk(g_netMutex);
            myId = g_localPlayerId;
            welcomed = g_welcomeReceived;
        }
        if (welcomed && myId != 0) {
            dmp::PktGoodbye bye{};
            bye.playerId = myId;
            sendToServer(&bye, sizeof(bye));
            sendToServer(&bye, sizeof(bye));
        }
    }

    closesocket(sock);
    WSACleanup();

    std::lock_guard<std::mutex> lk(g_netMutex);
    g_welcomeReceived = false;
    g_localPlayerId = 0;
    g_pingMs = -1;
    g_netStatus = "Desconectado";
    g_remotes.clear();
}

void startNetwork() {
    if (g_netRunning.load()) return;
    g_cfg = loadConfig();
    g_showHud.store(g_cfg.showHud);
    g_netRunning.store(true);
    g_netThread = new std::thread(netThreadEntry, g_cfg);
    logMsg("ViceMP: conectando em %s:%u como '%s'",
           g_cfg.serverIp.c_str(), g_cfg.port, g_cfg.playerName.c_str());
}

void stopNetwork() {
    if (!g_netRunning.load() && !g_netThread) return;
    g_netRunning.store(false);
    if (g_netThread) {
        if (g_netThread->joinable()) g_netThread->join();
        delete g_netThread;
        g_netThread = nullptr;
    }
    logMsg("ViceMP: desconectado");
}

// ---------------------------------------------------------------------------
// Remote Online Visual Entities
// ---------------------------------------------------------------------------
struct RemoteVisual {
    uint32_t playerId = 0;
    std::string name;
    Ped ped{};
    Vehicle veh{};
    bool borrowedPed = false;
    bool borrowedVeh = false;
    uint64_t pedModelKey = 0;
    uint64_t vehModelKey = 0;
    Vector3 interpPos{};
    Vector3 interpRot{};
    float interpHeading = 0.0f;
    bool hasInterp = false;
    uint64_t lastPedAttemptMs = 0;
    uint64_t lastVehAttemptMs = 0;
    int lastSeat = -1;
};

std::unordered_map<uint32_t, RemoteVisual> g_visuals;

// ---------------------------------------------------------------------------
// Splitscreen Compositor (COD 2019 Horizontal / Vertical)
// ---------------------------------------------------------------------------
enum SplitMode {
    SPLIT_OFF = 0,
    SPLIT_SHARED_CAM = 1,
    SPLIT_HORIZ_COD = 2,
    SPLIT_VERT = 3,
    SPLIT_MODE_COUNT
};

const char* kSplitModeNames[SPLIT_MODE_COUNT] = {
    "Tela Unica (Cam P1)",
    "Tela Unica (Cam Dupla)",
    "Split Horizontal (COD)",
    "Split Vertical"
};

inline bool isSplitOverlayMode(int mode) {
    return mode == SPLIT_HORIZ_COD || mode == SPLIT_VERT;
}

std::atomic<int> g_splitMode{SPLIT_OFF};
std::atomic<int> g_splitSettleFrames{1};
std::atomic<bool> g_splitOverlayShow{false};
std::atomic<bool> g_splitThreadRun{false};
std::atomic<int> g_splitReqEye{-1};
std::atomic<bool> g_splitCaptureBusy{false};
std::atomic<float> g_gameFps{0.0f};
HANDLE g_splitEvent = nullptr;
std::thread* g_splitThread = nullptr;

using PfnSetWindowDisplayAffinity = BOOL(WINAPI*)(HWND, DWORD);

struct SplitPaintCtx {
    HDC outDC = nullptr;
    int w = 0;
    int h = 0;
    bool valid = false;
};

LRESULT CALLBACK splitWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        auto* ctx = reinterpret_cast<SplitPaintCtx*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (ctx && ctx->valid && ctx->outDC && ctx->w > 0 && ctx->h > 0) {
            BitBlt(hdc, 0, 0, ctx->w, ctx->h, ctx->outDC, 0, 0, SRCCOPY);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND findProcessGameWindow() {
    struct Best {
        HWND hwnd;
        long area;
    } best{nullptr, 0};

    EnumWindows(
        [](HWND h, LPARAM param) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
            wchar_t cls[64]{};
            GetClassNameW(h, cls, 64);
            if (wcscmp(cls, L"ConsoleWindowClass") == 0 ||
                wcscmp(cls, L"ViceHookOverlay") == 0 ||
                wcscmp(cls, L"ViceMPSplitOverlay") == 0) {
                return TRUE;
            }
            RECT r{};
            GetClientRect(h, &r);
            long area = (r.right - r.left) * (r.bottom - r.top);
            auto* b = reinterpret_cast<Best*>(param);
            if (area > b->area) {
                b->hwnd = h;
                b->area = area;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&best));
    return best.hwnd;
}

bool hasNonBlackSampleRect(HDC dc, int rx, int ry, int rw, int rh) {
    if (rw < 8 || rh < 8) return false;
    const int xs[5] = {rx + rw / 2, rx + rw / 4, rx + (rw * 3) / 4, rx + rw / 4, rx + (rw * 3) / 4};
    const int ys[5] = {ry + rh / 2, ry + rh / 4, ry + rh / 4, ry + (rh * 3) / 4, ry + (rh * 3) / 4};
    for (int i = 0; i < 5; ++i) {
        COLORREF c = GetPixel(dc, xs[i], ys[i]);
        if (c != CLR_INVALID && (c & 0x00FFFFFFu) != 0) return true;
    }
    return false;
}

bool hasNonBlackSample(HDC dc, int w, int h) {
    return hasNonBlackSampleRect(dc, 0, 0, w, h);
}

void drawGdiBadge(HDC outDC, HBRUSH badgeBrush, HFONT badgeFont, int x, int y, const char* text, COLORREF col) {
    RECT r{x, y, x + 44, y + 22};
    FillRect(outDC, &r, badgeBrush ? badgeBrush : static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    HGDIOBJ oldFont = badgeFont ? SelectObject(outDC, badgeFont) : nullptr;
    int oldBk = SetBkMode(outDC, TRANSPARENT);
    COLORREF oldCol = SetTextColor(outDC, col);
    TextOutA(outDC, x + 12, y + 3, text, static_cast<int>(std::strlen(text)));
    SetTextColor(outDC, oldCol);
    SetBkMode(outDC, oldBk);
    if (oldFont) SelectObject(outDC, oldFont);
}

struct SplitRectCalc {
    int dstX = 0;
    int dstY = 0;
    int copyW = 0;
    int copyH = 0;
    int srcX = 0;
    int srcY = 0;
    int badgeX = 14;
    int badgeY = 14;
};

SplitRectCalc calcEyeRect(int w, int h, int eye, int mode) {
    SplitRectCalc c{};
    constexpr int div = 4;
    if (mode == SPLIT_VERT) {
        int halfW = (w - div) / 2;
        int rightX = halfW + div;
        int rightW = w - rightX;
        if (eye == 0) {
            c.dstX = 0;
            c.dstY = 0;
            c.copyW = halfW;
            c.copyH = h;
            c.srcX = (w - halfW) / 2;
            c.srcY = 0;
            c.badgeX = 14;
            c.badgeY = 14;
        } else {
            c.dstX = rightX;
            c.dstY = 0;
            c.copyW = rightW;
            c.copyH = h;
            c.srcX = (w - rightW) / 2;
            c.srcY = 0;
            c.badgeX = rightX + 14;
            c.badgeY = 14;
        }
    } else {
        int halfH = (h - div) / 2;
        int botY = halfH + div;
        int botH = h - botY;
        if (eye == 0) {
            c.dstX = 0;
            c.dstY = 0;
            c.copyW = w;
            c.copyH = halfH;
            c.srcX = 0;
            c.srcY = (h - halfH) / 2;
            c.badgeX = 14;
            c.badgeY = 14;
        } else {
            c.dstX = 0;
            c.dstY = botY;
            c.copyW = w;
            c.copyH = botH;
            c.srcX = 0;
            c.srcY = (h - botH) / 2;
            c.badgeX = 14;
            c.badgeY = botY + 14;
        }
    }
    return c;
}

struct DxgiSplitRenderer {
    using PfnD3D11CreateDevice = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
                                                 const D3D_FEATURE_LEVEL*, UINT, UINT,
                                                 ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

    HMODULE d3d11Mod = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGIFactory2* factory = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIOutputDuplication* dupl = nullptr;
    IDXGISwapChain1* swapChain = nullptr;
    ID3D11Texture2D* persistentTex = nullptr;
    ID3D11RenderTargetView* persistentRtv = nullptr;
    ID3D11Texture2D* tagP1Tex = nullptr;
    ID3D11Texture2D* tagP2Tex = nullptr;

    RECT monRect{};
    bool hasMonRect = false;
    HWND targetHwnd = nullptr;
    int scW = 0;
    int scH = 0;
    int lastMode = -1;
    bool initFailed = false;

    template <typename T>
    static void safeRelease(T*& p) {
        if (p) {
            p->Release();
            p = nullptr;
        }
    }

    ID3D11Texture2D* createBadgeTexture(const char* label, COLORREF textCol, HBRUSH badgeBrush, HFONT badgeFont) {
        if (!device) return nullptr;
        constexpr int bw = 44;
        constexpr int bh = 22;
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = bw;
        bmi.bmiHeader.biHeight = -bh;  // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HDC memDC = CreateCompatibleDC(nullptr);
        HBITMAP dib = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!memDC || !dib || !bits) {
            if (dib) DeleteObject(dib);
            if (memDC) DeleteDC(memDC);
            return nullptr;
        }

        HGDIOBJ oldBmp = SelectObject(memDC, dib);
        RECT r{0, 0, bw, bh};
        FillRect(memDC, &r, badgeBrush ? badgeBrush : static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        HGDIOBJ oldFont = badgeFont ? SelectObject(memDC, badgeFont) : nullptr;
        int oldBk = SetBkMode(memDC, TRANSPARENT);
        COLORREF oldCol = SetTextColor(memDC, textCol);
        TextOutA(memDC, 12, 3, label, static_cast<int>(std::strlen(label)));
        SetTextColor(memDC, oldCol);
        SetBkMode(memDC, oldBk);
        if (oldFont) SelectObject(memDC, oldFont);
        GdiFlush();

        auto* px = static_cast<uint8_t*>(bits);
        for (int i = 0; i < bw * bh; ++i) {
            px[i * 4 + 3] = 255;
        }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = bw;
        td.Height = bh;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA initData{};
        initData.pSysMem = bits;
        initData.SysMemPitch = bw * 4;

        ID3D11Texture2D* tex = nullptr;
        device->CreateTexture2D(&td, &initData, &tex);

        SelectObject(memDC, oldBmp);
        DeleteObject(dib);
        DeleteDC(memDC);
        return tex;
    }

    bool initDevice(HBRUSH badgeBrush, HFONT badgeFont) {
        if (device && ctx && factory && adapter) return true;
        if (initFailed) return false;

        if (!d3d11Mod) d3d11Mod = GetModuleHandleA("d3d11.dll");
        if (!d3d11Mod) d3d11Mod = LoadLibraryA("d3d11.dll");
        if (!d3d11Mod) {
            initFailed = true;
            return false;
        }

        auto pCreate = reinterpret_cast<PfnD3D11CreateDevice>(GetProcAddress(d3d11Mod, "D3D11CreateDevice"));
        if (!pCreate) {
            initFailed = true;
            return false;
        }

        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = pCreate(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                             D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                             &fl, 1, D3D11_SDK_VERSION,
                             &device, nullptr, &ctx);
        if (FAILED(hr) || !device || !ctx) {
            releaseAll();
            initFailed = true;
            return false;
        }

        IDXGIDevice* dxgiDev = nullptr;
        if (FAILED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDev))) || !dxgiDev) {
            releaseAll();
            initFailed = true;
            return false;
        }
        hr = dxgiDev->GetAdapter(&adapter);
        dxgiDev->Release();
        if (FAILED(hr) || !adapter) {
            releaseAll();
            initFailed = true;
            return false;
        }
        hr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory));
        if (FAILED(hr) || !factory) {
            releaseAll();
            initFailed = true;
            return false;
        }

        if (!tagP1Tex) tagP1Tex = createBadgeTexture("P1", RGB(255, 255, 255), badgeBrush, badgeFont);
        if (!tagP2Tex) tagP2Tex = createBadgeTexture("P2", RGB(56, 189, 248), badgeBrush, badgeFont);
        return true;
    }

    bool ensureOutputDuplication(int centerX, int centerY) {
        if (dupl && hasMonRect &&
            centerX >= monRect.left && centerX < monRect.right &&
            centerY >= monRect.top && centerY < monRect.bottom) {
            return true;
        }
        safeRelease(dupl);
        hasMonRect = false;
        if (!adapter || !device) return false;

        IDXGIOutput* chosen = nullptr;
        DXGI_OUTPUT_DESC chosenDesc{};
        for (UINT i = 0;; ++i) {
            IDXGIOutput* out = nullptr;
            if (adapter->EnumOutputs(i, &out) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(out->GetDesc(&desc))) {
                if (!chosen) {
                    chosen = out;
                    chosenDesc = desc;
                    chosen->AddRef();
                }
                if (centerX >= desc.DesktopCoordinates.left && centerX < desc.DesktopCoordinates.right &&
                    centerY >= desc.DesktopCoordinates.top && centerY < desc.DesktopCoordinates.bottom) {
                    safeRelease(chosen);
                    chosen = out;
                    chosenDesc = desc;
                    chosen->AddRef();
                    out->Release();
                    break;
                }
            }
            out->Release();
        }
        if (!chosen) return false;

        IDXGIOutput1* out1 = nullptr;
        HRESULT hr = chosen->QueryInterface(__uuidof(IDXGIOutput1), reinterpret_cast<void**>(&out1));
        chosen->Release();
        if (FAILED(hr) || !out1) return false;

        hr = out1->DuplicateOutput(device, &dupl);
        out1->Release();
        if (FAILED(hr) || !dupl) {
            safeRelease(dupl);
            return false;
        }
        monRect = chosenDesc.DesktopCoordinates;
        hasMonRect = true;
        return true;
    }

    void clearPersistent() {
        if (ctx && persistentRtv) {
            const float bg[4] = {0.047f, 0.071f, 0.118f, 1.0f};
            ctx->ClearRenderTargetView(persistentRtv, bg);
        }
    }

    bool ensureSwapChain(HWND hwnd, int w, int h, int mode) {
        if (!device || !factory || !hwnd || w <= 0 || h <= 0) return false;

        if (swapChain && targetHwnd == hwnd && scW == w && scH == h && persistentTex) {
            if (lastMode != mode) {
                lastMode = mode;
                clearPersistent();
            }
            return true;
        }

        safeRelease(persistentRtv);
        safeRelease(persistentTex);
        if (swapChain && targetHwnd == hwnd) {
            if (FAILED(swapChain->ResizeBuffers(2, static_cast<UINT>(w), static_cast<UINT>(h),
                                                DXGI_FORMAT_B8G8R8A8_UNORM, 0))) {
                safeRelease(swapChain);
            }
        } else {
            safeRelease(swapChain);
        }

        if (!swapChain) {
            DXGI_SWAP_CHAIN_DESC1 sd{};
            sd.Width = static_cast<UINT>(w);
            sd.Height = static_cast<UINT>(h);
            sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            sd.SampleDesc.Count = 1;
            sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd.BufferCount = 2;
            sd.Scaling = DXGI_SCALING_STRETCH;
            sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

            HRESULT hr = factory->CreateSwapChainForHwnd(device, hwnd, &sd, nullptr, nullptr, &swapChain);
            if (FAILED(hr) || !swapChain) {
                safeRelease(swapChain);
                return false;
            }
            factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
            targetHwnd = hwnd;
        }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(w);
        td.Height = static_cast<UINT>(h);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;

        if (FAILED(device->CreateTexture2D(&td, nullptr, &persistentTex)) || !persistentTex) {
            safeRelease(persistentTex);
            return false;
        }
        if (FAILED(device->CreateRenderTargetView(persistentTex, nullptr, &persistentRtv)) || !persistentRtv) {
            safeRelease(persistentRtv);
            safeRelease(persistentTex);
            return false;
        }

        scW = w;
        scH = h;
        lastMode = mode;
        clearPersistent();
        return true;
    }

    bool captureAndPresent(HWND hwnd, POINT origin, int w, int h, int eye, int mode,
                           HBRUSH badgeBrush, HFONT badgeFont, bool* outTimedOut) {
        if (outTimedOut) *outTimedOut = false;
        if (!initDevice(badgeBrush, badgeFont)) return false;
        if (!ensureOutputDuplication(origin.x + w / 2, origin.y + h / 2)) return false;
        if (!ensureSwapChain(hwnd, w, h, mode)) return false;

        IDXGIResource* deskRes = nullptr;
        DXGI_OUTDUPL_FRAME_INFO frameInfo{};
        HRESULT hr = dupl->AcquireNextFrame(6, &frameInfo, &deskRes);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if (outTimedOut) *outTimedOut = true;
            return true;
        }
        if (hr == DXGI_ERROR_ACCESS_LOST) {
            safeRelease(dupl);
            hasMonRect = false;
            if (outTimedOut) *outTimedOut = true;
            return true;
        }
        if (FAILED(hr) || !deskRes) {
            return false;
        }

        ID3D11Texture2D* deskTex = nullptr;
        hr = deskRes->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&deskTex));
        deskRes->Release();
        if (FAILED(hr) || !deskTex) {
            dupl->ReleaseFrame();
            return false;
        }

        D3D11_TEXTURE2D_DESC deskDesc{};
        deskTex->GetDesc(&deskDesc);
        if (deskDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
            deskTex->Release();
            dupl->ReleaseFrame();
            return false;
        }

        SplitRectCalc r = calcEyeRect(w, h, eye, mode);
        int monX = origin.x - monRect.left + r.srcX;
        int monY = origin.y - monRect.top + r.srcY;
        int dstX = r.dstX;
        int dstY = r.dstY;
        int copyW = r.copyW;
        int copyH = r.copyH;

        if (monX < 0) {
            int shift = -monX;
            monX = 0;
            dstX += shift;
            copyW -= shift;
        }
        if (monY < 0) {
            int shift = -monY;
            monY = 0;
            dstY += shift;
            copyH -= shift;
        }
        if (monX + copyW > static_cast<int>(deskDesc.Width)) {
            copyW = static_cast<int>(deskDesc.Width) - monX;
        }
        if (monY + copyH > static_cast<int>(deskDesc.Height)) {
            copyH = static_cast<int>(deskDesc.Height) - monY;
        }

        if (copyW > 0 && copyH > 0) {
            D3D11_BOX srcBox{};
            srcBox.left = static_cast<UINT>(monX);
            srcBox.top = static_cast<UINT>(monY);
            srcBox.front = 0;
            srcBox.right = static_cast<UINT>(monX + copyW);
            srcBox.bottom = static_cast<UINT>(monY + copyH);
            srcBox.back = 1;
            ctx->CopySubresourceRegion(persistentTex, 0,
                                       static_cast<UINT>(dstX), static_cast<UINT>(dstY), 0,
                                       deskTex, 0, &srcBox);
        }

        deskTex->Release();
        dupl->ReleaseFrame();

        ID3D11Texture2D* tag = (eye == 0) ? tagP1Tex : tagP2Tex;
        if (tag && r.badgeX + 44 <= w && r.badgeY + 22 <= h) {
            D3D11_BOX tagBox{0, 0, 0, 44, 22, 1};
            ctx->CopySubresourceRegion(persistentTex, 0,
                                       static_cast<UINT>(r.badgeX), static_cast<UINT>(r.badgeY), 0,
                                       tag, 0, &tagBox);
        }

        ID3D11Texture2D* backBuf = nullptr;
        hr = swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuf));
        if (SUCCEEDED(hr) && backBuf) {
            ctx->CopyResource(backBuf, persistentTex);
            backBuf->Release();
            swapChain->Present(0, 0);
        }
        return true;
    }

    void releaseSwapChainOnly() {
        safeRelease(persistentRtv);
        safeRelease(persistentTex);
        safeRelease(swapChain);
        targetHwnd = nullptr;
        scW = scH = 0;
        lastMode = -1;
    }

    void releaseAll() {
        releaseSwapChainOnly();
        safeRelease(tagP1Tex);
        safeRelease(tagP2Tex);
        safeRelease(dupl);
        hasMonRect = false;
        safeRelease(factory);
        safeRelease(adapter);
        safeRelease(ctx);
        safeRelease(device);
    }
};

void splitThreadEntry() {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = splitWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"ViceMPSplitOverlay";
    RegisterClassW(&wc);

    auto pSetAffinity = reinterpret_cast<PfnSetWindowDisplayAffinity>(
        GetProcAddress(GetModuleHandleA("user32.dll"), "SetWindowDisplayAffinity"));

    HWND splitHwnd = nullptr;
    HWND gameHwnd = nullptr;
    bool shown = false;
    bool wdaOk = false;
    int lastWinX = 0, lastWinY = 0, lastWinW = 0, lastWinH = 0;

    HDC capDC = CreateCompatibleDC(nullptr);
    HDC outDC = CreateCompatibleDC(nullptr);
    HBITMAP capBmp = nullptr, outBmp = nullptr;
    HBRUSH divBrush = CreateSolidBrush(RGB(12, 18, 30));
    HBRUSH badgeBrush = CreateSolidBrush(RGB(11, 15, 23));
    HFONT badgeFont = CreateFontA(16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    int bufW = 0, bufH = 0;
    int lastGdiMode = -1;
    SplitPaintCtx paintCtx{};
    DxgiSplitRenderer dxgi{};

    enum CapMode { CAP_AUTO = 0, CAP_DXGI, CAP_BITBLT, CAP_PRINTWINDOW };
    CapMode capMode = CAP_AUTO;
    bool loggedMode = false;

    LARGE_INTEGER qpcFreq{};
    QueryPerformanceFrequency(&qpcFreq);
    uint64_t statsWindowStartMs = GetTickCount64();
    double statsTotalCapMs = 0.0;
    uint32_t statsCapCount = 0;

    auto freeBuffers = [&]() {
        paintCtx.valid = false;
        if (capBmp) { DeleteObject(capBmp); capBmp = nullptr; }
        if (outBmp) { DeleteObject(outBmp); outBmp = nullptr; }
        bufW = bufH = 0;
        lastGdiMode = -1;
    };

    auto ensureOutBuffer = [&](int w, int h, int mode) -> bool {
        if (w <= 0 || h <= 0) return false;
        if (w == bufW && h == bufH && outBmp) {
            if (lastGdiMode != mode) {
                RECT full{0, 0, w, h};
                FillRect(outDC, &full, divBrush ? divBrush : static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                lastGdiMode = mode;
            }
            return true;
        }
        freeBuffers();
        HDC screen = GetDC(nullptr);
        if (!screen) return false;
        outBmp = CreateCompatibleBitmap(screen, w, h);
        ReleaseDC(nullptr, screen);
        if (!outBmp) return false;
        SelectObject(outDC, outBmp);
        bufW = w;
        bufH = h;
        RECT full{0, 0, w, h};
        FillRect(outDC, &full, divBrush ? divBrush : static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        lastGdiMode = mode;
        return true;
    };

    auto ensureCapBuffer = [&](int w, int h) -> bool {
        if (w <= 0 || h <= 0) return false;
        if (capBmp && w == bufW && h == bufH) return true;
        if (capBmp) { DeleteObject(capBmp); capBmp = nullptr; }
        HDC screen = GetDC(nullptr);
        if (!screen) return false;
        capBmp = CreateCompatibleBitmap(screen, w, h);
        ReleaseDC(nullptr, screen);
        if (!capBmp) return false;
        SelectObject(capDC, capBmp);
        return true;
    };

    while (g_splitThreadRun.load()) {
        if (g_splitEvent) WaitForSingleObject(g_splitEvent, 30);
        else Sleep(30);

        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&msg);
        }

        if (!g_splitThreadRun.load()) break;

        if (!gameHwnd || !IsWindow(gameHwnd)) {
            gameHwnd = findProcessGameWindow();
            dxgi.releaseSwapChainOnly();
            if (splitHwnd) {
                DestroyWindow(splitHwnd);
                splitHwnd = nullptr;
            }
            shown = false;
            wdaOk = false;
            lastWinX = lastWinY = lastWinW = lastWinH = 0;
            paintCtx.valid = false;
            if (!gameHwnd) {
                g_splitCaptureBusy.store(false);
                continue;
            }
            splitHwnd = CreateWindowExW(
                WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                L"ViceMPSplitOverlay", L"ViceMP Splitscreen", WS_POPUP,
                0, 0, 1, 1, nullptr, nullptr, hInst, nullptr);
            if (splitHwnd) {
                SetWindowLongPtrW(splitHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&paintCtx));
                if (pSetAffinity && pSetAffinity(splitHwnd, 0x00000011u)) {
                    wdaOk = true;
                }
            }
        }

        bool wantShow = g_splitOverlayShow.load() &&
                        isSplitOverlayMode(g_splitMode.load()) &&
                        !IsIconic(gameHwnd) &&
                        GetForegroundWindow() == gameHwnd;

        if (!wantShow) {
            if (shown && splitHwnd) ShowWindow(splitHwnd, SW_HIDE);
            shown = false;
            paintCtx.valid = false;
            g_splitReqEye.store(-1);
            g_splitCaptureBusy.store(false);
            statsWindowStartMs = GetTickCount64();
            statsTotalCapMs = 0.0;
            statsCapCount = 0;
            continue;
        }

        int eye = g_splitReqEye.exchange(-1);
        if (eye != 0 && eye != 1) {
            g_splitCaptureBusy.store(false);
            continue;
        }

        RECT rc{};
        GetClientRect(gameHwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 16 || h <= 16 || !splitHwnd) {
            g_splitCaptureBusy.store(false);
            continue;
        }

        POINT origin{0, 0};
        ClientToScreen(gameHwnd, &origin);
        int mode = g_splitMode.load();

        if (!shown || origin.x != lastWinX || origin.y != lastWinY || w != lastWinW || h != lastWinH) {
            HWND vhOverlay = FindWindowW(L"ViceHookOverlay", nullptr);
            HWND zAfter = (vhOverlay && IsWindow(vhOverlay)) ? vhOverlay : HWND_TOPMOST;
            SetWindowPos(splitHwnd, zAfter, origin.x, origin.y, w, h,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
            shown = true;
            lastWinX = origin.x;
            lastWinY = origin.y;
            lastWinW = w;
            lastWinH = h;
        }

        LARGE_INTEGER t0{}, t1{};
        QueryPerformanceCounter(&t0);

        bool dxgiHandled = false;
        if ((capMode == CAP_AUTO || capMode == CAP_DXGI) && wdaOk) {
            bool timedOut = false;
            if (dxgi.captureAndPresent(splitHwnd, origin, w, h, eye, mode, badgeBrush, badgeFont, &timedOut)) {
                dxgiHandled = true;
                paintCtx.valid = false;
                if (capMode != CAP_DXGI) {
                    capMode = CAP_DXGI;
                    if (!loggedMode) {
                        loggedMode = true;
                        logMsg("ViceMP Splitscreen: captura GPU DXGI Desktop Duplication ativa (%dx%d)", w, h);
                    }
                }
            } else {
                dxgi.releaseAll();
                if (capMode == CAP_DXGI) capMode = CAP_AUTO;
                loggedMode = false;
            }
        }

        if (!dxgiHandled && ensureOutBuffer(w, h, mode)) {
            SplitRectCalc r = calcEyeRect(w, h, eye, mode);
            bool captured = false;

            if (capMode != CAP_PRINTWINDOW && wdaOk && r.copyW > 0 && r.copyH > 0) {
                HDC desk = GetDC(nullptr);
                if (desk) {
                    BitBlt(outDC, r.dstX, r.dstY, r.copyW, r.copyH,
                           desk, origin.x + r.srcX, origin.y + r.srcY, SRCCOPY);
                    ReleaseDC(nullptr, desk);
                    if (capMode == CAP_BITBLT || hasNonBlackSampleRect(outDC, r.dstX, r.dstY, r.copyW, r.copyH)) {
                        capMode = CAP_BITBLT;
                        captured = true;
                        if (!loggedMode) {
                            loggedMode = true;
                            logMsg("ViceMP Splitscreen: captura rapida BitBlt+WDA ativa (%dx%d)", w, h);
                        }
                    }
                }
            }
            if (!captured && ensureCapBuffer(w, h)) {
                if (PrintWindow(gameHwnd, capDC, 0x00000003u) && hasNonBlackSample(capDC, w, h)) {
                    capMode = CAP_PRINTWINDOW;
                    captured = true;
                    if (r.copyW > 0 && r.copyH > 0) {
                        BitBlt(outDC, r.dstX, r.dstY, r.copyW, r.copyH,
                               capDC, r.srcX, r.srcY, SRCCOPY);
                    }
                    if (!loggedMode) {
                        loggedMode = true;
                        logMsg("ViceMP Splitscreen: captura PrintWindow ativa (%dx%d)", w, h);
                    }
                }
            }

            if (captured && r.copyW > 0 && r.copyH > 0) {
                drawGdiBadge(outDC, badgeBrush, badgeFont, r.badgeX, r.badgeY,
                             (eye == 0) ? "P1" : "P2",
                             (eye == 0) ? RGB(255, 255, 255) : RGB(56, 189, 248));
                paintCtx.outDC = outDC;
                paintCtx.w = w;
                paintCtx.h = h;
                paintCtx.valid = true;

                HDC wdc = GetDC(splitHwnd);
                if (wdc) {
                    BitBlt(wdc, r.dstX, r.dstY, r.copyW, r.copyH, outDC, r.dstX, r.dstY, SRCCOPY);
                    ReleaseDC(splitHwnd, wdc);
                }
            }
        }

        g_splitCaptureBusy.store(false);

        QueryPerformanceCounter(&t1);
        double elapsedMs = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(qpcFreq.QuadPart);
        statsTotalCapMs += elapsedMs;
        ++statsCapCount;

        uint64_t nowMs = GetTickCount64();
        if (nowMs - statsWindowStartMs >= 5000 && statsCapCount > 0) {
            const char* modeStr = (capMode == CAP_DXGI) ? "DXGI" : (capMode == CAP_BITBLT ? "BitBlt" : "PrintWindow");
            logMsg("ViceMP Splitscreen stats: gameFPS=%.1f, capAvg=%.2fms, mode=%s, settle=%d",
                   g_gameFps.load(), statsTotalCapMs / static_cast<double>(statsCapCount),
                   modeStr, g_splitSettleFrames.load());
            statsWindowStartMs = nowMs;
            statsTotalCapMs = 0.0;
            statsCapCount = 0;
        }
    }

    g_splitCaptureBusy.store(false);
    g_splitReqEye.store(-1);
    dxgi.releaseAll();
    if (splitHwnd) DestroyWindow(splitHwnd);
    freeBuffers();
    if (divBrush) DeleteObject(divBrush);
    if (badgeBrush) DeleteObject(badgeBrush);
    if (badgeFont) DeleteObject(badgeFont);
    DeleteDC(capDC);
    DeleteDC(outDC);
    UnregisterClassW(L"ViceMPSplitOverlay", hInst);
}

void startSplitThread() {
    if (g_splitThreadRun.load()) return;
    if (!g_splitEvent) g_splitEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_splitThreadRun.store(true);
    g_splitThread = new std::thread(splitThreadEntry);
}

void stopSplitThread() {
    if (!g_splitThreadRun.load() && !g_splitThread) {
        g_splitCaptureBusy.store(false);
        g_splitReqEye.store(-1);
        return;
    }
    g_splitOverlayShow.store(false);
    g_splitThreadRun.store(false);
    g_splitReqEye.store(-1);
    g_splitCaptureBusy.store(false);
    if (g_splitEvent) SetEvent(g_splitEvent);
    if (g_splitThread) {
        if (g_splitThread->joinable()) g_splitThread->join();
        delete g_splitThread;
        g_splitThread = nullptr;
    }
    if (g_splitEvent) {
        CloseHandle(g_splitEvent);
        g_splitEvent = nullptr;
    }
}

void triggerSplitCapture(int eye) {
    if (!g_splitThreadRun.load()) startSplitThread();
    g_splitCaptureBusy.store(true);
    g_splitReqEye.store(eye);
    if (g_splitEvent) SetEvent(g_splitEvent);
}

// ---------------------------------------------------------------------------
// Local Player 2 Co-op State
// ---------------------------------------------------------------------------
enum P2InputMode {
    P2_KB_WASD = 0,
    P2_KB_IJKL,
    P2_PAD2,
    P2_PAD3,
    P2_PAD4,
    P2_MODE_COUNT
};

const char* kP2ModeNames[P2_MODE_COUNT] = {
    "Teclado (WASD)",
    "Teclado (IJKL)",
    "Controle 2",
    "Controle 3",
    "Controle 4"
};

struct LocalP2State {
    bool active = false;
    Ped ped{};
    int inputMode = P2_KB_IJKL;
    bool blockP1Kb = false;

    int cam = -1;
    float camYaw = 0.0f;
    float camPitch = -8.0f;
    float cachedFootFov = 50.0f;
    bool camActive = false;
    int splitEye = 0;
    int splitFrame = 0;
    bool splitPrimed = false;

    bool sharedCamInit = false;
    Vector3 sharedCamPos{};
    Vector3 sharedLookAt{};
    float sharedCamYaw = 0.0f;

    bool wasMoving = false;
    bool prevJump = false;
    bool prevVeh = false;
    bool prevAttack = false;
    float lastDirX = 0.0f;
    float lastDirY = 0.0f;
    float lastBlend = 0.0f;
    uint64_t lastTaskMs = 0;
    uint64_t lastVehTaskMs = 0;
};

LocalP2State g_p2;

bool isEntityUsed(Entity cand, uint32_t skipRemoteId = 0) {
    if (!cand.valid()) return false;
    if (g_p2.active && g_p2.ped == cand) return true;
    for (const auto& kv : g_visuals) {
        if (skipRemoteId != 0 && kv.first == skipRemoteId) continue;
        if (kv.second.ped == cand || kv.second.veh == cand) return true;
    }
    return false;
}

void releaseRemotePed(RemoteVisual& rv) {
    if (!rv.ped.valid()) {
        rv.borrowedPed = false;
        return;
    }
    if (rv.borrowedPed) {
        if (ENTITY::DOES_ENTITY_EXIST(rv.ped)) {
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(rv.ped, FALSE);
            ENTITY::SET_ENTITY_INVINCIBLE(rv.ped, FALSE);
        }
        rv.ped = Entity{};
        rv.borrowedPed = false;
    } else {
        deleteEntitySafe(rv.ped);
    }
}

void releaseRemoteVehicle(RemoteVisual& rv) {
    if (!rv.veh.valid()) {
        rv.borrowedVeh = false;
        return;
    }
    if (rv.borrowedVeh) {
        if (ENTITY::DOES_ENTITY_EXIST(rv.veh)) {
            ENTITY::SET_ENTITY_INVINCIBLE(rv.veh, FALSE);
        }
        rv.veh = Entity{};
        rv.borrowedVeh = false;
    } else {
        deleteEntitySafe(rv.veh);
    }
}

void releaseVisualEntities(RemoteVisual& rv) {
    releaseRemotePed(rv);
    releaseRemoteVehicle(rv);
}

void cleanupAllVisuals() {
    for (auto& kv : g_visuals) {
        releaseVisualEntities(kv.second);
    }
    g_visuals.clear();
}

Ped findNearestStreetPed(const Vector3& center, float radius, Ped me) {
    if (!nativeExists(0x58807E9B3CC54789ull)) return Ped{};
    Ped cand{};
    if (PED::GET_CLOSEST_PED(center, radius, TRUE, TRUE,
                             reinterpret_cast<Any>(&cand), FALSE, TRUE, TRUE, -1) &&
        cand.valid() && ENTITY::DOES_ENTITY_EXIST(cand) && cand != me && !isEntityUsed(cand)) {
        return cand;
    }
    cand = Ped{};
    if (PED::GET_CLOSEST_PED(center, radius, FALSE, TRUE,
                             reinterpret_cast<Any>(&cand), FALSE, TRUE, FALSE, -1) &&
        cand.valid() && ENTITY::DOES_ENTITY_EXIST(cand) && cand != me && !isEntityUsed(cand)) {
        return cand;
    }
    return Ped{};
}

void configureLocalP2(Ped p2, Ped leader) {
    ENTITY::FREEZE_ENTITY_POSITION(p2, FALSE);
    ENTITY::SET_ENTITY_COLLISION(p2, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_VISIBLE(p2, TRUE);
    ENTITY::RESET_ENTITY_ALPHA(p2);
    ENTITY::SET_ENTITY_INVINCIBLE(p2, TRUE);

    // Natural animations, reactions & facial expressions
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p2, FALSE);
    PED::SET_PED_CAN_RAGDOLL(p2, TRUE);
    PED::SET_PED_FLEE_ATTRIBUTES(p2, 0, FALSE);

    if (leader.valid() && ENTITY::DOES_ENTITY_EXIST(leader)) {
        Hash rel = PED::GET_PED_RELATIONSHIP_GROUP_HASH(leader);
        PED::SET_PED_RELATIONSHIP_GROUP_HASH(p2, rel);
    }
}

void disableSplitCamera() {
    g_splitOverlayShow.store(false);
    if (g_p2.camActive) {
        if (g_p2.cam >= 0) {
            CAM::SET_CAM_ACTIVE(g_p2.cam, FALSE);
        }
        CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
        g_p2.camActive = false;
    }
    if (g_p2.cam >= 0) {
        CAM::DESTROY_CAM(g_p2.cam, FALSE);
        g_p2.cam = -1;
    }
    g_p2.splitEye = 0;
    g_p2.splitFrame = 0;
    g_p2.splitPrimed = false;
    g_p2.sharedCamInit = false;
    g_splitCaptureBusy.store(false);
}

void despawnLocalP2() {
    disableSplitCamera();
    if (g_p2.ped.valid() && ENTITY::DOES_ENTITY_EXIST(g_p2.ped)) {
        TASK::CLEAR_PED_TASKS(g_p2.ped, TRUE, TRUE);
        ENTITY::SET_ENTITY_INVINCIBLE(g_p2.ped, FALSE);
    }
    g_p2.ped = Ped{};
    g_p2.active = false;
    g_p2.wasMoving = false;
    g_p2.prevJump = false;
    g_p2.prevVeh = false;
    g_p2.prevAttack = false;
}

void teleportPedNearMe(Ped p2, Ped me, float rightOff, float fwdOff) {
    if (!p2.valid() || !ENTITY::DOES_ENTITY_EXIST(p2) || !me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    Vector3 beforePos = ENTITY::GET_ENTITY_COORDS(p2, FALSE);
    Vector3 mePos = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    float beforeDist = dist3D(mePos, beforePos);

    Vehicle p2Veh = PED::GET_VEHICLE_PED_IS_USING(p2, FALSE);
    if (p2Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p2Veh)) {
        PED::_WARP_PED_OUT_OF_VEHICLE(p2);
    }
    if (ENTITY::IS_ENTITY_ATTACHED(p2)) {
        ENTITY::DETACH_ENTITY(p2, TRUE, TRUE);
    }

    Vector3 pos = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me, makeVec(rightOff, fwdOff, 0.0f));
    STREAMING::REQUEST_COLLISION_AT_COORD(pos);
    ENTITY::FREEZE_ENTITY_POSITION(p2, FALSE);
    ENTITY::SET_ENTITY_COLLISION(p2, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_VISIBLE(p2, TRUE);
    ENTITY::RESET_ENTITY_ALPHA(p2);
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(p2, TRUE, TRUE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p2, pos, FALSE, FALSE, FALSE, -1.0f);
    ENTITY::SET_ENTITY_HEADING(p2, ENTITY::GET_ENTITY_HEADING(me));

    Vector3 afterPos = ENTITY::GET_ENTITY_COORDS(p2, FALSE);
    float afterDist = dist3D(mePos, afterPos);
    logMsg("ViceMP: teleportPedNearMe dist %.1fm -> %.1fm (target=%.1f,%.1f,%.1f)",
           beforeDist, afterDist, pos.x, pos.y, pos.z);
}

Ped acquireSecondaryProtagonist(Ped me, bool teleportIfFar) {
    Ped sec = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
    if (!sec.valid() || !ENTITY::DOES_ENTITY_EXIST(sec) || sec == me) {
        return Ped{};
    }

    Vector3 mePos = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    Vector3 secPos = ENTITY::GET_ENTITY_COORDS(sec, FALSE);
    BOOL wasVis = ENTITY::IS_ENTITY_VISIBLE(sec);

    if (PED::IS_PED_DEAD_OR_DYING(sec, TRUE)) {
        PED::RESURRECT_PED(sec);
    }

    ENTITY::FREEZE_ENTITY_POSITION(sec, FALSE);
    ENTITY::SET_ENTITY_COLLISION(sec, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_VISIBLE(sec, TRUE);
    ENTITY::RESET_ENTITY_ALPHA(sec);

    float d = dist3D(mePos, secPos);
    if (teleportIfFar && (d > 8.0f || secPos.z < -40.0f || !wasVis)) {
        teleportPedNearMe(sec, me, 0.8f, 1.8f);
    } else {
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(sec, TRUE, TRUE);
    }

    logMsg("ViceMP: Protagonista secundario obtido (dist=%.1f, z=%.1f, vis=%d, charHash=0x%X)",
           d, secPos.z, wasVis ? 1 : 0, PLAYER::VI_GET_PLAYER_CHARACTER_HASH(0));
    return sec;
}

bool spawnLocalP2() {
    despawnLocalP2();

    Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        showNotification("ViceMP: Entre no mapa antes de ativar o Jogador 2");
        return false;
    }

    Ped p2 = acquireSecondaryProtagonist(me, true);
    if (!p2.valid()) {
        showNotification("ViceMP: O outro protagonista (Jason/Lucia) nao esta disponivel agora");
        logMsg("ViceMP: spawnLocalP2 falhou (VI_GET_SECONDARY_PLAYER_PED indisponivel)");
        return false;
    }

    configureLocalP2(p2, me);
    g_p2.ped = p2;
    g_p2.active = true;
    g_p2.camYaw = ENTITY::GET_ENTITY_HEADING(p2);
    g_p2.camPitch = -8.0f;
    g_p2.wasMoving = false;
    g_p2.lastTaskMs = 0;
    g_p2.lastVehTaskMs = 0;

    showNotification((std::string("Jogador 2 ativo: Jason/Lucia (") + kP2ModeNames[g_p2.inputMode] + ")").c_str());
    logMsg("ViceMP: Jogador 2 ativado (mode=%s, secundario real)", kP2ModeNames[g_p2.inputMode]);
    return true;
}

void giveWeaponsToP2() {
    if (!g_p2.active || !g_p2.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(g_p2.ped)) {
        showNotification("ViceMP: Ative o Jogador 2 primeiro");
        return;
    }
    WEAPON::_GIVE_WEAPON_COLLECTION_TO_PED(g_p2.ped, joaat("LOADOUT_CHEAT_BASIC_WEAPONS"), joaat("loadout"));
    WEAPON::SET_PED_INFINITE_AMMO_CLIP(g_p2.ped, TRUE);
    showNotification("ViceMP: Armas entregues ao Jogador 2!");
}

void bringP2ToMe() {
    Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    if (!g_p2.active) {
        if (!spawnLocalP2()) return;
    }
    if (!g_p2.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(g_p2.ped)) {
        Ped sec = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
        if (!sec.valid() || !ENTITY::DOES_ENTITY_EXIST(sec) || sec == me) {
            showNotification("ViceMP: O outro protagonista (Jason/Lucia) nao esta disponivel agora");
            return;
        }
        configureLocalP2(sec, me);
        g_p2.ped = sec;
    }
    teleportPedNearMe(g_p2.ped, me, 0.8f, 1.8f);
    g_p2.wasMoving = false;
    g_p2.camYaw = ENTITY::GET_ENTITY_HEADING(g_p2.ped);
    showNotification("ViceMP: Jogador 2 trazido para perto");
}

void toggleP2InMyVehicle() {
    if (!g_p2.active || !g_p2.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(g_p2.ped)) {
        showNotification("ViceMP: Ative o Jogador 2 primeiro");
        return;
    }
    Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;

    Vehicle p2Veh = PED::GET_VEHICLE_PED_IS_USING(g_p2.ped, FALSE);
    if (p2Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p2Veh)) {
        TASK::TASK_LEAVE_VEHICLE(g_p2.ped, p2Veh, 0, Entity{}, 0, 0);
        showNotification("ViceMP: Jogador 2 saindo do veiculo");
        return;
    }

    Vehicle myVeh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    if (!myVeh.valid() || !ENTITY::DOES_ENTITY_EXIST(myVeh)) {
        showNotification("ViceMP: Voce precisa estar em um veiculo");
        return;
    }
    for (int s = 0; s <= 2; ++s) {
        if (VEHICLE::IS_VEHICLE_SEAT_FREE(myVeh, s)) {
            TASK::TASK_ENTER_VEHICLE(g_p2.ped, myVeh, 10000, s, 2.0f, 1);
            showNotification("ViceMP: Jogador 2 entrando no seu carro");
            return;
        }
    }
    showNotification("ViceMP: Sem assento livre no seu veiculo");
}

struct P2Input {
    float moveX = 0.0f;
    float moveY = 0.0f;
    float camYawDelta = 0.0f;
    float camPitchDelta = 0.0f;
    float throttle = 0.0f;
    float brake = 0.0f;
    bool sprint = false;
    bool jumpEdge = false;
    bool vehEdge = false;
    bool attackEdge = false;
};

P2Input readP2Input(bool focused) {
    P2Input in{};
    if (!focused || g_menuOpen.load()) {
        g_p2.prevJump = false;
        g_p2.prevVeh = false;
        g_p2.prevAttack = false;
        return in;
    }

    bool jumpNow = false;
    bool vehNow = false;
    bool attackNow = false;

    if (g_p2.inputMode == P2_KB_WASD) {
        if (g_keyDown['W'].load()) in.moveY += 1.0f;
        if (g_keyDown['S'].load()) in.moveY -= 1.0f;
        if (g_keyDown['D'].load()) in.moveX += 1.0f;
        if (g_keyDown['A'].load()) in.moveX -= 1.0f;
        if (g_keyDown['Q'].load()) in.camYawDelta -= 1.0f;
        if (g_keyDown['R'].load()) in.camYawDelta += 1.0f;
        in.sprint = g_keyDown[VK_LSHIFT].load() || g_keyDown[VK_SHIFT].load();
        jumpNow = g_keyDown[VK_SPACE].load();
        vehNow = g_keyDown['F'].load();
        attackNow = g_keyDown['E'].load();
        in.throttle = in.moveY > 0.0f ? in.moveY : 0.0f;
        in.brake = in.moveY < 0.0f ? -in.moveY : 0.0f;
    } else if (g_p2.inputMode == P2_KB_IJKL) {
        if (g_keyDown['I'].load()) in.moveY += 1.0f;
        if (g_keyDown['K'].load()) in.moveY -= 1.0f;
        if (g_keyDown['L'].load()) in.moveX += 1.0f;
        if (g_keyDown['J'].load()) in.moveX -= 1.0f;
        if (g_keyDown[VK_OEM_COMMA].load()) in.camYawDelta -= 1.0f;
        if (g_keyDown[VK_OEM_PERIOD].load()) in.camYawDelta += 1.0f;
        in.sprint = g_keyDown[VK_RSHIFT].load() || g_keyDown['H'].load();
        jumpNow = g_keyDown['N'].load() || g_keyDown[VK_RCONTROL].load();
        vehNow = g_keyDown['O'].load();
        attackNow = g_keyDown['U'].load();
        in.throttle = in.moveY > 0.0f ? in.moveY : 0.0f;
        in.brake = in.moveY < 0.0f ? -in.moveY : 0.0f;
    } else {
        DWORD slot = static_cast<DWORD>(g_p2.inputMode - P2_PAD2 + 1);
        XINPUT_STATE st{};
        if (readPad(slot, &st)) {
            auto normAxis = [](SHORT v) -> float {
                float f = static_cast<float>(v) / 32767.0f;
                if (std::fabs(f) < 0.22f) return 0.0f;
                return std::clamp(f, -1.0f, 1.0f);
            };
            in.moveX = normAxis(st.Gamepad.sThumbLX);
            in.moveY = normAxis(st.Gamepad.sThumbLY);
            in.camYawDelta = -normAxis(st.Gamepad.sThumbRX);
            in.camPitchDelta = normAxis(st.Gamepad.sThumbRY);
            in.throttle = static_cast<float>(st.Gamepad.bRightTrigger) / 255.0f;
            in.brake = static_cast<float>(st.Gamepad.bLeftTrigger) / 255.0f;
            WORD b = st.Gamepad.wButtons;
            in.sprint = (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_LEFT_SHOULDER)) != 0;
            jumpNow = (b & XINPUT_GAMEPAD_X) != 0;
            vehNow = (b & XINPUT_GAMEPAD_Y) != 0;
            attackNow = (b & XINPUT_GAMEPAD_B) != 0 || st.Gamepad.bRightTrigger > 100;
        }
    }

    in.jumpEdge = jumpNow && !g_p2.prevJump;
    in.vehEdge = vehNow && !g_p2.prevVeh;
    in.attackEdge = attackNow && !g_p2.prevAttack;
    g_p2.prevJump = jumpNow;
    g_p2.prevVeh = vehNow;
    g_p2.prevAttack = attackNow;
    return in;
}

void updateP2Camera(float dt, Ped p2, const P2Input& in) {
    if (g_p2.cam < 0) {
        g_p2.cam = CAM::CREATE_CAMERA(joaat("DEFAULT_SCRIPTED_CAMERA"), TRUE);
        if (g_p2.cam < 0) return;
        CAM::SET_CAM_FOV(g_p2.cam, g_p2.cachedFootFov);
        CAM::SET_CAM_MOTION_BLUR_STRENGTH(g_p2.cam, 0.0f);
        CAM::ALLOW_MOTION_BLUR_DECAY(g_p2.cam, FALSE);
        g_p2.camYaw = ENTITY::GET_ENTITY_HEADING(p2);
        g_p2.camPitch = -8.0f;
    }

    g_p2.camYaw = std::fmod(g_p2.camYaw + in.camYawDelta * 120.0f * dt + 360.0f, 360.0f);
    g_p2.camPitch = std::clamp(g_p2.camPitch + in.camPitchDelta * 75.0f * dt, -30.0f, 20.0f);

    Vehicle p2Veh = PED::GET_VEHICLE_PED_IS_USING(p2, FALSE);
    bool inVeh = p2Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p2Veh);
    Entity target = inVeh ? p2Veh : p2;

    if (std::fabs(in.camYawDelta) < 0.05f && (inVeh || g_p2.wasMoving)) {
        float h = ENTITY::GET_ENTITY_HEADING(target);
        g_p2.camYaw = lerpAngle(g_p2.camYaw, h, (std::min)(1.0f, dt * 2.2f));
    }

    float targetFov = inVeh ? 56.0f : g_p2.cachedFootFov;
    float dist = inVeh ? 4.8f : 2.45f;
    float rightOff = inVeh ? 0.0f : 0.35f;
    float pivotZ = inVeh ? 0.65f : 0.45f;

    float yawRad = g_p2.camYaw * kDegToRad;
    float pitchRad = g_p2.camPitch * kDegToRad;
    float horiz = dist * std::cos(pitchRad);
    float rightX = std::cos(yawRad);
    float rightY = std::sin(yawRad);

    Vector3 tpos = ENTITY::GET_ENTITY_COORDS(target, FALSE);
    Vector3 pivot = makeVec(tpos.x + rightX * rightOff,
                            tpos.y + rightY * rightOff,
                            tpos.z + pivotZ);
    Vector3 camPos = makeVec(pivot.x + std::sin(yawRad) * horiz,
                             pivot.y - std::cos(yawRad) * horiz,
                             pivot.z - std::sin(pitchRad) * dist);
    if (camPos.z < tpos.z + 0.20f) camPos.z = tpos.z + 0.20f;

    CAM::SET_CAM_FOV(g_p2.cam, targetFov);
    CAM::SET_CAM_COORD(g_p2.cam, camPos, FALSE);
    CAM::POINT_CAM_AT_COORD(g_p2.cam, pivot);
}

void updateSharedCoopCamera(float dt, Ped me, Ped p2, bool focused) {
    if (g_menuOpen.load() || !focused || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) {
        if (g_p2.camActive) {
            if (g_p2.cam >= 0) CAM::SET_CAM_ACTIVE(g_p2.cam, FALSE);
            CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
            g_p2.camActive = false;
        }
        g_p2.sharedCamInit = false;
        return;
    }

    Vehicle myVeh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    Vehicle p2Veh = PED::GET_VEHICLE_PED_IS_USING(p2, FALSE);
    bool p1InVeh = myVeh.valid() && ENTITY::DOES_ENTITY_EXIST(myVeh);
    bool p2InVeh = p2Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p2Veh);

    if (p1InVeh && p2InVeh && myVeh == p2Veh) {
        if (g_p2.camActive) {
            if (g_p2.cam >= 0) CAM::SET_CAM_ACTIVE(g_p2.cam, FALSE);
            CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
            g_p2.camActive = false;
        }
        g_p2.sharedCamInit = false;
        return;
    }

    if (g_p2.cam < 0) {
        g_p2.cam = CAM::CREATE_CAMERA(joaat("DEFAULT_SCRIPTED_CAMERA"), TRUE);
        if (g_p2.cam < 0) return;
        CAM::SET_CAM_FOV(g_p2.cam, 55.0f);
        CAM::SET_CAM_MOTION_BLUR_STRENGTH(g_p2.cam, 0.0f);
        CAM::ALLOW_MOTION_BLUR_DECAY(g_p2.cam, FALSE);
    }

    Vector3 p1Pos = ENTITY::GET_ENTITY_COORDS(p1InVeh ? myVeh : me, FALSE);
    Vector3 p2Pos = ENTITY::GET_ENTITY_COORDS(p2InVeh ? p2Veh : p2, FALSE);
    Vector3 mid = makeVec((p1Pos.x + p2Pos.x) * 0.5f,
                          (p1Pos.y + p2Pos.y) * 0.5f,
                          (p1Pos.z + p2Pos.z) * 0.5f + 0.55f);
    float sep = dist3D(p1Pos, p2Pos);

    float gpYaw = CAM::GET_GAMEPLAY_CAM_ROT(2).z;
    if (!g_p2.sharedCamInit) {
        g_p2.sharedCamYaw = gpYaw;
    } else {
        g_p2.sharedCamYaw = lerpAngle(g_p2.sharedCamYaw, gpYaw, (std::min)(1.0f, dt * 6.0f));
    }

    float dist = std::clamp(3.4f + sep * 0.85f, 3.4f, 18.0f);
    float height = std::clamp(1.1f + sep * 0.35f, 1.1f, 8.5f);
    float yawRad = g_p2.sharedCamYaw * kDegToRad;
    Vector3 desiredPos = makeVec(mid.x + std::sin(yawRad) * dist,
                                 mid.y - std::cos(yawRad) * dist,
                                 mid.z + height);
    float minZ = (std::min)(p1Pos.z, p2Pos.z) + 0.6f;
    if (desiredPos.z < minZ) desiredPos.z = minZ;

    if (!g_p2.sharedCamInit) {
        g_p2.sharedCamPos = desiredPos;
        g_p2.sharedLookAt = mid;
        g_p2.sharedCamInit = true;
    } else {
        float s = (std::min)(1.0f, dt * 8.0f);
        g_p2.sharedCamPos = lerpVec(g_p2.sharedCamPos, desiredPos, s);
        g_p2.sharedLookAt = lerpVec(g_p2.sharedLookAt, mid, s);
    }

    CAM::SET_CAM_FOV(g_p2.cam, 55.0f);
    CAM::SET_CAM_COORD(g_p2.cam, g_p2.sharedCamPos, FALSE);
    CAM::POINT_CAM_AT_COORD(g_p2.cam, g_p2.sharedLookAt);

    if (!g_p2.camActive) {
        CAM::SET_CAM_ACTIVE(g_p2.cam, TRUE);
        CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
        g_p2.camActive = true;
    }
}

void updateLocalP2(float dt, bool focused) {
    if (!g_p2.active) return;

    Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;

    if (!g_p2.camActive && g_p2.splitEye == 0 &&
        !CAM::IS_FIRST_PERSON_CAMERA_ACTIVE(FALSE, FALSE, FALSE) &&
        !CAM::IS_AIM_CAM_ACTIVE() && !CAM::IS_CINEMATIC_CAM_RENDERING()) {
        float gpFov = CAM::GET_GAMEPLAY_CAM_FOV();
        if (gpFov >= 44.0f && gpFov <= 58.0f) {
            g_p2.cachedFootFov = std::clamp(gpFov, 46.0f, 56.0f);
        }
    }

    if (STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) {
        return;
    }

    if (g_p2.ped == me) {
        Ped newSec = acquireSecondaryProtagonist(me, false);
        if (newSec.valid()) {
            configureLocalP2(newSec, me);
            g_p2.ped = newSec;
            g_p2.wasMoving = false;
            showNotification("ViceMP: Jogador 2 trocou para o outro protagonista");
        } else {
            despawnLocalP2();
            return;
        }
    }

    if (!g_p2.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(g_p2.ped)) {
        disableSplitCamera();
        g_p2.active = false;
        showNotification("ViceMP: Jogador 2 removido do mapa");
        return;
    }

    if (!g_menuOpen.load() && g_p2.blockP1Kb && focused) {
        blockGameInput(VH_BLOCK_KEYBOARD);
    }

    P2Input in = readP2Input(focused);
    uint64_t tNow = GetTickCount64();
    Ped p2 = g_p2.ped;
    int screenMode = g_splitMode.load();

    if (isSplitOverlayMode(screenMode)) {
        updateP2Camera(dt, p2, in);
    } else if (screenMode == SPLIT_SHARED_CAM) {
        updateSharedCoopCamera(dt, me, p2, focused);
    }

    Vehicle p2Veh = PED::GET_VEHICLE_PED_IS_USING(p2, FALSE);
    if (p2Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p2Veh)) {
        if (in.vehEdge) {
            TASK::TASK_LEAVE_VEHICLE(p2, p2Veh, 0, Entity{}, 0, 0);
            g_p2.wasMoving = false;
            return;
        }

        Entity driver = VEHICLE::GET_PED_IN_VEHICLE_SEAT(p2Veh, -1);
        if (driver == p2 && (tNow - g_p2.lastVehTaskMs >= 100)) {
            int action = 0;
            if (in.throttle > 0.2f) {
                if (in.moveX < -0.25f) action = 7;
                else if (in.moveX > 0.25f) action = 8;
                else action = 9;
            } else if (in.brake > 0.2f) {
                if (in.moveX < -0.25f) action = 13;
                else if (in.moveX > 0.25f) action = 14;
                else action = 28;
            } else if (ENTITY::GET_ENTITY_SPEED(p2Veh) > 0.8f) {
                action = 27;
            }
            if (action != 0) {
                g_p2.lastVehTaskMs = tNow;
                TASK::TASK_VEHICLE_TEMP_ACTION(p2, p2Veh, action, 180);
            }
        }
        return;
    }

    Vector3 p2Pos = ENTITY::GET_ENTITY_COORDS(p2, FALSE);

    if (in.vehEdge) {
        Vehicle myVeh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
        if (myVeh.valid() && ENTITY::DOES_ENTITY_EXIST(myVeh) &&
            dist3D(p2Pos, ENTITY::GET_ENTITY_COORDS(myVeh, FALSE)) < 25.0f) {
            for (int s = 0; s <= 2; ++s) {
                if (VEHICLE::IS_VEHICLE_SEAT_FREE(myVeh, s)) {
                    TASK::TASK_ENTER_VEHICLE(p2, myVeh, 10000, s, 2.0f, 1);
                    g_p2.wasMoving = false;
                    return;
                }
            }
        }
        Vehicle nearestVeh = VEHICLE::GET_CLOSEST_VEHICLE(p2Pos, 20.0f, 0, 70);
        if (nearestVeh.valid() && ENTITY::DOES_ENTITY_EXIST(nearestVeh)) {
            TASK::TASK_ENTER_VEHICLE(p2, nearestVeh, 10000, -1, 2.0f, 1);
            g_p2.wasMoving = false;
            return;
        }
    }

    if (in.attackEdge) {
        Ped target = findNearestStreetPed(p2Pos, 25.0f, me);
        if (target.valid() && target != p2) {
            TASK::TASK_COMBAT_PED(p2, target, 0, 0, 16, 0);
            g_p2.wasMoving = false;
            return;
        }
    }

    if (in.jumpEdge) {
        TASK::TASK_JUMP(p2, FALSE);
        return;
    }

    float mag = std::sqrt(in.moveX * in.moveX + in.moveY * in.moveY);
    if (mag > 0.15f) {
        int curScreenMode = g_splitMode.load();
        float yawDeg = CAM::GET_GAMEPLAY_CAM_ROT(2).z;
        if (isSplitOverlayMode(curScreenMode) && g_p2.cam >= 0) {
            yawDeg = g_p2.camYaw;
        } else if (curScreenMode == SPLIT_SHARED_CAM && g_p2.camActive) {
            yawDeg = g_p2.sharedCamYaw;
        }
        float yaw = yawDeg * kDegToRad;
        float fwdX = -std::sin(yaw);
        float fwdY = std::cos(yaw);
        float rightX = std::cos(yaw);
        float rightY = std::sin(yaw);

        float worldX = fwdX * in.moveY + rightX * in.moveX;
        float worldY = fwdY * in.moveY + rightY * in.moveX;
        float norm = std::sqrt(worldX * worldX + worldY * worldY);
        if (norm > 0.001f) {
            worldX /= norm;
            worldY /= norm;
        }

        float blend = in.sprint ? 3.0f : (mag > 0.65f ? 2.0f : 1.0f);
        float dot = worldX * g_p2.lastDirX + worldY * g_p2.lastDirY;
        bool dirChanged = !g_p2.wasMoving || dot < 0.94f || std::fabs(blend - g_p2.lastBlend) > 0.4f;

        if (dirChanged || (tNow - g_p2.lastTaskMs >= 140)) {
            Vector3 dest = makeVec(p2Pos.x + worldX * 6.0f, p2Pos.y + worldY * 6.0f, p2Pos.z);
            TASK::TASK_GO_TO_COORD_ANY_MEANS(p2, dest, blend, Entity{}, FALSE, 0, 0.0f);
            g_p2.lastDirX = worldX;
            g_p2.lastDirY = worldY;
            g_p2.lastBlend = blend;
            g_p2.lastTaskMs = tNow;
        }
        g_p2.wasMoving = true;
    } else if (g_p2.wasMoving) {
        TASK::CLEAR_PED_TASKS(p2, TRUE, TRUE);
        g_p2.wasMoving = false;
    }
}

void updateSplitscreen(bool focused, bool playerReady) {
    int mode = g_splitMode.load();
    if (mode == SPLIT_SHARED_CAM) {
        g_splitOverlayShow.store(false);
        g_splitCaptureBusy.store(false);
        g_p2.splitPrimed = false;
        return;
    }

    if (!isSplitOverlayMode(mode) || !g_p2.active || !playerReady || !g_p2.ped.valid() ||
        !ENTITY::DOES_ENTITY_EXIST(g_p2.ped) || !focused ||
        STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) {
        g_splitOverlayShow.store(false);
        if (g_p2.camActive) {
            if (g_p2.cam >= 0) {
                CAM::SET_CAM_ACTIVE(g_p2.cam, FALSE);
            }
            CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
            g_p2.camActive = false;
        }
        if (!isSplitOverlayMode(mode) && g_p2.cam >= 0) {
            CAM::DESTROY_CAM(g_p2.cam, FALSE);
            g_p2.cam = -1;
        }
        g_p2.splitEye = 0;
        g_p2.splitFrame = 0;
        g_p2.splitPrimed = false;
        g_splitCaptureBusy.store(false);
        return;
    }

    if (g_menuOpen.load()) {
        g_splitOverlayShow.store(false);
        if (g_p2.camActive) {
            if (g_p2.cam >= 0) {
                CAM::SET_CAM_ACTIVE(g_p2.cam, FALSE);
            }
            CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
            g_p2.camActive = false;
        }
        g_p2.splitEye = 0;
        g_p2.splitFrame = 0;
        g_p2.splitPrimed = false;
        g_splitCaptureBusy.store(false);
        return;
    }

    g_splitOverlayShow.store(true);

    int settle = std::clamp(g_splitSettleFrames.load(), 1, 4);
    if (settle == 1) {
        if (g_p2.splitPrimed && !g_splitCaptureBusy.load()) {
            triggerSplitCapture(g_p2.splitEye ^ 1);
        }
        if (g_p2.splitEye == 0) {
            if (g_p2.camActive) {
                if (g_p2.cam >= 0) {
                    CAM::SET_CAM_ACTIVE(g_p2.cam, FALSE);
                }
                CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
                g_p2.camActive = false;
            }
        } else if (g_p2.cam >= 0) {
            CAM::SET_CAM_ACTIVE(g_p2.cam, TRUE);
            CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
            g_p2.camActive = true;
        }
        g_p2.splitPrimed = true;
        g_p2.splitEye ^= 1;
        g_p2.splitFrame = 0;
        return;
    }

    g_p2.splitPrimed = false;
    if (g_p2.splitFrame == 0) {
        if (g_p2.splitEye == 0) {
            if (g_p2.camActive) {
                if (g_p2.cam >= 0) {
                    CAM::SET_CAM_ACTIVE(g_p2.cam, FALSE);
                }
                CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
                g_p2.camActive = false;
            }
        } else if (g_p2.cam >= 0) {
            CAM::SET_CAM_ACTIVE(g_p2.cam, TRUE);
            CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
            g_p2.camActive = true;
        }
    }

    if (g_p2.splitFrame >= settle - 1) {
        if (!g_splitCaptureBusy.load()) {
            triggerSplitCapture(g_p2.splitEye);
        }
        g_p2.splitEye ^= 1;
        g_p2.splitFrame = 0;
    } else {
        ++g_p2.splitFrame;
    }
}

// ---------------------------------------------------------------------------
// Local State Capture & Remote Online Sync
// ---------------------------------------------------------------------------
void captureLocalState(float dt, Vector3& outPos) {
    Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        std::lock_guard<std::mutex> lk(g_localMutex);
        g_localSnap.valid = false;
        return;
    }

    static bool hasPrevPos = false;
    static Vector3 prevPos{};

    Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    bool inVeh = v.valid() && ENTITY::DOES_ENTITY_EXIST(v);
    Entity active = inVeh ? v : me;

    Vector3 pos = ENTITY::GET_ENTITY_COORDS(active, FALSE);
    Vector3 rot = ENTITY::GET_ENTITY_ROTATION(active, 2);
    float heading = ENTITY::GET_ENTITY_HEADING(active);
    float speed = ENTITY::GET_ENTITY_SPEED(active);
    outPos = pos;

    Vector3 vel{};
    if (hasPrevPos && dt > 0.001f) {
        vel.x = (pos.x - prevPos.x) / dt;
        vel.y = (pos.y - prevPos.y) / dt;
        vel.z = (pos.z - prevPos.z) / dt;
    }
    prevPos = pos;
    hasPrevPos = true;

    dmp::PktState st{};
    st.pedModelKey = getEntityModel64(me);
    if (st.pedModelKey == 0) st.pedModelKey = dmp::kDefaultPedModelKey;

    uint16_t flags = 0;
    int8_t seatIdx = -1;
    if (inVeh) {
        flags |= dmp::FLAG_IN_VEHICLE;
        st.vehModelKey = getEntityModel64(v);
        for (int s = -1; s <= 6; ++s) {
            Entity occ = VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, s);
            if (occ == me) {
                seatIdx = static_cast<int8_t>(s);
                break;
            }
        }
    }

    if (TASK::IS_PED_WALKING(me)) flags |= dmp::FLAG_WALKING;
    if (TASK::IS_PED_RUNNING(me)) flags |= dmp::FLAG_RUNNING;
    if (TASK::IS_PED_SPRINTING(me)) flags |= dmp::FLAG_SPRINTING;
    if (PED::IS_PED_JUMPING(me)) flags |= dmp::FLAG_JUMPING;
    if (PED::IS_PED_SHOOTING(me)) flags |= dmp::FLAG_SHOOTING;
    if (PED::IS_PED_DEAD_OR_DYING(me, TRUE)) flags |= dmp::FLAG_DEAD;

    st.flags = flags;
    st.pos[0] = pos.x;
    st.pos[1] = pos.y;
    st.pos[2] = pos.z;
    st.rot[0] = rot.x;
    st.rot[1] = rot.y;
    st.rot[2] = rot.z;
    st.vel[0] = vel.x;
    st.vel[1] = vel.y;
    st.vel[2] = vel.z;
    st.heading = heading;
    st.speed = speed;
    st.seatIndex = seatIdx;
    st.health = static_cast<int16_t>(ENTITY::GET_ENTITY_HEALTH(me));
    st.clockHour = static_cast<uint8_t>(CLOCK::GET_CLOCK_HOURS() & 0xFF);
    st.clockMinute = static_cast<uint8_t>(CLOCK::GET_CLOCK_MINUTES() & 0xFF);

    std::lock_guard<std::mutex> lk(g_localMutex);
    g_localSnap.valid = true;
    g_localSnap.state = st;
}

void syncRemoteEntities(float dt, const Vector3& localPos) {
    std::vector<RemoteNetState> snapshots;
    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        snapshots.reserve(g_remotes.size());
        for (const auto& kv : g_remotes) {
            snapshots.push_back(kv.second);
        }
    }

    for (auto it = g_visuals.begin(); it != g_visuals.end();) {
        bool stillPresent = false;
        for (const auto& s : snapshots) {
            if (s.playerId == it->first) {
                stillPresent = true;
                break;
            }
        }
        if (!stillPresent) {
            releaseVisualEntities(it->second);
            it = g_visuals.erase(it);
        } else {
            ++it;
        }
    }

    Ped me = PLAYER::PLAYER_PED_ID();
    Vehicle myVeh = (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) ? PED::GET_VEHICLE_PED_IS_USING(me, FALSE) : Entity{};
    uint64_t tNow = GetTickCount64();
    float alpha = (std::min)(1.0f, dt * 15.0f);

    for (const auto& net : snapshots) {
        if (!net.hasState) continue;

        auto& rv = g_visuals[net.playerId];
        rv.playerId = net.playerId;
        rv.name = net.name;

        const dmp::PktState& st = net.state;
        Vector3 targetPos = makeVec(st.pos[0], st.pos[1], st.pos[2]);
        Vector3 targetRot = makeVec(st.rot[0], st.rot[1], st.rot[2]);
        Vector3 targetVel = makeVec(st.vel[0], st.vel[1], st.vel[2]);

        float ageSec = (tNow >= net.lastPacketMs)
                           ? (std::min)(0.12f, static_cast<float>(tNow - net.lastPacketMs) / 1000.0f)
                           : 0.0f;
        targetPos.x += targetVel.x * ageSec;
        targetPos.y += targetVel.y * ageSec;
        targetPos.z += targetVel.z * ageSec;

        float distToLocal = dist3D(localPos, targetPos);
        if (distToLocal > kMaxSpawnDistance) {
            releaseVisualEntities(rv);
            rv.hasInterp = false;
            continue;
        }

        uint64_t wantedPedModel = st.pedModelKey ? st.pedModelKey : dmp::kDefaultPedModelKey;
        if (!rv.borrowedPed && rv.ped.valid() && ENTITY::DOES_ENTITY_EXIST(rv.ped) && rv.pedModelKey != wantedPedModel) {
            releaseRemotePed(rv);
        }

        if (!rv.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(rv.ped)) {
            if (tNow - rv.lastPedAttemptMs >= kSpawnCooldownMs) {
                rv.lastPedAttemptMs = tNow;
                Ped newPed{};
                uint64_t usedModel = wantedPedModel;
                BOOL ok = spawnPed(usedModel, targetPos, st.heading, &newPed);
                if ((!ok || !newPed.valid()) && usedModel != dmp::kDefaultPedModelKey) {
                    usedModel = dmp::kDefaultPedModelKey;
                    newPed = Ped{};
                    ok = spawnPed(usedModel, targetPos, st.heading, &newPed);
                }
                if (ok && newPed.valid()) {
                    rv.ped = newPed;
                    rv.borrowedPed = false;
                    rv.pedModelKey = wantedPedModel;
                    configureRemotePed(rv.ped);
                    rv.interpPos = targetPos;
                    rv.interpRot = targetRot;
                    rv.interpHeading = st.heading;
                    rv.hasInterp = true;
                } else {
                    Ped fb = findNearestStreetPed(localPos, 80.0f, me);
                    if (fb.valid()) {
                        rv.ped = fb;
                        rv.borrowedPed = true;
                        rv.pedModelKey = wantedPedModel;
                        configureRemotePed(rv.ped);
                        TASK::CLEAR_PED_TASKS_IMMEDIATELY(rv.ped, TRUE, TRUE);
                        ENTITY::SET_ENTITY_COORDS(rv.ped, makeVec(targetPos.x, targetPos.y, targetPos.z - 0.9f),
                                                FALSE, FALSE, FALSE, FALSE, -1.0f);
                        rv.interpPos = targetPos;
                        rv.interpRot = targetRot;
                        rv.interpHeading = st.heading;
                        rv.hasInterp = true;
                    }
                }
            }
            if (!rv.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(rv.ped)) continue;
        }

        bool inVeh = (st.flags & dmp::FLAG_IN_VEHICLE) != 0 && st.vehModelKey != 0;
        if (inVeh) {
            if (!rv.borrowedVeh && rv.veh.valid() && ENTITY::DOES_ENTITY_EXIST(rv.veh) &&
                rv.vehModelKey != st.vehModelKey) {
                releaseRemoteVehicle(rv);
            }
            if (!rv.veh.valid() || !ENTITY::DOES_ENTITY_EXIST(rv.veh)) {
                if (tNow - rv.lastVehAttemptMs >= kSpawnCooldownMs) {
                    rv.lastVehAttemptMs = tNow;
                    Vehicle newVeh{};
                    if (spawnVehicle(st.vehModelKey, targetPos, st.heading, &newVeh) && newVeh.valid()) {
                        rv.veh = newVeh;
                        rv.borrowedVeh = false;
                        rv.vehModelKey = st.vehModelKey;
                        configureRemoteVehicle(rv.veh);
                        rv.lastSeat = -99;
                    } else {
                        Vehicle candVeh = VEHICLE::GET_CLOSEST_VEHICLE(localPos, 80.0f, 0, 70);
                        if (candVeh.valid() && ENTITY::DOES_ENTITY_EXIST(candVeh) && candVeh != myVeh &&
                            !isEntityUsed(candVeh, net.playerId)) {
                            rv.veh = candVeh;
                            rv.borrowedVeh = true;
                            rv.vehModelKey = st.vehModelKey;
                            configureRemoteVehicle(rv.veh);
                            rv.lastSeat = -99;
                        }
                    }
                }
            }
        } else {
            if (rv.veh.valid()) {
                if (ENTITY::DOES_ENTITY_EXIST(rv.ped)) {
                    TASK::CLEAR_PED_TASKS_IMMEDIATELY(rv.ped, TRUE, TRUE);
                }
                releaseRemoteVehicle(rv);
                rv.vehModelKey = 0;
                rv.lastSeat = -1;
            }
        }

        if (!rv.hasInterp || dist3D(rv.interpPos, targetPos) > kSnapDistance) {
            rv.interpPos = targetPos;
            rv.interpRot = targetRot;
            rv.interpHeading = st.heading;
            rv.hasInterp = true;
        } else {
            rv.interpPos = lerpVec(rv.interpPos, targetPos, alpha);
            rv.interpRot.x = lerpAngle(rv.interpRot.x, targetRot.x, alpha);
            rv.interpRot.y = lerpAngle(rv.interpRot.y, targetRot.y, alpha);
            rv.interpRot.z = lerpAngle(rv.interpRot.z, targetRot.z, alpha);
            rv.interpHeading = lerpAngle(rv.interpHeading, st.heading, alpha);
        }

        if (inVeh && rv.veh.valid() && ENTITY::DOES_ENTITY_EXIST(rv.veh)) {
            Vehicle curVeh = PED::GET_VEHICLE_PED_IS_USING(rv.ped, FALSE);
            if (curVeh != rv.veh || rv.lastSeat != st.seatIndex) {
                PED::SET_PED_INTO_VEHICLE(rv.ped, rv.veh, st.seatIndex);
                rv.lastSeat = st.seatIndex;
            }
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(rv.veh, rv.interpPos, FALSE, FALSE, FALSE, -1.0f);
            ENTITY::SET_ENTITY_ROTATION(rv.veh, rv.interpRot, 2, TRUE);
            ENTITY::SET_ENTITY_VELOCITY(rv.veh, targetVel);
        } else if (ENTITY::DOES_ENTITY_EXIST(rv.ped)) {
            ENTITY::SET_ENTITY_COORDS(rv.ped, makeVec(rv.interpPos.x, rv.interpPos.y, rv.interpPos.z - 0.9f),
                                    FALSE, FALSE, FALSE, FALSE, -1.0f);
            ENTITY::SET_ENTITY_HEADING(rv.ped, rv.interpHeading);
            ENTITY::SET_ENTITY_VELOCITY(rv.ped, targetVel);
        }
    }
}

void syncClockIfNeeded() {
    if (!g_cfg.syncClock) return;
    static uint64_t lastSyncMs = 0;
    uint64_t tNow = GetTickCount64();
    if (tNow - lastSyncMs < 5000) return;
    lastSyncMs = tNow;

    bool apply = false;
    uint8_t h = 12, m = 0;
    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        if (g_welcomeReceived && g_hasServerClock && !g_remotes.empty()) {
            apply = true;
            h = g_serverHour;
            m = g_serverMinute;
        }
    }
    if (!apply) return;

    int curTotal = CLOCK::GET_CLOCK_HOURS() * 60 + CLOCK::GET_CLOCK_MINUTES();
    int srvTotal = static_cast<int>(h) * 60 + static_cast<int>(m);
    int diff = std::abs(curTotal - srvTotal);
    if (diff > 2 && diff < (24 * 60 - 2)) {
        CLOCK::SET_CLOCK_TIME(h, m, 0, FALSE);
    }
}

// ---------------------------------------------------------------------------
// GTA Online-Style Map Events & Checkpoints
// ---------------------------------------------------------------------------
enum LocalEvtPreset {
    PRESET_RACE_POINT = 0,
    PRESET_RACE_CIRCUIT = 1,
    PRESET_KING_HILL = 2,
    PRESET_TOP_SPEED = 3,
    PRESET_COUNT
};

const char* kEventPresetNames[PRESET_COUNT] = {
    "Corrida Rua (5 CP)",
    "Corrida Circuito (2V)",
    "Rei da Area (60s)",
    "Velocidade Max (45s)"
};

struct ClientEventState {
    int selectedPreset = PRESET_RACE_POINT;

    bool soloOffline = false;
    uint32_t eventId = 0;
    uint32_t hostId = 0;
    uint8_t eventType = dmp::EVT_NONE;
    uint8_t phase = dmp::EVT_PHASE_IDLE;
    uint8_t laps = 1;
    uint8_t cpCount = 0;
    uint16_t durationSec = 180;
    uint16_t timeRemainingSec = 0;
    uint8_t countdownSec = 0;
    std::string title;
    Vector3 checkpoints[dmp::kMaxEventCheckpoints]{};
    std::vector<dmp::EventEntry> entries;

    uint64_t soloPhaseStartMs = 0;
    uint16_t localCpIdx = 0;
    uint8_t localFinished = 0;
    float localScore = 0.0f;
    uint32_t localFinishMs = 0;
    uint64_t activeStartMs = 0;
    uint64_t lastProgressTxMs = 0;
    uint32_t lastTrackedEventId = 0;
    uint8_t lastTrackedPhase = dmp::EVT_PHASE_IDLE;
};

ClientEventState g_evt;

Vector3 snapToRoadNode(const Vector3& target) {
    if (!nativeExists(0x34DBCCABDC3002B3ull)) return target;
    Vector3 nodePos{};
    float nodeHeading = 0.0f;
    if (PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(
            target, reinterpret_cast<Any>(&nodePos), reinterpret_cast<Any>(&nodeHeading),
            1, 3.0f, FALSE)) {
        if ((std::fabs(nodePos.x) > 1.0f || std::fabs(nodePos.y) > 1.0f) &&
            dist3D(target, nodePos) < 120.0f) {
            return nodePos;
        }
    }
    return target;
}

void buildEventRoute(int preset, Ped me, dmp::PktEventCreate& out) {
    std::memset(&out, 0, sizeof(out));
    out.hdr = dmp::PacketHeader{dmp::kProtocolMagic, dmp::kProtocolVersion, dmp::PKT_EVENT_CREATE};

    Vector3 mePos = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    float headingRad = ENTITY::GET_ENTITY_HEADING(me) * kDegToRad;
    float fwdX = -std::sin(headingRad);
    float fwdY = std::cos(headingRad);
    float rightX = std::cos(headingRad);
    float rightY = std::sin(headingRad);

    bool hasWp = HUD::IS_WAYPOINT_ACTIVE() != 0;
    Vector3 wp{};
    if (hasWp) {
        wp = MAP::_GET_WAYPOINT_COORDS();
        if (dist3D(mePos, wp) < 80.0f) hasWp = false;
    }

    if (preset == PRESET_RACE_POINT) {
        out.eventType = dmp::EVT_RACE_POINT;
        out.laps = 1;
        out.cpCount = 5;
        out.durationSec = 180;
        dmp::copyFixedStr(out.title, hasWp ? "Corrida ate Marcador" : "Corrida de Rua (5 CP)");

        for (int i = 0; i < 5; ++i) {
            float t = static_cast<float>(i + 1) / 5.0f;
            Vector3 p{};
            if (hasWp) {
                p = lerpVec(mePos, wp, t);
            } else {
                float distAlong = static_cast<float>(i + 1) * 145.0f;
                float curve = std::sin(static_cast<float>(i) * 0.9f) * 35.0f;
                p = makeVec(mePos.x + fwdX * distAlong + rightX * curve,
                            mePos.y + fwdY * distAlong + rightY * curve,
                            mePos.z);
            }
            Vector3 snapped = snapToRoadNode(p);
            out.checkpoints[i][0] = snapped.x;
            out.checkpoints[i][1] = snapped.y;
            out.checkpoints[i][2] = snapped.z;
        }
    } else if (preset == PRESET_RACE_CIRCUIT) {
        out.eventType = dmp::EVT_RACE_CIRCUIT;
        out.laps = 2;
        out.cpCount = 6;
        out.durationSec = 240;
        dmp::copyFixedStr(out.title, "Circuito Urbano (2 Voltas)");

        Vector3 center = makeVec(mePos.x + rightX * 150.0f, mePos.y + rightY * 150.0f, mePos.z);
        for (int i = 0; i < 6; ++i) {
            float ang = headingRad + 3.14159265f + (static_cast<float>(i) * 2.0f * 3.14159265f / 6.0f);
            Vector3 p = makeVec(center.x + std::cos(ang) * 165.0f,
                                center.y + std::sin(ang) * 165.0f,
                                mePos.z);
            Vector3 snapped = snapToRoadNode(p);
            out.checkpoints[i][0] = snapped.x;
            out.checkpoints[i][1] = snapped.y;
            out.checkpoints[i][2] = snapped.z;
        }
    } else if (preset == PRESET_KING_HILL) {
        out.eventType = dmp::EVT_KING_HILL;
        out.laps = 1;
        out.cpCount = 1;
        out.durationSec = 60;
        dmp::copyFixedStr(out.title, "Rei da Area (60s)");

        Vector3 p = hasWp ? wp : makeVec(mePos.x + fwdX * 130.0f, mePos.y + fwdY * 130.0f, mePos.z);
        Vector3 snapped = snapToRoadNode(p);
        out.checkpoints[0][0] = snapped.x;
        out.checkpoints[0][1] = snapped.y;
        out.checkpoints[0][2] = snapped.z;
    } else {
        out.eventType = dmp::EVT_TOP_SPEED;
        out.laps = 1;
        out.cpCount = 0;
        out.durationSec = 45;
        dmp::copyFixedStr(out.title, "Velocidade Maxima (45s)");
    }
}

void createMapEvent(int preset) {
    Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        showNotification("ViceMP: Entre no mapa antes de criar evento");
        return;
    }

    dmp::PktEventCreate pkt{};
    buildEventRoute(preset, me, pkt);

    bool welcomed = false;
    uint32_t myId = 0;
    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        welcomed = g_welcomeReceived;
        myId = g_localPlayerId;
    }

    if (welcomed && g_netRunning.load()) {
        g_evt.soloOffline = false;
        std::lock_guard<std::mutex> lk(g_outMutex);
        g_outEvtCreate.push_back(pkt);
        showNotification((std::string("Evento criado: ") + pkt.title).c_str());
    } else {
        // Offline solo preview/test mode
        g_evt.soloOffline = true;
        g_evt.eventId = g_evt.eventId + 1;
        g_evt.hostId = 1;
        g_evt.eventType = pkt.eventType;
        g_evt.phase = dmp::EVT_PHASE_COUNTDOWN;
        g_evt.laps = pkt.laps;
        g_evt.cpCount = pkt.cpCount;
        g_evt.durationSec = pkt.durationSec;
        g_evt.title = pkt.title;
        for (int i = 0; i < dmp::kMaxEventCheckpoints; ++i) {
            g_evt.checkpoints[i] = makeVec(pkt.checkpoints[i][0], pkt.checkpoints[i][1], pkt.checkpoints[i][2]);
        }
        g_evt.entries.clear();
        dmp::EventEntry e{};
        e.playerId = (myId != 0) ? myId : 1;
        dmp::copyName(e.name, g_cfg.playerName.c_str());
        g_evt.entries.push_back(e);

        g_evt.soloPhaseStartMs = GetTickCount64();
        g_evt.localCpIdx = 0;
        g_evt.localFinished = 0;
        g_evt.localScore = 0.0f;
        g_evt.localFinishMs = 0;
        g_evt.lastTrackedEventId = g_evt.eventId;
        g_evt.lastTrackedPhase = dmp::EVT_PHASE_COUNTDOWN;
        pushChatLine("SISTEMA", (std::string("Evento Solo: ") + g_evt.title).c_str(), true);
        showNotification((std::string("Evento Solo iniciado: ") + g_evt.title).c_str());
    }
}

void triggerEventAction(uint8_t action) {
    if (g_evt.soloOffline) {
        if (action == dmp::EVT_ACT_CANCEL || action == dmp::EVT_ACT_LEAVE) {
            g_evt.soloOffline = false;
            g_evt.phase = dmp::EVT_PHASE_IDLE;
            g_evt.entries.clear();
            showNotification("ViceMP: Evento encerrado");
        }
        return;
    }

    bool welcomed = false;
    uint32_t evId = 0;
    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        welcomed = g_welcomeReceived;
    }
    {
        std::lock_guard<std::mutex> lk(g_evtNetMutex);
        if (g_hasNetEventSync) evId = g_netEventSync.eventId;
    }
    if (!welcomed || !g_netRunning.load() || evId == 0) return;

    dmp::PktEventAction act{};
    act.eventId = evId;
    act.action = action;
    std::lock_guard<std::mutex> lk(g_outMutex);
    g_outEvtAction.push_back(act);
}

bool isLocalInCurrentEvent(uint32_t myId) {
    uint32_t targetId = (myId != 0) ? myId : 1;
    for (const auto& e : g_evt.entries) {
        if (e.playerId == targetId) return true;
    }
    return false;
}

void updateMapEvent(float dt, Ped me, bool playerReady) {
    uint64_t tNow = GetTickCount64();

    bool welcomed = false;
    uint32_t myId = 0;
    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        welcomed = g_welcomeReceived;
        myId = g_localPlayerId;
    }

    if (welcomed && g_netRunning.load()) {
        g_evt.soloOffline = false;
        dmp::PktEventSync sync{};
        bool hasSync = false;
        {
            std::lock_guard<std::mutex> lk(g_evtNetMutex);
            hasSync = g_hasNetEventSync;
            if (hasSync) sync = g_netEventSync;
        }
        if (hasSync) {
            g_evt.eventId = sync.eventId;
            g_evt.hostId = sync.hostId;
            g_evt.eventType = sync.eventType;
            g_evt.phase = sync.phase;
            g_evt.laps = sync.laps;
            g_evt.cpCount = sync.cpCount;
            g_evt.timeRemainingSec = sync.timeRemainingSec;
            g_evt.countdownSec = sync.countdownSec;
            g_evt.title = sync.title;
            for (size_t i = 0; i < dmp::kMaxEventCheckpoints; ++i) {
                g_evt.checkpoints[i] = makeVec(sync.checkpoints[i][0], sync.checkpoints[i][1], sync.checkpoints[i][2]);
            }
            g_evt.entries.clear();
            size_t cnt = (std::min)(static_cast<size_t>(sync.entryCount), dmp::kMaxEventEntries);
            for (size_t i = 0; i < cnt; ++i) {
                g_evt.entries.push_back(sync.entries[i]);
            }
        }
    } else if (g_evt.soloOffline) {
        uint64_t elapsed = tNow - g_evt.soloPhaseStartMs;
        if (g_evt.phase == dmp::EVT_PHASE_COUNTDOWN) {
            if (elapsed >= 3000) {
                g_evt.phase = dmp::EVT_PHASE_ACTIVE;
                g_evt.soloPhaseStartMs = tNow;
                g_evt.timeRemainingSec = g_evt.durationSec;
            } else {
                g_evt.countdownSec = static_cast<uint8_t>(3 - (elapsed / 1000));
            }
        } else if (g_evt.phase == dmp::EVT_PHASE_ACTIVE) {
            uint64_t durMs = static_cast<uint64_t>(g_evt.durationSec) * 1000ULL;
            if (elapsed >= durMs) {
                g_evt.phase = dmp::EVT_PHASE_FINISHED;
                g_evt.soloPhaseStartMs = tNow;
                g_evt.timeRemainingSec = 0;
            } else {
                g_evt.timeRemainingSec = static_cast<uint16_t>((durMs - elapsed + 999) / 1000);
            }
        } else if (g_evt.phase == dmp::EVT_PHASE_FINISHED) {
            if (elapsed >= 8000) {
                g_evt.soloOffline = false;
                g_evt.phase = dmp::EVT_PHASE_IDLE;
                g_evt.entries.clear();
            }
        }
    } else {
        g_evt.phase = dmp::EVT_PHASE_IDLE;
        g_evt.entries.clear();
    }

    if (g_evt.eventId != g_evt.lastTrackedEventId ||
        (g_evt.phase == dmp::EVT_PHASE_ACTIVE && g_evt.lastTrackedPhase != dmp::EVT_PHASE_ACTIVE)) {
        if (g_evt.eventId != g_evt.lastTrackedEventId) {
            g_evt.localCpIdx = 0;
            g_evt.localFinished = 0;
            g_evt.localScore = 0.0f;
            g_evt.localFinishMs = 0;
        }
        if (g_evt.phase == dmp::EVT_PHASE_ACTIVE) {
            g_evt.activeStartMs = tNow;
            if (isLocalInCurrentEvent(myId)) {
                showNotification("VAI! Evento iniciado!");
            }
        }
        g_evt.lastTrackedEventId = g_evt.eventId;
        g_evt.lastTrackedPhase = g_evt.phase;
    }

    if (g_evt.phase != dmp::EVT_PHASE_ACTIVE || !playerReady || !isLocalInCurrentEvent(myId)) {
        return;
    }

    Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    Entity activeEnt = (veh.valid() && ENTITY::DOES_ENTITY_EXIST(veh)) ? veh : me;
    Vector3 pos = ENTITY::GET_ENTITY_COORDS(activeEnt, FALSE);

    bool sendImmediate = false;
    if ((g_evt.eventType == dmp::EVT_RACE_POINT || g_evt.eventType == dmp::EVT_RACE_CIRCUIT) &&
        g_evt.cpCount > 0 && !g_evt.localFinished) {
        uint16_t totalCps = static_cast<uint16_t>(g_evt.cpCount) * static_cast<uint16_t>(g_evt.laps);
        if (g_evt.localCpIdx < totalCps) {
            const Vector3& cp = g_evt.checkpoints[g_evt.localCpIdx % g_evt.cpCount];
            float dx = pos.x - cp.x;
            float dy = pos.y - cp.y;
            float horizDist = std::sqrt(dx * dx + dy * dy);
            if (horizDist <= 14.0f) {
                ++g_evt.localCpIdx;
                sendImmediate = true;
                if (g_evt.localCpIdx >= totalCps) {
                    g_evt.localFinished = 1;
                    g_evt.localFinishMs = static_cast<uint32_t>(tNow - g_evt.activeStartMs);
                    char buf[64]{};
                    std::snprintf(buf, sizeof(buf), "Chegada! Tempo: %.1fs",
                                  static_cast<float>(g_evt.localFinishMs) / 1000.0f);
                    showNotification(buf);
                    if (g_evt.soloOffline) {
                        g_evt.phase = dmp::EVT_PHASE_FINISHED;
                        g_evt.soloPhaseStartMs = tNow;
                    }
                } else {
                    char buf[48]{};
                    std::snprintf(buf, sizeof(buf), "Checkpoint %u/%u!", g_evt.localCpIdx, totalCps);
                    showNotification(buf);
                }
            }
        }
    } else if (g_evt.eventType == dmp::EVT_KING_HILL && g_evt.cpCount > 0) {
        const Vector3& zone = g_evt.checkpoints[0];
        float dx = pos.x - zone.x;
        float dy = pos.y - zone.y;
        if (std::sqrt(dx * dx + dy * dy) <= 25.0f) {
            g_evt.localScore += dt;
        }
    } else if (g_evt.eventType == dmp::EVT_TOP_SPEED) {
        float kmh = ENTITY::GET_ENTITY_SPEED(activeEnt) * 3.6f;
        if (kmh > g_evt.localScore) {
            g_evt.localScore = kmh;
        }
    }

    if (g_evt.soloOffline && !g_evt.entries.empty()) {
        g_evt.entries[0].cpIdx = g_evt.localCpIdx;
        g_evt.entries[0].finished = g_evt.localFinished;
        g_evt.entries[0].score = g_evt.localScore;
        g_evt.entries[0].finishMs = g_evt.localFinishMs;
    } else if (welcomed && (sendImmediate || (tNow - g_evt.lastProgressTxMs >= 500))) {
        g_evt.lastProgressTxMs = tNow;
        dmp::PktEventProgress prog{};
        prog.eventId = g_evt.eventId;
        prog.cpIdx = g_evt.localCpIdx;
        prog.finished = g_evt.localFinished;
        prog.score = g_evt.localScore;
        prog.elapsedMs = g_evt.localFinishMs;
        std::lock_guard<std::mutex> lk(g_outMutex);
        g_outEvtProgress.push_back(prog);
    }
}

void drawMapEventHud(const Vector3& localPos) {
    if (!g_showHud.load() || g_evt.phase == dmp::EVT_PHASE_IDLE) return;

    uint32_t myId = 0;
    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        myId = g_localPlayerId;
    }
    bool joined = isLocalInCurrentEvent(myId);

    // 1. Lobby Invite Banner (top center)
    if (g_evt.phase == dmp::EVT_PHASE_LOBBY) {
        drawRect(0.32f, 0.025f, 0.36f, 0.072f, 0x0B0F17E0u);
        drawRect(0.32f, 0.025f, 0.36f, 0.004f, 0xF59E0BFFu);
        char l1[96]{};
        std::snprintf(l1, sizeof(l1), "EVENTO: %s (%zu jogadores)", g_evt.title.c_str(), g_evt.entries.size());
        drawText(l1, 0.50f, 0.035f, 0.018f, 0xFFFFFFFFu, 1);

        char l2[96]{};
        if (joined) {
            std::snprintf(l2, sizeof(l2), "Inscrito! Iniciando em %us (Host: F8 -> Iniciar)", g_evt.timeRemainingSec);
        } else {
            std::snprintf(l2, sizeof(l2), "Aperte Y para entrar! (%us)", g_evt.timeRemainingSec);
        }
        drawText(l2, 0.50f, 0.064f, 0.0155f, joined ? 0x22C55EFFu : 0xFBBF24FFu, 1);
    }

    // 2. Countdown Banner (center screen)
    if (g_evt.phase == dmp::EVT_PHASE_COUNTDOWN) {
        drawRect(0.41f, 0.24f, 0.18f, 0.085f, 0x0B0F17E6u);
        drawRect(0.41f, 0.24f, 0.18f, 0.004f, 0x38BDF8FFu);
        char cd[32]{};
        std::snprintf(cd, sizeof(cd), "PREPARAR: %u", g_evt.countdownSec > 0 ? g_evt.countdownSec : 1);
        drawText(cd, 0.50f, 0.258f, 0.028f, 0xFBBF24FFu, 1);
        drawText(g_evt.title.c_str(), 0.50f, 0.296f, 0.015f, 0xCBD5E1FFu, 1);
    }

    // 3. 3D Projected World Checkpoint Beacon + Offscreen Direction Indicator
    if (g_evt.phase == dmp::EVT_PHASE_ACTIVE && joined && !g_evt.localFinished &&
        nativeExists(0x3374F13934AF2850ull) && g_evt.cpCount > 0) {
        Vector3 cp{};
        bool isKing = (g_evt.eventType == dmp::EVT_KING_HILL);
        bool isLast = false;
        uint16_t totalCps = static_cast<uint16_t>(g_evt.cpCount) * static_cast<uint16_t>(g_evt.laps);
        if (isKing) {
            cp = g_evt.checkpoints[0];
        } else if (g_evt.localCpIdx < totalCps) {
            cp = g_evt.checkpoints[g_evt.localCpIdx % g_evt.cpCount];
            isLast = (g_evt.localCpIdx + 1 >= totalCps);
        }

        float d = dist3D(localPos, cp);
        Vector3 beacon = makeVec(cp.x, cp.y, cp.z + 2.3f);
        float sx = 0.0f, sy = 0.0f;
        bool onScreen = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(
                            beacon, reinterpret_cast<Any>(&sx), reinterpret_cast<Any>(&sy)) &&
                        sx >= 0.03f && sx <= 0.97f && sy >= 0.03f && sy <= 0.95f;

        if (onScreen) {
            uint32_t cpCol = isKing ? 0xA855F7FFu : (isLast ? 0xEF4444FFu : 0xF59E0BFFu);
            drawRect(sx - 0.004f, sy - 0.045f, 0.008f, 0.090f, cpCol);
            drawRect(sx - 0.022f, sy - 0.022f, 0.044f, 0.044f, 0x0B0F17B0u);
            drawRect(sx - 0.022f, sy - 0.022f, 0.044f, 0.004f, cpCol);
            char lbl[48]{};
            if (isKing) {
                std::snprintf(lbl, sizeof(lbl), "ZONA REI (%.0fm)", d);
            } else if (isLast) {
                std::snprintf(lbl, sizeof(lbl), "CHEGADA (%.0fm)", d);
            } else {
                std::snprintf(lbl, sizeof(lbl), "CP %u/%u (%.0fm)", g_evt.localCpIdx + 1, totalCps, d);
            }
            drawText(lbl, sx, sy - 0.052f, 0.017f, cpCol, 1);
        } else {
            float camYaw = CAM::GET_GAMEPLAY_CAM_ROT(2).z;
            float targetYaw = std::atan2(-(cp.x - localPos.x), (cp.y - localPos.y)) / kDegToRad;
            float diff = wrapAngleDiff(camYaw, targetYaw);
            const char* arrow = (diff > 28.0f) ? "<< ESQUERDA" : ((diff < -28.0f) ? "DIREITA >>" : "ATRAS");
            char ind[64]{};
            std::snprintf(ind, sizeof(ind), "%s | %s (%.0fm)",
                          arrow, isKing ? "ZONA" : (isLast ? "CHEGADA" : "CHECKPOINT"), d);
            drawRect(0.37f, 0.11f, 0.26f, 0.032f, 0x0B0F17CCu);
            drawText(ind, 0.50f, 0.116f, 0.016f, 0xFBBF24FFu, 1);
        }
    }

    // 4. Live Leaderboard (top-left, hidden while F8 menu is open)
    if (!g_menuOpen.load() && (g_evt.phase == dmp::EVT_PHASE_ACTIVE || g_evt.phase == dmp::EVT_PHASE_FINISHED)) {
        size_t rows = (std::min)(g_evt.entries.size(), static_cast<size_t>(4));
        float x = 0.015f;
        float y = 0.03f;
        float w = 0.245f;
        float rowH = 0.022f;
        float totalH = 0.058f + static_cast<float>(rows) * rowH + 0.014f;

        drawRect(x, y, w, totalH, 0x0B0F17CCu);
        drawRect(x, y, w, 0.003f, (g_evt.phase == dmp::EVT_PHASE_FINISHED) ? 0x22C55EFFu : 0xF59E0BFFu);

        char hdr[80]{};
        if (g_evt.phase == dmp::EVT_PHASE_FINISHED) {
            std::snprintf(hdr, sizeof(hdr), "PODIO: %s", g_evt.title.c_str());
        } else {
            std::snprintf(hdr, sizeof(hdr), "%s | %02u:%02u",
                          g_evt.title.c_str(), g_evt.timeRemainingSec / 60, g_evt.timeRemainingSec % 60);
        }
        drawText(hdr, x + 0.008f, y + 0.008f, 0.016f, 0xFFFFFFFFu, 0);

        char sub[64]{};
        if (g_evt.eventType == dmp::EVT_TOP_SPEED) {
            std::snprintf(sub, sizeof(sub), "Seu recorde: %.0f km/h", g_evt.localScore);
        } else if (g_evt.eventType == dmp::EVT_KING_HILL) {
            std::snprintf(sub, sizeof(sub), "Seu tempo na zona: %.1fs", g_evt.localScore);
        } else {
            uint16_t totalCps = static_cast<uint16_t>(g_evt.cpCount) * static_cast<uint16_t>(g_evt.laps);
            uint16_t curLap = (g_evt.cpCount > 0) ? (std::min)(static_cast<uint16_t>(g_evt.laps), static_cast<uint16_t>(g_evt.localCpIdx / g_evt.cpCount + 1)) : 1;
            std::snprintf(sub, sizeof(sub), "Volta %u/%u | CP %u/%u", curLap, g_evt.laps, g_evt.localCpIdx, totalCps);
        }
        drawText(sub, x + 0.008f, y + 0.030f, 0.0135f, 0x93C5FDFFu, 0);

        float ry = y + 0.054f;
        for (size_t i = 0; i < rows; ++i) {
            const auto& e = g_evt.entries[i];
            char line[80]{};
            if (g_evt.eventType == dmp::EVT_TOP_SPEED) {
                std::snprintf(line, sizeof(line), "%zu. %s - %.0f km/h", i + 1, e.name, e.score);
            } else if (g_evt.eventType == dmp::EVT_KING_HILL) {
                std::snprintf(line, sizeof(line), "%zu. %s - %.1fs", i + 1, e.name, e.score);
            } else if (e.finished) {
                std::snprintf(line, sizeof(line), "%zu. %s - %.1fs", i + 1, e.name, static_cast<float>(e.finishMs) / 1000.0f);
            } else {
                std::snprintf(line, sizeof(line), "%zu. %s - CP %u", i + 1, e.name, e.cpIdx);
            }
            uint32_t col = (i == 0) ? 0xFBBF24FFu : 0xE2E8F0FFu;
            drawText(line, x + 0.008f, ry, 0.0135f, col, 0);
            ry += rowH;
        }
    }
}

void teleportToNearestFriend(const Vector3& localPos) {
    bool found = false;
    Vector3 target{};
    std::string targetName;
    float bestDist = 1e9f;

    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        for (const auto& kv : g_remotes) {
            if (!kv.second.hasState) continue;
            Vector3 rp = makeVec(kv.second.state.pos[0], kv.second.state.pos[1], kv.second.state.pos[2]);
            float d = dist3D(localPos, rp);
            if (d < bestDist) {
                bestDist = d;
                target = rp;
                targetName = kv.second.name;
                found = true;
            }
        }
    }

    if (!found) {
        showNotification("ViceMP: Nenhum amigo online conectado");
        return;
    }

    Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    Entity active = (v.valid() && ENTITY::DOES_ENTITY_EXIST(v)) ? v : me;

    target.x += 2.0f;
    target.z += 0.5f;
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(active, target, FALSE, FALSE, FALSE, -1.0f);
    showNotification(("ViceMP: Teleportado para " + targetName).c_str());
}

void teleportToEventOrFriend(const Vector3& localPos) {
    if (g_evt.phase != dmp::EVT_PHASE_IDLE && g_evt.cpCount > 0) {
        Ped me = PLAYER::PLAYER_PED_ID();
        if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
        Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
        Entity active = (v.valid() && ENTITY::DOES_ENTITY_EXIST(v)) ? v : me;

        Vector3 start = g_evt.checkpoints[0];
        start.x += 3.0f;
        start.z += 0.5f;
        STREAMING::REQUEST_COLLISION_AT_COORD(start);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(active, start, FALSE, FALSE, FALSE, -1.0f);
        showNotification("ViceMP: Teleportado para a largada do evento!");
        return;
    }
    teleportToNearestFriend(localPos);
}

// ---------------------------------------------------------------------------
// Nametags, HUD, Text Chat & 2-Tab F8 Menu
// ---------------------------------------------------------------------------
void drawNametagForPed(Ped ped, const char* name, bool speaking, const Vector3& localPos, uint32_t rgba) {
    if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
    Vector3 headPos = ENTITY::GET_ENTITY_COORDS(ped, FALSE);
    float d = dist3D(localPos, headPos);
    if (d > 120.0f) return;

    headPos.z += 1.05f;
    float sx = 0.0f, sy = 0.0f;
    if (GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(headPos, reinterpret_cast<Any>(&sx),
                                                    reinterpret_cast<Any>(&sy))) {
        if (sx >= 0.02f && sx <= 0.98f && sy >= 0.02f && sy <= 0.98f) {
            char label[80]{};
            if (speaking) {
                std::snprintf(label, sizeof(label), "%s [MIC] (%.0fm)", name, d);
                drawText(label, sx, sy, 0.018f, 0x22C55EFFu, 1);
            } else {
                std::snprintf(label, sizeof(label), "%s (%.0fm)", name, d);
                drawText(label, sx, sy, 0.018f, rgba, 1);
            }
        }
    }
}

void drawNametags(const Vector3& localPos) {
    if (!g_showHud.load() || !g_cfg.showNametags) return;
    if (!nativeExists(0x3374F13934AF2850ull)) return;

    uint64_t tNow = GetTickCount64();
    if (g_p2.active) {
        drawNametagForPed(g_p2.ped, "Jogador 2", false, localPos, 0x38BDF8FFu);
    }
    for (const auto& kv : g_visuals) {
        bool spk = false;
        {
            std::lock_guard<std::mutex> lk(g_netMutex);
            auto it = g_remotes.find(kv.first);
            if (it != g_remotes.end()) {
                spk = (it->second.lastVoiceMs > 0) && (tNow - it->second.lastVoiceMs < 500);
            }
        }
        drawNametagForPed(kv.second.ped, kv.second.name.c_str(), spk, localPos, 0xFFFFFFFFu);
    }
}

void drawHud(const Vector3& localPos) {
    if (!g_showHud.load()) return;

    std::string status;
    int ping = -1;
    bool welcomed = false;
    std::vector<RemoteNetState> list;
    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        status = g_netStatus;
        ping = g_pingMs;
        welcomed = g_welcomeReceived;
        for (const auto& kv : g_remotes) list.push_back(kv.second);
    }

    uint64_t tNow = GetTickCount64();
    bool running = g_netRunning.load();
    size_t rows = (std::min)(list.size(), static_cast<size_t>(6));
    size_t p2Row = g_p2.active ? 1 : 0;

    float x = 0.745f;
    float y = 0.03f;
    float w = 0.238f;
    float headerH = 0.098f;
    float rowH = 0.020f;
    float footerH = 0.024f;
    float totalH = headerH + static_cast<float>(rows + p2Row) * rowH + footerH;

    uint32_t accent = g_localSpeaking.load() ? 0x22C55EFFu
                      : (welcomed ? 0x22C55EFFu : (running ? 0xF59E0BFFu : (g_p2.active ? 0x38BDF8FFu : 0x64748BFFu)));
    drawRect(x, y, w, totalH, 0x0E1117CCu);
    drawRect(x, y, w, 0.003f, accent);

    char title[96]{};
    if (welcomed && ping >= 0) {
        std::snprintf(title, sizeof(title), "ViceMP (CNF) | Online (%d ms)", ping);
    } else if (g_p2.active) {
        std::snprintf(title, sizeof(title), "ViceMP (CNF) | Co-op Local");
    } else {
        std::snprintf(title, sizeof(title), "ViceMP (CNF) | %s", status.c_str());
    }
    drawText(title, x + 0.008f, y + 0.008f, 0.0175f, 0xFFFFFFFFu, 0);

    char subLine[96]{};
    std::snprintf(subLine, sizeof(subLine), "Servidor: %s:%u", g_cfg.serverIp.c_str(), g_cfg.port);
    drawText(subLine, x + 0.008f, y + 0.031f, 0.014f, 0xCBD5E1FFu, 0);

    int vmode = g_voiceMode.load();
    char voiceLine[96]{};
    uint32_t voiceCol = 0x94A3B8FFu;
    if (g_localSpeaking.load()) {
        std::snprintf(voiceLine, sizeof(voiceLine), "Voz: [MIC] FALANDO!");
        voiceCol = 0x22C55EFFu;
    } else if (vmode == VOICE_OFF) {
        std::snprintf(voiceLine, sizeof(voiceLine), "Voz: Desligada | Remotos: %zu", list.size());
    } else if (vmode == VOICE_PTT) {
        std::snprintf(voiceLine, sizeof(voiceLine), "Voz: PTT [%s] | Remotos: %zu",
                      vkToName(g_voicePttKey.load()).c_str(), list.size());
        voiceCol = 0x93C5FDFFu;
    } else {
        std::snprintf(voiceLine, sizeof(voiceLine), "Voz: Mic Aberto | Remotos: %zu", list.size());
        voiceCol = 0x93C5FDFFu;
    }
    drawText(voiceLine, x + 0.008f, y + 0.052f, 0.0135f, voiceCol, 0);

    drawText("Chat: T | Eventos: F8", x + 0.008f, y + 0.072f, 0.013f, 0x7DD3FCFFu, 0);

    float cy = y + 0.094f;
    if (g_p2.active && g_p2.ped.valid() && ENTITY::DOES_ENTITY_EXIST(g_p2.ped)) {
        float d2 = dist3D(localPos, ENTITY::GET_ENTITY_COORDS(g_p2.ped, FALSE));
        char p2Line[96]{};
        std::snprintf(p2Line, sizeof(p2Line), "- Jogador 2 (%.0fm)%s",
                      d2, PED::GET_VEHICLE_PED_IS_USING(g_p2.ped, FALSE).valid() ? " [Car]" : "");
        drawText(p2Line, x + 0.010f, cy, 0.014f, 0x38BDF8FFu, 0);
        cy += rowH;
    }

    for (size_t i = 0; i < rows; ++i) {
        const auto& r = list[i];
        bool spk = (r.lastVoiceMs > 0) && (tNow - r.lastVoiceMs < 500);
        char line[96]{};
        if (r.hasState) {
            Vector3 rp = makeVec(r.state.pos[0], r.state.pos[1], r.state.pos[2]);
            float d = dist3D(localPos, rp);
            std::snprintf(line, sizeof(line), "- %s (%.0fm)%s%s",
                          r.name.c_str(), d,
                          (r.state.flags & dmp::FLAG_IN_VEHICLE) ? " [Car]" : "",
                          spk ? " [MIC]" : "");
        } else {
            std::snprintf(line, sizeof(line), "- %s%s", r.name.c_str(), spk ? " [MIC]" : "");
        }
        drawText(line, x + 0.010f, cy, 0.014f, spk ? 0x22C55EFFu : 0xE2E8F0FFu, 0);
        cy += rowH;
    }

    drawText("F8 Menu | T Chat | F6 Online | F5 HUD",
             x + 0.008f, y + totalH - 0.021f, 0.0125f, 0x94A3B8FFu, 0);
}

void drawTextChat() {
    if (!g_showHud.load()) return;

    bool typing = g_chatTyping.load();
    uint64_t tNow = GetTickCount64();
    std::vector<ChatLine> visible;
    std::string draft;
    {
        std::lock_guard<std::mutex> lk(g_chatMutex);
        draft = g_chatInput;
        for (const auto& l : g_chatHistory) {
            if (typing || (tNow >= l.timeMs && (tNow - l.timeMs) < 18000)) {
                visible.push_back(l);
            }
        }
    }
    if (visible.size() > 7) {
        visible.erase(visible.begin(), visible.begin() + static_cast<ptrdiff_t>(visible.size() - 7));
    }

    if (!typing && visible.empty()) return;

    float x = 0.015f;
    float w = 0.36f;
    float lineH = 0.022f;
    float inputH = typing ? 0.030f : 0.0f;
    float headerH = typing ? 0.022f : 0.008f;
    size_t msgCount = visible.size();
    float totalH = headerH + static_cast<float>(msgCount) * lineH + inputH + 0.010f;
    float y = 0.94f - totalH;

    drawRect(x, y, w, totalH, typing ? 0x0B0F17DCu : 0x0B0F1799u);
    drawRect(x, y, w, 0.002f, typing ? 0x38BDF8FFu : 0x334155FFu);

    float cy = y + 0.005f;
    if (typing) {
        drawText("Chat Online (Enter envia | Esc cancela | /corrida /entrar /tp)",
                 x + 0.008f, cy, 0.012f, 0x94A3B8FFu, 0);
        cy += 0.020f;
    }

    for (const auto& l : visible) {
        char formatted[180]{};
        if (l.isSystem) {
            std::snprintf(formatted, sizeof(formatted), "[*] %s", l.text.c_str());
            drawText(formatted, x + 0.008f, cy, 0.014f, 0xFBBF24FFu, 0);
        } else {
            std::snprintf(formatted, sizeof(formatted), "%s: %s", l.sender.c_str(), l.text.c_str());
            drawText(formatted, x + 0.008f, cy, 0.014f, 0xF1F5F9FFu, 0);
        }
        cy += lineH;
    }

    if (typing) {
        drawRect(x + 0.005f, cy + 0.001f, w - 0.010f, 0.025f, 0x1E293BE6u);
        bool cursor = ((tNow / 450) % 2) == 0;
        std::string prompt = "> " + draft + (cursor ? "_" : "");
        drawText(prompt.c_str(), x + 0.010f, cy + 0.004f, 0.0145f, 0x7DD3FCFFu, 0);
    }
}

void processChatSubmit(const Vector3& localPos) {
    if (!g_chatSubmitReq.exchange(false)) return;

    std::string text;
    {
        std::lock_guard<std::mutex> lk(g_chatMutex);
        text = g_chatInput;
        g_chatInput.clear();
    }
    while (!text.empty() && text.back() == ' ') text.pop_back();
    if (text.empty()) return;

    if (text == "/corrida") {
        createMapEvent(PRESET_RACE_POINT);
        return;
    }
    if (text == "/circuito") {
        createMapEvent(PRESET_RACE_CIRCUIT);
        return;
    }
    if (text == "/rei") {
        createMapEvent(PRESET_KING_HILL);
        return;
    }
    if (text == "/vel") {
        createMapEvent(PRESET_TOP_SPEED);
        return;
    }
    if (text == "/entrar") {
        triggerEventAction(dmp::EVT_ACT_JOIN);
        return;
    }
    if (text == "/tp") {
        teleportToEventOrFriend(localPos);
        return;
    }

    pushChatLine(g_cfg.playerName.c_str(), text.c_str(), false);

    bool welcomed = false;
    {
        std::lock_guard<std::mutex> lk(g_netMutex);
        welcomed = g_welcomeReceived;
    }
    if (welcomed && g_netRunning.load()) {
        dmp::PktChat pkt{};
        pkt.flags = 0;
        dmp::copyName(pkt.sender, g_cfg.playerName.c_str());
        dmp::copyFixedStr(pkt.text, text.c_str());
        std::lock_guard<std::mutex> lk(g_outMutex);
        g_outChat.push_back(pkt);
    } else {
        pushChatLine("SISTEMA", "Conecte Online (F6) para outros jogadores verem.", true);
    }
}

int g_menuTab = 0;  // 0 = Online & Eventos, 1 = Co-op Local
int g_menuIdx = 0;
constexpr int kTab0Count = 10;
constexpr int kTab1Count = 9;

int currentMenuItemCount() {
    return (g_menuTab == 0) ? kTab0Count : kTab1Count;
}

void adjustMenuItem(int idx, int dir) {
    if (idx == 0) {
        g_menuTab = 1 - g_menuTab;
        return;
    }

    if (g_menuTab == 0) {
        if (idx == 1) {
            g_reqToggleConnect.store(true);
        } else if (idx == 2) {
            int step = (dir < 0) ? (VOICE_MODE_COUNT - 1) : 1;
            int next = (g_voiceMode.load() + step) % VOICE_MODE_COUNT;
            g_voiceMode.store(next);
            if (next == VOICE_OFF) g_localSpeaking.store(false);
            saveVoiceConfig(next, g_voicePttKey.load(), g_voiceVolume.load());
        } else if (idx == 3) {
            if (dir == 0) {
                bool nextBind = !g_bindingPttKey.load();
                g_bindingPttKey.store(nextBind);
                if (nextBind) {
                    showNotification("Pressione o botao desejado para falar (Esc cancela)");
                }
            } else {
                static constexpr int kPttPresets[] = {
                    'V', 'B', VK_CAPITAL, 'N', VK_LMENU, VK_LCONTROL, VK_XBUTTON1, VK_XBUTTON2
                };
                constexpr int kPttCount = static_cast<int>(sizeof(kPttPresets) / sizeof(kPttPresets[0]));
                int cur = g_voicePttKey.load();
                int pos = 0;
                for (int i = 0; i < kPttCount; ++i) {
                    if (kPttPresets[i] == cur) {
                        pos = i;
                        break;
                    }
                }
                int step = (dir < 0) ? (kPttCount - 1) : 1;
                int nextVk = kPttPresets[(pos + step) % kPttCount];
                g_voicePttKey.store(nextVk);
                saveVoiceConfig(g_voiceMode.load(), nextVk, g_voiceVolume.load());
            }
        } else if (idx == 4) {
            static constexpr int kVolChoices[] = {25, 50, 75, 100};
            constexpr int kVolCount = 4;
            int cur = g_voiceVolume.load();
            int pos = 3;
            for (int i = 0; i < kVolCount; ++i) {
                if (kVolChoices[i] == cur) {
                    pos = i;
                    break;
                }
            }
            int step = (dir < 0) ? (kVolCount - 1) : 1;
            int nextVol = kVolChoices[(pos + step) % kVolCount];
            g_voiceVolume.store(nextVol);
            saveVoiceConfig(g_voiceMode.load(), g_voicePttKey.load(), nextVol);
        } else if (idx == 5) {
            int step = (dir < 0) ? (PRESET_COUNT - 1) : 1;
            g_evt.selectedPreset = (g_evt.selectedPreset + step) % PRESET_COUNT;
        } else if (idx == 6 && (dir == 0 || dir == 1)) {
            createMapEvent(g_evt.selectedPreset);
        } else if (idx == 7 && (dir == 0 || dir == 1)) {
            uint32_t myId = 0;
            {
                std::lock_guard<std::mutex> lk(g_netMutex);
                myId = g_localPlayerId;
            }
            if (g_evt.phase == dmp::EVT_PHASE_LOBBY) {
                if (!isLocalInCurrentEvent(myId)) {
                    triggerEventAction(dmp::EVT_ACT_JOIN);
                } else {
                    triggerEventAction(dmp::EVT_ACT_START);
                }
            } else if (g_evt.phase == dmp::EVT_PHASE_COUNTDOWN || g_evt.phase == dmp::EVT_PHASE_ACTIVE) {
                triggerEventAction(dmp::EVT_ACT_CANCEL);
            } else {
                showNotification("ViceMP: Crie um evento antes");
            }
        } else if (idx == 8 && (dir == 0 || dir == 1)) {
            Ped me = PLAYER::PLAYER_PED_ID();
            Vector3 p = (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) ? ENTITY::GET_ENTITY_COORDS(me, FALSE) : Vector3{};
            teleportToEventOrFriend(p);
        } else if (idx == 9) {
            g_showHud.store(!g_showHud.load());
        }
        return;
    }

    // Tab 1: Co-op Local
    if (idx == 1) {
        if (g_p2.active) {
            despawnLocalP2();
            showNotification("ViceMP: Jogador 2 desligado");
        } else {
            spawnLocalP2();
        }
    } else if (idx == 2) {
        int step = (dir < 0) ? (SPLIT_MODE_COUNT - 1) : 1;
        int next = (g_splitMode.load() + step) % SPLIT_MODE_COUNT;
        g_splitMode.store(next);
        if (isSplitOverlayMode(next)) {
            disableSplitCamera();
            startSplitThread();
            if (!g_p2.active) spawnLocalP2();
            showNotification("Splitscreen ativado (dica: use DLSS Perf no F10, Frame Gen OFF)");
        } else if (next == SPLIT_SHARED_CAM) {
            disableSplitCamera();
            if (!g_p2.active) spawnLocalP2();
            showNotification("Camera Dupla Co-op ativada (100% FPS, sem tela dividida)");
        } else {
            disableSplitCamera();
            showNotification("Modo Tela Unica (Cam P1) ativo");
        }
    } else if (idx == 3) {
        static constexpr int kSettleChoices[] = {1, 2, 3, 4};
        constexpr int kSettleCount = static_cast<int>(sizeof(kSettleChoices) / sizeof(kSettleChoices[0]));
        int cur = g_splitSettleFrames.load();
        int curPos = 0;
        for (int i = 0; i < kSettleCount; ++i) {
            if (kSettleChoices[i] == cur) {
                curPos = i;
                break;
            }
        }
        int step = (dir < 0) ? (kSettleCount - 1) : 1;
        g_splitSettleFrames.store(kSettleChoices[(curPos + step) % kSettleCount]);
    } else if (idx == 4) {
        int step = (dir < 0) ? (P2_MODE_COUNT - 1) : 1;
        g_p2.inputMode = (g_p2.inputMode + step) % P2_MODE_COUNT;
        g_p2.blockP1Kb = (g_p2.inputMode == P2_KB_WASD);
    } else if (idx == 5) {
        g_p2.blockP1Kb = !g_p2.blockP1Kb;
    } else if (idx == 6 && (dir == 0 || dir == 1)) {
        bringP2ToMe();
    } else if (idx == 7 && dir == 0) {
        toggleP2InMyVehicle();
    } else if (idx == 8 && dir == 0) {
        giveWeaponsToP2();
    }
}

void processMenuNavigation() {
    if (!g_menuOpen.load()) {
        std::lock_guard<std::mutex> lk(g_navMutex);
        g_navQueue.clear();
        return;
    }

    blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);

    std::vector<MenuNavAction> acts;
    {
        std::lock_guard<std::mutex> lk(g_navMutex);
        if (!g_navQueue.empty()) acts.swap(g_navQueue);
    }

    int count = currentMenuItemCount();
    for (MenuNavAction a : acts) {
        if (a == NAV_UP) {
            g_menuIdx = (g_menuIdx + count - 1) % count;
        } else if (a == NAV_DOWN) {
            g_menuIdx = (g_menuIdx + 1) % count;
        } else if (a == NAV_LEFT) {
            adjustMenuItem(g_menuIdx, -1);
            count = currentMenuItemCount();
            if (g_menuIdx >= count) g_menuIdx = 0;
        } else if (a == NAV_RIGHT) {
            adjustMenuItem(g_menuIdx, +1);
            count = currentMenuItemCount();
            if (g_menuIdx >= count) g_menuIdx = 0;
        } else if (a == NAV_SELECT) {
            adjustMenuItem(g_menuIdx, 0);
            count = currentMenuItemCount();
            if (g_menuIdx >= count) g_menuIdx = 0;
        } else if (a == NAV_CLOSE) {
            g_bindingPttKey.store(false);
            g_menuOpen.store(false);
            break;
        }
    }
}

void drawCoopMenu() {
    if (!g_menuOpen.load()) return;

    int count = currentMenuItemCount();
    if (g_menuIdx < 0 || g_menuIdx >= count) g_menuIdx = 0;

    float x = 0.025f;
    float y = 0.05f;
    float w = 0.335f;
    float headerH = 0.048f;
    float rowH = 0.032f;
    float footerH = 0.056f;
    float totalH = headerH + count * rowH + footerH;

    drawRect(x, y, w, totalH, 0x0B0F17E6u);
    drawRect(x, y, w, 0.004f, (g_menuTab == 0) ? 0x22C55EFFu : 0x38BDF8FFu);
    drawText(g_menuTab == 0 ? "ViceMP (CNF) - Online e Eventos (F8)" : "ViceMP (CNF) - Co-op Local (F8)",
             x + 0.010f, y + 0.011f, 0.020f, 0xFFFFFFFFu, 0);

    std::string labels[kTab0Count];
    std::string values[kTab0Count];

    labels[0] = "Aba do Menu";
    values[0] = (g_menuTab == 0) ? "< Online & Eventos >" : "< Co-op Local >";

    if (g_menuTab == 0) {
        labels[1] = "Online (Servidor UDP)";
        values[1] = g_netRunning.load() ? "< Conectado >" : "< Desconectado >";

        labels[2] = "Chat de Voz";
        values[2] = std::string("< ") + kVoiceModeNames[g_voiceMode.load()] + " >";

        labels[3] = "Tecla de Voz (PTT)";
        values[3] = g_bindingPttKey.load()
                        ? "< Pressione tecla... >"
                        : ("< " + vkToName(g_voicePttKey.load()) + " >");

        char volBuf[24]{};
        std::snprintf(volBuf, sizeof(volBuf), "< %d%% >", g_voiceVolume.load());
        labels[4] = "Volume da Voz";
        values[4] = volBuf;

        labels[5] = "Tipo de Evento";
        values[5] = std::string("< ") + kEventPresetNames[g_evt.selectedPreset] + " >";

        labels[6] = "Criar Evento no Mapa";
        values[6] = "[Enter]";

        uint32_t myId = 0;
        {
            std::lock_guard<std::mutex> lk(g_netMutex);
            myId = g_localPlayerId;
        }
        labels[7] = "Evento: Entrar / Iniciar";
        if (g_evt.phase == dmp::EVT_PHASE_LOBBY) {
            values[7] = isLocalInCurrentEvent(myId) ? "[Iniciar Agora]" : "[Entrar]";
        } else if (g_evt.phase == dmp::EVT_PHASE_COUNTDOWN || g_evt.phase == dmp::EVT_PHASE_ACTIVE) {
            values[7] = "[Cancelar]";
        } else {
            values[7] = "[Nenhum ativo]";
        }

        labels[8] = "Ir p/ Largada ou Amigo";
        values[8] = "[Enter]";

        labels[9] = "HUD e Chat de Texto";
        values[9] = g_showHud.load() ? "< Sim >" : "< Nao >";
    } else {
        char padTag[32]{};
        if (g_p2.inputMode >= P2_PAD2) {
            XINPUT_STATE st{};
            DWORD slot = static_cast<DWORD>(g_p2.inputMode - P2_PAD2 + 1);
            std::snprintf(padTag, sizeof(padTag), readPad(slot, &st) ? " [OK]" : " [Off]");
        }

        labels[1] = "Jogador 2 Local";
        values[1] = g_p2.active ? "< Ativo >" : "< Desligado >";

        labels[2] = "Modo de Tela";
        values[2] = std::string("< ") + kSplitModeNames[g_splitMode.load()] + " >";

        char syncBuf[24]{};
        std::snprintf(syncBuf, sizeof(syncBuf), "< %d frames >", g_splitSettleFrames.load());
        labels[3] = "Sincronia Split";
        values[3] = syncBuf;

        labels[4] = "Controle do J2";
        values[4] = std::string("< ") + kP2ModeNames[g_p2.inputMode] + padTag + " >";

        labels[5] = "Bloquear Teclado no P1";
        values[5] = g_p2.blockP1Kb ? "< Sim >" : "< Nao >";

        labels[6] = "Trazer J2 (Jason/Lucia)";
        values[6] = "[Enter]";

        labels[7] = "P2: Entrar/Sair do Meu Carro";
        values[7] = "[Enter]";

        labels[8] = "Dar Armas ao Jogador 2";
        values[8] = "[Enter]";
    }

    float ry = y + headerH;
    for (int i = 0; i < count; ++i) {
        bool sel = (i == g_menuIdx);
        if (sel) {
            drawRect(x + 0.005f, ry, w - 0.010f, rowH - 0.003f, 0x1E3A8AE0u);
        } else if (i % 2 == 1) {
            drawRect(x + 0.005f, ry, w - 0.010f, rowH - 0.003f, 0xFFFFFF0Cu);
        }
        uint32_t col = sel ? 0xFFFFFFFFu : 0xCBD5E1FFu;
        uint32_t valCol = sel ? 0x7DD3FCFFu : 0x94A3B8FFu;
        if (g_menuTab == 0 && i == 3 && g_bindingPttKey.load()) {
            valCol = 0xFBBF24FFu;
        }
        drawText(labels[i].c_str(), x + 0.012f, ry + 0.006f, 0.0155f, col, 0);
        drawText(values[i].c_str(), x + w - 0.012f, ry + 0.006f, 0.0155f, valCol, 2);
        ry += rowH;
    }

    float fy = y + totalH - footerH + 0.004f;
    drawRect(x + 0.005f, fy - 0.004f, w - 0.010f, 0.001f, 0x334155FFu);
    drawText("Setas/Num: Navegar | Enter: Selecionar | F8: Fechar",
             x + 0.010f, fy + 0.002f, 0.0125f, 0x94A3B8FFu, 0);

    const char* help = "";
    if (g_menuTab == 0) {
        help = "Online: T Chat | Y Entrar Evento | F6 Conectar | F11 Ir Largada/Amigo";
    } else if (g_p2.inputMode == P2_KB_WASD) {
        help = "J2 WASD: Mover | Q/R: Cam | Shift: Correr | Espaco: Pular | F: Carro | E: Lutar";
    } else if (g_p2.inputMode == P2_KB_IJKL) {
        help = "J2 IJKL: Mover | ,/.: Cam | RShift/H: Correr | N: Pular | O: Carro | U: Lutar";
    } else {
        help = "J2 Pad: Analog Esq/Dir | A: Correr | X: Pular | Y: Carro | B/RT: Lutar";
    }
    drawText(help, x + 0.010f, fy + 0.023f, 0.012f, 0x7DD3FCFFu, 0);
}

// ---------------------------------------------------------------------------
// Keyboard & Script Fiber Entry
// ---------------------------------------------------------------------------
std::mutex g_f8Mutex;
uint64_t g_lastF8Ms = 0;

void toggleMenuDebounced(const char* source) {
    uint64_t now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lk(g_f8Mutex);
        if (now - g_lastF8Ms < 300) return;
        g_lastF8Ms = now;
    }
    bool next = !g_menuOpen.load();
    if (!next) g_bindingPttKey.store(false);
    g_menuOpen.store(next);
    logMsg("ViceMP: Menu F8 %s (%s)", next ? "aberto" : "fechado", source);
}

void pushNav(MenuNavAction a) {
    std::lock_guard<std::mutex> lk(g_navMutex);
    g_navQueue.push_back(a);
}

void popLastUtf8Char(std::string& s) {
    while (!s.empty()) {
        unsigned char c = static_cast<unsigned char>(s.back());
        s.pop_back();
        if ((c & 0xC0) != 0x80) break;
    }
}

void onKey(DWORD key, WORD /*repeats*/, BYTE scanCode, BOOL /*isExtended*/,
           BOOL /*isWithAlt*/, BOOL wasDownBefore, BOOL isUpNow) {
    if (key < 256) {
        g_keyDown[key].store(!isUpNow);
    }
    if (isUpNow || wasDownBefore) return;

    if (key == VK_F8) {
        toggleMenuDebounced("ViceHook");
        return;
    }

    if (g_bindingPttKey.load()) {
        if (key == VK_ESCAPE) {
            g_bindingPttKey.store(false);
            showNotification("ViceMP: Alteracao de tecla cancelada");
            return;
        }
        if (key > 0 && key < 256 && key != VK_F8) {
            g_voicePttKey.store(static_cast<int>(key));
            g_bindingPttKey.store(false);
            saveVoiceConfig(g_voiceMode.load(), static_cast<int>(key), g_voiceVolume.load());
            showNotification(("Tecla de voz definida: " + vkToName(static_cast<int>(key))).c_str());
        }
        return;
    }

    if (g_chatTyping.load()) {
        if (key == VK_ESCAPE) {
            g_chatTyping.store(false);
            std::lock_guard<std::mutex> lk(g_chatMutex);
            g_chatInput.clear();
            return;
        }
        if (key == VK_RETURN) {
            g_chatTyping.store(false);
            g_chatSubmitReq.store(true);
            return;
        }
        if (key == VK_BACK) {
            std::lock_guard<std::mutex> lk(g_chatMutex);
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
                    std::lock_guard<std::mutex> lk(g_chatMutex);
                    for (int i = 0; i < bytes; ++i) {
                        unsigned char ch = static_cast<unsigned char>(u8[i]);
                        if (ch >= 32 && g_chatInput.size() < 110) {
                            g_chatInput.push_back(static_cast<char>(ch));
                        }
                    }
                }
            }
        }
        return;
    }

    if (g_menuOpen.load()) {
        if (key == VK_UP || key == VK_NUMPAD8 || key == VK_GAMEPAD_DPAD_UP) {
            pushNav(NAV_UP);
        } else if (key == VK_DOWN || key == VK_NUMPAD2 || key == VK_GAMEPAD_DPAD_DOWN) {
            pushNav(NAV_DOWN);
        } else if (key == VK_LEFT || key == VK_NUMPAD4 || key == VK_GAMEPAD_DPAD_LEFT) {
            pushNav(NAV_LEFT);
        } else if (key == VK_RIGHT || key == VK_NUMPAD6 || key == VK_GAMEPAD_DPAD_RIGHT) {
            pushNav(NAV_RIGHT);
        } else if (key == VK_RETURN || key == VK_NUMPAD5 || key == VK_GAMEPAD_A) {
            pushNav(NAV_SELECT);
        } else if (key == VK_BACK || key == VK_ESCAPE || key == VK_GAMEPAD_B) {
            pushNav(NAV_CLOSE);
        }
        return;
    }

    if (key == 'T') {
        if (!g_showHud.load()) {
            g_showHud.store(true);
        }
        {
            std::lock_guard<std::mutex> lk(g_chatMutex);
            g_chatInput.clear();
        }
        g_chatTyping.store(true);
    } else if (key == 'Y') {
        if (g_evt.phase == dmp::EVT_PHASE_LOBBY) {
            triggerEventAction(dmp::EVT_ACT_JOIN);
        }
    } else if (key == VK_F6) {
        g_reqToggleConnect.store(true);
    } else if (key == VK_F5) {
        bool next = !g_showHud.load();
        g_showHud.store(next);
        showNotification(next ? "ViceMP: HUD e Chat ativados" : "ViceMP: HUD oculto");
    } else if (key == VK_F11) {
        g_reqTeleportNearest.store(true);
    }
}

void pollSpecialKeys(bool focused) {
    if (!focused) {
        for (int i = 0; i < 256; ++i) g_keyDown[i].store(false);
    }
    static bool wasF8 = false;
    bool down = focused && ((GetAsyncKeyState(VK_F8) & 0x8000) != 0);
    if (down && !wasF8) {
        toggleMenuDebounced("GetAsyncKeyState");
    }
    wasF8 = down;

    if (focused && g_bindingPttKey.load()) {
        static constexpr int kMouseBtns[] = {VK_XBUTTON1, VK_XBUTTON2, VK_MBUTTON};
        for (int vk : kMouseBtns) {
            if ((GetAsyncKeyState(vk) & 0x8000) != 0) {
                g_voicePttKey.store(vk);
                g_bindingPttKey.store(false);
                saveVoiceConfig(g_voiceMode.load(), vk, g_voiceVolume.load());
                showNotification(("Tecla de voz definida: " + vkToName(vk)).c_str());
                break;
            }
        }
    }
}

void scriptMain() {
    g_cfg = loadConfig();
    g_showHud.store(g_cfg.showHud);
    g_voiceMode.store(g_cfg.voiceMode);
    g_voicePttKey.store(g_cfg.voicePttKey);
    g_voiceVolume.store(g_cfg.voiceVolume);
    VoiceEngine::start();

    bool autoConnectDone = false;
    uint64_t lastFrameMs = GetTickCount64();
    uint64_t fpsWindowMs = lastFrameMs;
    uint32_t fpsFrames = 0;

    logMsg("ViceMP: Co-op, Chat, Voz & Eventos carregado (game %u, hook 0x%X)",
           getGameVersion(), getHookVersion());

    while (true) {
        uint64_t now = GetTickCount64();
        ++fpsFrames;
        if (now - fpsWindowMs >= 1000) {
            g_gameFps.store(static_cast<float>(fpsFrames) * 1000.0f / static_cast<float>(now - fpsWindowMs));
            fpsWindowMs = now;
            fpsFrames = 0;
        }
        float dt = static_cast<float>(now - lastFrameMs) / 1000.0f;
        lastFrameMs = now;
        if (dt < 0.001f) dt = 0.001f;
        if (dt > 0.1f) dt = 0.1f;

        bool focused = gameHasFocus();
        pollSpecialKeys(focused);
        processMenuNavigation();

        if (g_chatTyping.load() && focused) {
            blockGameInput(VH_BLOCK_KEYBOARD);
        }

        Ped me = PLAYER::PLAYER_PED_ID();
        bool playerReady = me.valid() && ENTITY::DOES_ENTITY_EXIST(me);

        if (!autoConnectDone && playerReady) {
            autoConnectDone = true;
            if (g_cfg.autoConnect) {
                startNetwork();
            } else {
                showNotification("ViceMP pronto! F8 Menu | T Chat | F6 Online");
            }
        }

        if (g_reqToggleConnect.exchange(false)) {
            if (g_netRunning.load()) {
                stopNetwork();
                cleanupAllVisuals();
                showNotification("ViceMP: Desconectado");
            } else {
                startNetwork();
                showNotification(("ViceMP: Conectando em " + g_cfg.serverIp).c_str());
            }
        }

        Vector3 localPos{};
        if (playerReady) {
            captureLocalState(dt, localPos);
            updateLocalP2(dt, focused);
        }
        updateMapEvent(dt, me, playerReady);
        processChatSubmit(localPos);
        updateSplitscreen(focused, playerReady);

        if (g_reqTeleportNearest.exchange(false)) {
            teleportToEventOrFriend(localPos);
        }

        if (g_netRunning.load()) {
            syncRemoteEntities(dt, localPos);
            syncClockIfNeeded();
        } else if (!g_visuals.empty()) {
            cleanupAllVisuals();
        }

        bool splitActiveNow = g_splitOverlayShow.load() && !g_menuOpen.load();
        if (!splitActiveNow) {
            drawNametags(localPos);
            drawHud(localPos);
            drawTextChat();
            drawMapEventHud(localPos);
        }
        drawCoopMenu();

        WAIT(0);
    }
}

HANDLE g_instanceMutex = nullptr;
bool g_ownsInstance = false;

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        char mtxName[64]{};
        std::snprintf(mtxName, sizeof(mtxName), "Local\\ViceMP_PID_%lu", GetCurrentProcessId());
        g_instanceMutex = CreateMutexA(nullptr, FALSE, mtxName);
        if (g_instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(g_instanceMutex);
            g_instanceMutex = nullptr;
            g_ownsInstance = false;
            return TRUE;
        }
        g_ownsInstance = true;
        scriptRegister(module, scriptMain);
        keyboardHandlerRegister(onKey);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_ownsInstance) {
            stopSplitThread();
            VoiceEngine::stop();
            stopNetwork();
            keyboardHandlerUnregister(onKey);
            scriptUnregister(module);
            g_ownsInstance = false;
        }
        if (g_instanceMutex) {
            CloseHandle(g_instanceMutex);
            g_instanceMutex = nullptr;
        }
    }
    return TRUE;
}
