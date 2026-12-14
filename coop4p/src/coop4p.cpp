#include <windows.h>
#include <xinput.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../../sdk/inc/main.h"
#include "../../sdk/inc/types.h"
#include "../../sdk/inc/natives.h"

namespace {

constexpr uint64_t kFallbackPedModelKey = 0x32EDCFD0174003E8ull;
constexpr float kDegToRad = 0.017453292519943295f;
constexpr int kMaxClones = 3;  // P2, P3, P4 (P1 = native Story Mode protagonist)

constexpr uint32_t kPlayerColors[4] = {
    0x38BDF8FFu,  // P1: Cyan
    0xF43F5EFFu,  // P2: Neon Pink
    0x22C55EFFu,  // P3: Green
    0xFB923CFF,   // P4: Orange
};

enum DeviceType : int {
    DEV_AUTO = 0,
    DEV_PAD0 = 1,
    DEV_PAD1 = 2,
    DEV_PAD2 = 3,
    DEV_PAD3 = 4,
    DEV_KB_WASD = 5,
    DEV_KB_IJKL = 6,
    DEV_NONE = 7,
    DEV_COUNT = 8,
};

enum HealthBarMode : int {
    HB_BOTH = 0,
    HB_HUD = 1,
    HB_OVERHEAD = 2,
    HB_OFF = 3,
    HB_COUNT = 4,
};

enum ReviveMode : int {
    REV_MANUAL = 0,
    REV_AUTO = 1,
};

struct WeaponGroupDef {
    const char* label;
    uint32_t groupHash;
};

struct CoopConfig {
    bool friendlyFire = false;
    int reviveMode = REV_MANUAL;
    int healthBars = HB_BOTH;
    bool ammoDisplay = true;
    bool infiniteAmmo = false;
    bool dynamicCamera = true;
    bool useSecondaryProtagP2 = false;
    int slotDevices[kMaxClones] = {DEV_AUTO, DEV_AUTO, DEV_AUTO};
};

struct PlayerInput {
    float moveX = 0.0f;
    float moveY = 0.0f;
    float rightStickX = 0.0f;
    float rightStickY = 0.0f;
    float throttle = 0.0f;
    float brake = 0.0f;
    bool sprint = false;
    bool walk = false;
    bool aimHeld = false;
    bool fireHeld = false;
    bool fireEdge = false;
    bool jumpEdge = false;
    bool vehEdge = false;
    bool cycleWeaponEdge = false;
    bool targetPrevEdge = false;
    bool targetNextEdge = false;
    bool reviveEdge = false;
    bool handbrake = false;
};

struct CoopSlot {
    int slotIndex = 0;  // 0=P2, 1=P3, 2=P4
    bool active = false;
    bool downed = false;
    bool isSecondaryProtag = false;
    Ped ped{};
    uint64_t modelKey = 0;
    uint64_t downedAtMs = 0;
    Entity lockedTarget{};
    int weaponGroupIdx = 0;

    bool wasMoving = false;
    float lastDirX = 0.0f;
    float lastDirY = 0.0f;
    float lastBlend = 0.0f;
    uint64_t lastMoveTaskMs = 0;
    uint64_t lastVehTaskMs = 0;
    uint64_t lastShotMs = 0;
    float aimYaw = 0.0f;

    bool prevFire = false;
    bool prevJump = false;
    bool prevVeh = false;
    bool prevCycle = false;
    bool prevPrevTarget = false;
    bool prevNextTarget = false;
    bool prevRevive = false;
    bool stickSwitched = false;
};

struct SharedCamState {
    int handle = -1;
    bool active = false;
    bool initialized = false;
    float yaw = 0.0f;
    Vector3 pos{};
    Vector3 lookAt{};
};

HMODULE g_module = nullptr;
std::string g_iniPath;
CoopConfig g_cfg{};
CoopSlot g_slots[kMaxClones]{};
SharedCamState g_cam{};

// -1 = disabled, 0..2 = testing P2..P4 with P1's Pad0/WASD
int g_testingSlot = -1;

// Keyboard state & menu state (updated on script thread by ViceHook)
std::atomic<bool> g_vimpStandby{false};
std::atomic<bool> g_keyDown[256]{};

bool isViMpLoaded() {
    return GetModuleHandleA("vimp.asi") != nullptr;
}
std::atomic<bool> g_menuOpen{false};
int g_menuCursor = 0;
bool g_prevPadToggle = false;
bool g_prevPadUp = false;
bool g_prevPadDown = false;
bool g_prevPadLeft = false;
bool g_prevPadRight = false;
bool g_prevPadAccept = false;
bool g_prevPadBack = false;
bool g_prevP1Revive = false;
bool g_ctrlPressed[10]{};

// ---------------------------------------------------------------------------
// Math & Utility Helpers
// ---------------------------------------------------------------------------
uint32_t joaat(const char* s) {
    if (!s) return 0;
    uint32_t hash = 0;
    while (*s) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        hash += static_cast<uint8_t>(c);
        hash += (hash << 10);
        hash ^= (hash >> 6);
    }
    hash += (hash << 3);
    hash ^= (hash >> 11);
    hash += (hash << 15);
    return hash;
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

uint64_t getEntityModel64(Entity e) {
    if (!e.valid()) return 0;
    return vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, e);
}

bool gameHasFocus() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return fg != nullptr && pid == GetCurrentProcessId();
}

void resolveIniPath(HMODULE mod) {
    char buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameA(mod, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        g_iniPath = "Coop4P.ini";
        return;
    }
    std::string p(buf, n);
    size_t slash = p.find_last_of("\\/");
    if (slash == std::string::npos) {
        g_iniPath = "Coop4P.ini";
    } else {
        g_iniPath = p.substr(0, slash + 1) + "Coop4P.ini";
    }
}

const char* deviceToIni(int dev) {
    switch (dev) {
        case DEV_PAD0: return "pad0";
        case DEV_PAD1: return "pad1";
        case DEV_PAD2: return "pad2";
        case DEV_PAD3: return "pad3";
        case DEV_KB_WASD: return "kb_wasd";
        case DEV_KB_IJKL: return "kb_ijkl";
        case DEV_NONE: return "none";
        default: return "auto";
    }
}

int iniToDevice(const char* s) {
    if (!s) return DEV_AUTO;
    if (_stricmp(s, "pad0") == 0) return DEV_PAD0;
    if (_stricmp(s, "pad1") == 0) return DEV_PAD1;
    if (_stricmp(s, "pad2") == 0) return DEV_PAD2;
    if (_stricmp(s, "pad3") == 0) return DEV_PAD3;
    if (_stricmp(s, "kb_wasd") == 0) return DEV_KB_WASD;
    if (_stricmp(s, "kb_ijkl") == 0) return DEV_KB_IJKL;
    if (_stricmp(s, "none") == 0) return DEV_NONE;
    return DEV_AUTO;
}

const char* deviceDisplayName(int dev) {
    switch (dev) {
        case DEV_PAD0: return "Controle 1 (Pad0)";
        case DEV_PAD1: return "Controle 2 (Pad1)";
        case DEV_PAD2: return "Controle 3 (Pad2)";
        case DEV_PAD3: return "Controle 4 (Pad3)";
        case DEV_KB_WASD: return "Teclado + Mouse";
        case DEV_KB_IJKL: return "Teclado (IJKL)";
        case DEV_NONE: return "Desativado";
        default: return "Automatico";
    }
}

const char* deviceShortTag(int dev) {
    switch (dev) {
        case DEV_PAD0: return "PAD1";
        case DEV_PAD1: return "PAD2";
        case DEV_PAD2: return "PAD3";
        case DEV_PAD3: return "PAD4";
        case DEV_KB_WASD: return "WASD";
        case DEV_KB_IJKL: return "IJKL";
        case DEV_NONE: return "OFF";
        default: return "AUTO";
    }
}

const char* healthBarModeName(int mode) {
    switch (mode) {
        case HB_HUD: return "HUD Lateral";
        case HB_OVERHEAD: return "Sobre a Cabeca";
        case HB_OFF: return "Desligado";
        default: return "Ambas";
    }
}

void saveConfig() {
    if (g_iniPath.empty()) return;
    WritePrivateProfileStringA("coop4p", "friendly_fire", g_cfg.friendlyFire ? "1" : "0", g_iniPath.c_str());
    WritePrivateProfileStringA("coop4p", "clone_revive", g_cfg.reviveMode == REV_AUTO ? "auto" : "manual", g_iniPath.c_str());

    const char* hb = "both";
    if (g_cfg.healthBars == HB_HUD) hb = "hud";
    else if (g_cfg.healthBars == HB_OVERHEAD) hb = "overhead";
    else if (g_cfg.healthBars == HB_OFF) hb = "off";
    WritePrivateProfileStringA("coop4p", "health_bars", hb, g_iniPath.c_str());

    WritePrivateProfileStringA("coop4p", "ammo_display", g_cfg.ammoDisplay ? "1" : "0", g_iniPath.c_str());
    WritePrivateProfileStringA("coop4p", "infinite_ammo", g_cfg.infiniteAmmo ? "1" : "0", g_iniPath.c_str());
    WritePrivateProfileStringA("coop4p", "dynamic_camera", g_cfg.dynamicCamera ? "1" : "0", g_iniPath.c_str());
    WritePrivateProfileStringA("coop4p", "use_secondary_protag_p2", g_cfg.useSecondaryProtagP2 ? "1" : "0", g_iniPath.c_str());
    WritePrivateProfileStringA("coop4p", "p2_device", deviceToIni(g_cfg.slotDevices[0]), g_iniPath.c_str());
    WritePrivateProfileStringA("coop4p", "p3_device", deviceToIni(g_cfg.slotDevices[1]), g_iniPath.c_str());
    WritePrivateProfileStringA("coop4p", "p4_device", deviceToIni(g_cfg.slotDevices[2]), g_iniPath.c_str());
}

void loadConfig() {
    g_cfg = CoopConfig{};
    if (g_iniPath.empty()) return;

    DWORD attr = GetFileAttributesA(g_iniPath.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        saveConfig();
        return;
    }

    g_cfg.friendlyFire = GetPrivateProfileIntA("coop4p", "friendly_fire", 0, g_iniPath.c_str()) != 0;

    char revBuf[32]{};
    GetPrivateProfileStringA("coop4p", "clone_revive", "manual", revBuf, sizeof(revBuf), g_iniPath.c_str());
    g_cfg.reviveMode = (_stricmp(revBuf, "auto") == 0) ? REV_AUTO : REV_MANUAL;

    char hbBuf[32]{};
    GetPrivateProfileStringA("coop4p", "health_bars", "both", hbBuf, sizeof(hbBuf), g_iniPath.c_str());
    if (_stricmp(hbBuf, "hud") == 0) g_cfg.healthBars = HB_HUD;
    else if (_stricmp(hbBuf, "overhead") == 0) g_cfg.healthBars = HB_OVERHEAD;
    else if (_stricmp(hbBuf, "off") == 0) g_cfg.healthBars = HB_OFF;
    else g_cfg.healthBars = HB_BOTH;

    g_cfg.ammoDisplay = GetPrivateProfileIntA("coop4p", "ammo_display", 1, g_iniPath.c_str()) != 0;
    g_cfg.infiniteAmmo = GetPrivateProfileIntA("coop4p", "infinite_ammo", 0, g_iniPath.c_str()) != 0;
    g_cfg.dynamicCamera = GetPrivateProfileIntA("coop4p", "dynamic_camera", 1, g_iniPath.c_str()) != 0;
    g_cfg.useSecondaryProtagP2 = GetPrivateProfileIntA("coop4p", "use_secondary_protag_p2", 0, g_iniPath.c_str()) != 0;

    char devBuf[32]{};
    GetPrivateProfileStringA("coop4p", "p2_device", "auto", devBuf, sizeof(devBuf), g_iniPath.c_str());
    g_cfg.slotDevices[0] = iniToDevice(devBuf);
    GetPrivateProfileStringA("coop4p", "p3_device", "auto", devBuf, sizeof(devBuf), g_iniPath.c_str());
    g_cfg.slotDevices[1] = iniToDevice(devBuf);
    GetPrivateProfileStringA("coop4p", "p4_device", "auto", devBuf, sizeof(devBuf), g_iniPath.c_str());
    g_cfg.slotDevices[2] = iniToDevice(devBuf);
}

// ---------------------------------------------------------------------------
// Input Backend (Dynamic XInput + WinMM Fallback + Keyboard)
// ---------------------------------------------------------------------------
using PfnXInputGetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

bool readPadState(DWORD padIndex, XINPUT_STATE* out) {
    if (!out || padIndex >= 4) return false;
    static PfnXInputGetState fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE mod = GetModuleHandleA("xinput1_4.dll");
        if (!mod) mod = LoadLibraryA("xinput1_4.dll");
        if (!mod) mod = LoadLibraryA("xinput9_1_0.dll");
        if (!mod) mod = LoadLibraryA("xinput1_3.dll");
        if (mod) fn = reinterpret_cast<PfnXInputGetState>(GetProcAddress(mod, "XInputGetState"));
    }

    if (fn && fn(padIndex, out) == ERROR_SUCCESS) {
        return true;
    }

    // Fallback to WinMM joystick for generic USB/DirectInput pads
    JOYINFOEX jex{};
    jex.dwSize = sizeof(jex);
    jex.dwFlags = JOY_RETURNALL;
    if (joyGetPosEx(JOYSTICKID1 + padIndex, &jex) == JOYERR_NOERROR) {
        std::memset(out, 0, sizeof(*out));
        out->Gamepad.sThumbLX = static_cast<SHORT>(std::clamp<LONG>(static_cast<LONG>(jex.dwXpos) - 32768, -32768, 32767));
        out->Gamepad.sThumbLY = static_cast<SHORT>(std::clamp<LONG>(32767 - static_cast<LONG>(jex.dwYpos), -32768, 32767));
        out->Gamepad.sThumbRX = static_cast<SHORT>(std::clamp<LONG>(static_cast<LONG>(jex.dwZpos) - 32768, -32768, 32767));
        out->Gamepad.sThumbRY = static_cast<SHORT>(std::clamp<LONG>(32767 - static_cast<LONG>(jex.dwRpos), -32768, 32767));
        if (jex.dwButtons & JOY_BUTTON1) out->Gamepad.wButtons |= XINPUT_GAMEPAD_A;
        if (jex.dwButtons & JOY_BUTTON2) out->Gamepad.wButtons |= XINPUT_GAMEPAD_B;
        if (jex.dwButtons & JOY_BUTTON3) out->Gamepad.wButtons |= XINPUT_GAMEPAD_X;
        if (jex.dwButtons & JOY_BUTTON4) out->Gamepad.wButtons |= XINPUT_GAMEPAD_Y;
        if (jex.dwButtons & JOY_BUTTON5) out->Gamepad.wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        if (jex.dwButtons & JOY_BUTTON6) out->Gamepad.wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if (jex.dwButtons & JOY_BUTTON7) out->Gamepad.bLeftTrigger = 255;
        if (jex.dwButtons & JOY_BUTTON8) out->Gamepad.bRightTrigger = 255;
        return true;
    }
    return false;
}

bool isKeyPressed(int vk) {
    if (vk < 0 || vk >= 256) return false;
    return g_keyDown[vk].load() || ((GetAsyncKeyState(vk) & 0x8000) != 0);
}

int resolveEffectiveDevice(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= kMaxClones) return DEV_NONE;

    if (g_testingSlot == slotIdx) {
        XINPUT_STATE tmp{};
        return readPadState(0, &tmp) ? DEV_PAD0 : DEV_KB_WASD;
    }

    int cfgDev = g_cfg.slotDevices[slotIdx];
    if (cfgDev != DEV_AUTO) return cfgDev;

    // Track already claimed pad indices (slots 1..3; slot 0 belongs to P1)
    bool usedPad[4] = {true, false, false, false};
    for (int i = 0; i < kMaxClones; ++i) {
        if (i == slotIdx || !g_slots[i].active) continue;
        int d = g_cfg.slotDevices[i];
        if (d >= DEV_PAD0 && d <= DEV_PAD3) usedPad[d - DEV_PAD0] = true;
    }

    XINPUT_STATE tmp{};
    for (int p = 1; p <= 3; ++p) {
        if (!usedPad[p] && readPadState(static_cast<DWORD>(p), &tmp)) {
            return DEV_PAD0 + p;
        }
    }

    // Immediate keyboard fallback for P2 if no extra controller is attached
    if (slotIdx == 0) return DEV_KB_IJKL;
    return DEV_NONE;
}

float normThumb(SHORT raw, float deadzone = 0.22f) {
    float f = static_cast<float>(raw) / 32767.0f;
    if (std::fabs(f) < deadzone) return 0.0f;
    return std::clamp(f, -1.0f, 1.0f);
}

PlayerInput readSlotInput(CoopSlot& slot, bool focused) {
    PlayerInput in{};
    int dev = resolveEffectiveDevice(slot.slotIndex);
    if (!focused || g_menuOpen.load() || dev == DEV_NONE) {
        slot.prevFire = false;
        slot.prevJump = false;
        slot.prevVeh = false;
        slot.prevCycle = false;
        slot.prevPrevTarget = false;
        slot.prevNextTarget = false;
        slot.prevRevive = false;
        slot.stickSwitched = false;
        return in;
    }

    bool jumpNow = false;
    bool vehNow = false;
    bool cycleNow = false;
    bool prevTargetNow = false;
    bool nextTargetNow = false;
    bool reviveNow = false;

    if (dev >= DEV_PAD0 && dev <= DEV_PAD3) {
        XINPUT_STATE st{};
        if (readPadState(static_cast<DWORD>(dev - DEV_PAD0), &st)) {
            in.moveX = normThumb(st.Gamepad.sThumbLX);
            in.moveY = normThumb(st.Gamepad.sThumbLY);
            in.rightStickX = normThumb(st.Gamepad.sThumbRX, 0.28f);
            in.rightStickY = normThumb(st.Gamepad.sThumbRY, 0.28f);
            in.throttle = static_cast<float>(st.Gamepad.bRightTrigger) / 255.0f;
            in.brake = static_cast<float>(st.Gamepad.bLeftTrigger) / 255.0f;

            WORD b = st.Gamepad.wButtons;
            in.sprint = (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_LEFT_THUMB)) != 0;
            jumpNow = (b & XINPUT_GAMEPAD_X) != 0;
            vehNow = (b & XINPUT_GAMEPAD_Y) != 0;
            cycleNow = (b & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
            reviveNow = (b & XINPUT_GAMEPAD_B) != 0;
            in.handbrake = (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_RIGHT_SHOULDER)) != 0;
            in.aimHeld = (st.Gamepad.bLeftTrigger > 60);
            in.fireHeld = (st.Gamepad.bRightTrigger > 80);

            if (in.aimHeld) {
                if (in.rightStickX < -0.55f && !slot.stickSwitched) {
                    prevTargetNow = true;
                    slot.stickSwitched = true;
                } else if (in.rightStickX > 0.55f && !slot.stickSwitched) {
                    nextTargetNow = true;
                    slot.stickSwitched = true;
                } else if (std::fabs(in.rightStickX) < 0.25f) {
                    slot.stickSwitched = false;
                }
            } else {
                slot.stickSwitched = false;
            }
        }
    } else if (dev == DEV_KB_WASD) {
        if (isKeyPressed('W')) in.moveY += 1.0f;
        if (isKeyPressed('S')) in.moveY -= 1.0f;
        if (isKeyPressed('D')) in.moveX += 1.0f;
        if (isKeyPressed('A')) in.moveX -= 1.0f;
        in.sprint = isKeyPressed(VK_LSHIFT) || isKeyPressed(VK_SHIFT);
        in.walk = isKeyPressed(VK_LMENU);
        jumpNow = isKeyPressed(VK_SPACE);
        in.handbrake = jumpNow;
        vehNow = isKeyPressed('F');
        cycleNow = isKeyPressed(VK_TAB);
        in.aimHeld = isKeyPressed(VK_RBUTTON) || isKeyPressed('C');
        in.fireHeld = isKeyPressed(VK_LBUTTON) || isKeyPressed('G');
        if (in.aimHeld) {
            prevTargetNow = isKeyPressed('Q');
            nextTargetNow = isKeyPressed('E');
        } else {
            reviveNow = isKeyPressed('E');
        }
        in.throttle = in.moveY > 0.0f ? in.moveY : 0.0f;
        in.brake = in.moveY < 0.0f ? -in.moveY : 0.0f;
    } else if (dev == DEV_KB_IJKL) {
        if (isKeyPressed('I')) in.moveY += 1.0f;
        if (isKeyPressed('K')) in.moveY -= 1.0f;
        if (isKeyPressed('L')) in.moveX += 1.0f;
        if (isKeyPressed('J')) in.moveX -= 1.0f;
        in.sprint = isKeyPressed(VK_RSHIFT);
        jumpNow = isKeyPressed('N') || isKeyPressed(VK_RCONTROL);
        in.handbrake = jumpNow;
        vehNow = isKeyPressed('H');
        cycleNow = isKeyPressed('P');
        in.aimHeld = isKeyPressed('U');
        in.fireHeld = isKeyPressed('O');
        prevTargetNow = isKeyPressed(VK_OEM_COMMA);
        nextTargetNow = isKeyPressed(VK_OEM_PERIOD);
        reviveNow = isKeyPressed('M');
        in.throttle = in.moveY > 0.0f ? in.moveY : 0.0f;
        in.brake = in.moveY < 0.0f ? -in.moveY : 0.0f;
    }

    in.fireEdge = in.fireHeld && !slot.prevFire;
    in.jumpEdge = jumpNow && !slot.prevJump;
    in.vehEdge = vehNow && !slot.prevVeh;
    in.cycleWeaponEdge = cycleNow && !slot.prevCycle;
    in.targetPrevEdge = prevTargetNow && !slot.prevPrevTarget;
    in.targetNextEdge = nextTargetNow && !slot.prevNextTarget;
    in.reviveEdge = reviveNow && !slot.prevRevive;

    slot.prevFire = in.fireHeld;
    slot.prevJump = jumpNow;
    slot.prevVeh = vehNow;
    slot.prevCycle = cycleNow;
    slot.prevPrevTarget = prevTargetNow;
    slot.prevNextTarget = nextTargetNow;
    slot.prevRevive = reviveNow;
    return in;
}

// ---------------------------------------------------------------------------
// Weapon & Relationship Helpers
// ---------------------------------------------------------------------------
const WeaponGroupDef kWeaponGroups[] = {
    {"Pistola", joaat("GROUP_PISTOL")},
    {"Submetralhadora", joaat("GROUP_SMG")},
    {"Escopeta", joaat("GROUP_SHOTGUN")},
    {"Rifle", joaat("GROUP_RIFLE")},
    {"Sniper", joaat("GROUP_SNIPER")},
};
constexpr int kNumWeaponGroups = static_cast<int>(sizeof(kWeaponGroups) / sizeof(kWeaponGroups[0]));

void applyFriendlyFireToSlot(CoopSlot& slot, Ped p1) {
    if (!slot.active || !slot.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(slot.ped)) return;
    Hash p1Rel = (p1.valid() && ENTITY::DOES_ENTITY_EXIST(p1)) ? PED::GET_PED_RELATIONSHIP_GROUP_HASH(p1) : 0;
    if (p1Rel != 0) {
        PED::SET_PED_RELATIONSHIP_GROUP_HASH(slot.ped, p1Rel);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP(slot.ped, g_cfg.friendlyFire ? TRUE : FALSE, p1Rel);
    }
    ENTITY::SET_ENTITY_CAN_BE_DAMAGED(slot.ped, slot.downed ? FALSE : TRUE);
}

void equipBasicLoadout(CoopSlot& slot) {
    if (!slot.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(slot.ped)) return;
    WEAPON::_GIVE_WEAPON_COLLECTION_TO_PED(slot.ped, joaat("LOADOUT_CHEAT_BASIC_WEAPONS"), joaat("loadout"));
    WEAPON::SET_PED_INFINITE_AMMO_CLIP(slot.ped, g_cfg.infiniteAmmo ? TRUE : FALSE);
    Hash best = WEAPON::GET_BEST_PED_WEAPON(slot.ped, FALSE, FALSE);
    if (best != 0) {
        WEAPON::SET_CURRENT_PED_WEAPON(slot.ped, best, TRUE, 0, TRUE, FALSE, 0);
    }
}

void applyFriendlyFireAndAmmoToAll(Ped p1) {
    for (int i = 0; i < kMaxClones; ++i) {
        if (!g_slots[i].active || !g_slots[i].ped.valid() || !ENTITY::DOES_ENTITY_EXIST(g_slots[i].ped)) continue;
        applyFriendlyFireToSlot(g_slots[i], p1);
        WEAPON::SET_PED_INFINITE_AMMO_CLIP(g_slots[i].ped, g_cfg.infiniteAmmo ? TRUE : FALSE);
    }
}

// ---------------------------------------------------------------------------
// Clone Lifecycle (Spawn / Remove / Revive / Reunite / Appearance)
// ---------------------------------------------------------------------------
void configureClonePed(CoopSlot& slot, Ped p1) {
    Ped ped = slot.ped;
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(ped, TRUE, TRUE);
    ENTITY::FREEZE_ENTITY_POSITION(ped, FALSE);
    ENTITY::SET_ENTITY_COLLISION(ped, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_VISIBLE(ped, TRUE);
    ENTITY::RESET_ENTITY_ALPHA(ped);
    ENTITY::SET_ENTITY_INVINCIBLE(ped, FALSE);

    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, TRUE);
    PED::SET_PED_CAN_RAGDOLL(ped, TRUE);
    PED::SET_PED_FLEE_ATTRIBUTES(ped, 0, FALSE);
    PED::SET_PED_COMBAT_ATTRIBUTES(ped, 46, TRUE);
    PED::SET_PED_ACCURACY(ped, 75);
    PED::SET_PED_MAX_HEALTH(ped, 200);
    ENTITY::SET_ENTITY_HEALTH(ped, 200, Entity{}, FALSE, FALSE);

    applyFriendlyFireToSlot(slot, p1);
    equipBasicLoadout(slot);
}

void teleportPedNear(Ped ped, Ped target, float rightOff, float fwdOff) {
    if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped) || !target.valid() || !ENTITY::DOES_ENTITY_EXIST(target)) return;
    Vehicle v = PED::GET_VEHICLE_PED_IS_USING(ped, FALSE);
    if (v.valid() && ENTITY::DOES_ENTITY_EXIST(v)) {
        PED::_WARP_PED_OUT_OF_VEHICLE(ped);
    }
    if (ENTITY::IS_ENTITY_ATTACHED(ped)) {
        ENTITY::DETACH_ENTITY(ped, TRUE, TRUE);
    }
    Vector3 pos = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(target, makeVec(rightOff, fwdOff, 0.0f));
    STREAMING::REQUEST_COLLISION_AT_COORD(pos);
    ENTITY::FREEZE_ENTITY_POSITION(ped, FALSE);
    ENTITY::SET_ENTITY_COLLISION(ped, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_VISIBLE(ped, TRUE);
    ENTITY::RESET_ENTITY_ALPHA(ped);
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(ped, TRUE, TRUE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(ped, pos, FALSE, FALSE, FALSE, -1.0f);
    ENTITY::SET_ENTITY_HEADING(ped, ENTITY::GET_ENTITY_HEADING(target));
}

void releaseCamera() {
    if (g_cam.active) {
        if (g_cam.handle >= 0) CAM::SET_CAM_ACTIVE(g_cam.handle, FALSE);
        CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
        g_cam.active = false;
    }
    if (g_cam.handle >= 0) {
        CAM::DESTROY_CAM(g_cam.handle, FALSE);
        g_cam.handle = -1;
    }
    g_cam.initialized = false;
}

int countActiveSlots() {
    int n = 0;
    for (int i = 0; i < kMaxClones; ++i) {
        if (g_slots[i].active) ++n;
    }
    return n;
}

void removeCoopSlot(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= kMaxClones) return;
    CoopSlot& slot = g_slots[slotIdx];
    if (!slot.active && !slot.ped.valid()) return;

    if (slot.ped.valid() && ENTITY::DOES_ENTITY_EXIST(slot.ped)) {
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(slot.ped, TRUE, TRUE);
        ENTITY::SET_ENTITY_INVINCIBLE(slot.ped, FALSE);
        if (slot.isSecondaryProtag) {
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(slot.ped, FALSE);
        } else {
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(slot.ped, TRUE, TRUE);
            ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&slot.ped));
        }
    }

    int keptDeviceIdx = slotIdx;
    slot = CoopSlot{};
    slot.slotIndex = keptDeviceIdx;
    if (g_testingSlot == slotIdx) g_testingSlot = -1;

    if (countActiveSlots() == 0) {
        releaseCamera();
    }

    char msg[64]{};
    std::snprintf(msg, sizeof(msg), "Coop4P: Jogador P%d removido", slotIdx + 2);
    showNotification(msg);
}

bool spawnCoopSlot(int slotIdx, uint64_t overrideModel = 0) {
    if (slotIdx < 0 || slotIdx >= kMaxClones) return false;
    Ped p1 = PLAYER::PLAYER_PED_ID();
    if (!p1.valid() || !ENTITY::DOES_ENTITY_EXIST(p1)) {
        showNotification("Coop4P: Entre no Modo Historia antes de criar jogadores");
        return false;
    }

    removeCoopSlot(slotIdx);

    CoopSlot& slot = g_slots[slotIdx];
    slot.slotIndex = slotIdx;

    static const float kOffsetsX[kMaxClones] = {1.35f, -1.35f, 0.0f};
    static const float kOffsetsY[kMaxClones] = {1.1f, 1.1f, -1.6f};
    Vector3 spawnPos = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(p1, makeVec(kOffsetsX[slotIdx], kOffsetsY[slotIdx], 0.0f));
    float heading = ENTITY::GET_ENTITY_HEADING(p1);

    Ped created{};
    bool secondary = false;

    if (slotIdx == 0 && g_cfg.useSecondaryProtagP2 && overrideModel == 0) {
        Ped sec = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
        if (sec.valid() && ENTITY::DOES_ENTITY_EXIST(sec) && sec != p1) {
            created = sec;
            secondary = true;
            if (PED::IS_PED_DEAD_OR_DYING(sec, TRUE)) PED::RESURRECT_PED(sec);
            Vector3 p1Pos = ENTITY::GET_ENTITY_COORDS(p1, FALSE);
            Vector3 secPos = ENTITY::GET_ENTITY_COORDS(sec, FALSE);
            if (dist3D(p1Pos, secPos) > 8.0f || secPos.z < -40.0f || !ENTITY::IS_ENTITY_VISIBLE(sec)) {
                teleportPedNear(sec, p1, kOffsetsX[0], kOffsetsY[0]);
            }
            slot.modelKey = getEntityModel64(sec);
        }
    }

    if (!created.valid()) {
        uint64_t wanted = overrideModel ? overrideModel : getEntityModel64(p1);
        if (wanted == 0) wanted = kFallbackPedModelKey;
        if (!spawnPed(wanted, spawnPos, heading, &created) || !created.valid()) {
            wanted = kFallbackPedModelKey;
            spawnPed(wanted, spawnPos, heading, &created);
        }
        slot.modelKey = wanted;
    }

    if (!created.valid() || !ENTITY::DOES_ENTITY_EXIST(created)) {
        showNotification("Coop4P: Falha ao criar personagem (tente novamente em area aberta)");
        return false;
    }

    slot.ped = created;
    slot.active = true;
    slot.downed = false;
    slot.isSecondaryProtag = secondary;
    slot.aimYaw = heading;
    configureClonePed(slot, p1);

    // If P1 is in a vehicle with a free seat, warp the newly created teammate inside right away
    Vehicle p1Veh = PED::GET_VEHICLE_PED_IS_USING(p1, FALSE);
    if (p1Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p1Veh)) {
        for (int s = 0; s <= 3; ++s) {
            if (VEHICLE::IS_VEHICLE_SEAT_FREE(p1Veh, s)) {
                PED::SET_PED_INTO_VEHICLE(slot.ped, p1Veh, s);
                break;
            }
        }
    }

    int effDev = resolveEffectiveDevice(slotIdx);
    char msg[96]{};
    std::snprintf(msg, sizeof(msg), "Coop4P: Jogador P%d criado (%s)", slotIdx + 2, deviceShortTag(effDev));
    showNotification(msg);
    return true;
}

void reviveCoopSlot(int slotIdx, Ped p1) {
    if (slotIdx < 0 || slotIdx >= kMaxClones) return;
    CoopSlot& slot = g_slots[slotIdx];
    if (!slot.active || !slot.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(slot.ped)) return;

    PED::RESURRECT_PED(slot.ped);
    ENTITY::FREEZE_ENTITY_POSITION(slot.ped, FALSE);
    ENTITY::SET_ENTITY_COLLISION(slot.ped, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_VISIBLE(slot.ped, TRUE);
    ENTITY::SET_ENTITY_INVINCIBLE(slot.ped, FALSE);
    PED::SET_PED_MAX_HEALTH(slot.ped, 200);
    ENTITY::SET_ENTITY_HEALTH(slot.ped, 200, Entity{}, FALSE, FALSE);
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(slot.ped, TRUE, TRUE);
    slot.downed = false;
    slot.downedAtMs = 0;

    applyFriendlyFireToSlot(slot, p1);
    equipBasicLoadout(slot);

    char msg[64]{};
    std::snprintf(msg, sizeof(msg), "Coop4P: Jogador P%d reanimado!", slotIdx + 2);
    showNotification(msg);
}

void reuniteTeam(Ped p1) {
    if (!p1.valid() || !ENTITY::DOES_ENTITY_EXIST(p1)) return;
    static const float kOffsetsX[kMaxClones] = {1.35f, -1.35f, 0.0f};
    static const float kOffsetsY[kMaxClones] = {1.35f, 1.35f, -1.5f};

    Vehicle p1Veh = PED::GET_VEHICLE_PED_IS_USING(p1, FALSE);
    bool p1InVeh = p1Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p1Veh);

    int moved = 0;
    for (int i = 0; i < kMaxClones; ++i) {
        CoopSlot& slot = g_slots[i];
        if (!slot.active || !slot.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(slot.ped)) continue;
        if (slot.downed) reviveCoopSlot(i, p1);

        if (p1InVeh) {
            Vehicle curVeh = PED::GET_VEHICLE_PED_IS_USING(slot.ped, FALSE);
            if (curVeh == p1Veh) {
                ++moved;
                continue;
            }
            bool seated = false;
            for (int s = 0; s <= 3; ++s) {
                if (VEHICLE::IS_VEHICLE_SEAT_FREE(p1Veh, s)) {
                    PED::SET_PED_INTO_VEHICLE(slot.ped, p1Veh, s);
                    seated = true;
                    break;
                }
            }
            if (!seated) {
                teleportPedNear(slot.ped, p1, kOffsetsX[i], kOffsetsY[i]);
            }
        } else {
            teleportPedNear(slot.ped, p1, kOffsetsX[i], kOffsetsY[i]);
        }
        ++moved;
    }

    if (moved > 0) {
        showNotification("Coop4P: Equipe reunida perto do P1!");
    } else {
        showNotification("Coop4P: Crie um jogador (P2-P4) primeiro");
    }
}

bool isTeammatePed(Ped cand, Ped p1) {
    if (!cand.valid()) return false;
    if (cand == p1) return true;
    for (int i = 0; i < kMaxClones; ++i) {
        if (g_slots[i].active && g_slots[i].ped == cand) return true;
    }
    return false;
}

void borrowNearestNpcModel(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= kMaxClones || !g_slots[slotIdx].active) {
        showNotification("Coop4P: Ative o jogador antes de clonar aparencia");
        return;
    }
    Ped p1 = PLAYER::PLAYER_PED_ID();
    if (!p1.valid() || !ENTITY::DOES_ENTITY_EXIST(p1)) return;

    Vector3 center = ENTITY::GET_ENTITY_COORDS(g_slots[slotIdx].ped, FALSE);
    Ped cand{};
    if (PED::GET_CLOSEST_PED(center, 25.0f, TRUE, TRUE, reinterpret_cast<Any>(&cand), FALSE, TRUE, TRUE, -1) &&
        cand.valid() && ENTITY::DOES_ENTITY_EXIST(cand) && !isTeammatePed(cand, p1) && PED::IS_PED_HUMAN(cand)) {
        uint64_t mdl = getEntityModel64(cand);
        if (mdl != 0) {
            spawnCoopSlot(slotIdx, mdl);
            showNotification("Coop4P: Aparencia do NPC aplicada!");
            return;
        }
    }
    showNotification("Coop4P: Nenhum NPC humano proximo encontrado");
}

// ---------------------------------------------------------------------------
// Targeting, Shooting & Per-Clone Gameplay Loop
// ---------------------------------------------------------------------------
std::vector<Ped> collectNearbyTargets(const Vector3& center, Ped selfPed, Ped p1) {
    std::vector<Ped> out;
    if (!nativeExists(0x58807E9B3CC54789ull)) return out;

    static const float kDx[5] = {0.0f, 8.0f, -8.0f, 0.0f, 0.0f};
    static const float kDy[5] = {0.0f, 0.0f, 0.0f, 8.0f, -8.0f};

    for (int p = 0; p < 5; ++p) {
        Vector3 probe = makeVec(center.x + kDx[p], center.y + kDy[p], center.z);
        Ped cand{};
        if (PED::GET_CLOSEST_PED(probe, 26.0f, TRUE, TRUE, reinterpret_cast<Any>(&cand), FALSE, TRUE, FALSE, -1) &&
            cand.valid() && ENTITY::DOES_ENTITY_EXIST(cand) && cand != selfPed) {
            if (!PED::IS_PED_HUMAN(cand) || PED::IS_PED_DEAD_OR_DYING(cand, TRUE)) continue;
            if (!g_cfg.friendlyFire && isTeammatePed(cand, p1)) continue;
            if (dist3D(center, ENTITY::GET_ENTITY_COORDS(cand, FALSE)) > 35.0f) continue;

            bool dup = false;
            for (const Ped& ex : out) {
                if (ex == cand) {
                    dup = true;
                    break;
                }
            }
            if (!dup) out.push_back(cand);
        }
    }

    if (g_cfg.friendlyFire) {
        if (p1 != selfPed && p1.valid() && ENTITY::DOES_ENTITY_EXIST(p1) && !PED::IS_PED_DEAD_OR_DYING(p1, TRUE)) {
            if (dist3D(center, ENTITY::GET_ENTITY_COORDS(p1, FALSE)) <= 35.0f) {
                bool dup = false;
                for (const Ped& ex : out) {
                    if (ex == p1) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) out.push_back(p1);
            }
        }
        for (int i = 0; i < kMaxClones; ++i) {
            if (!g_slots[i].active || g_slots[i].downed || g_slots[i].ped == selfPed) continue;
            if (ENTITY::DOES_ENTITY_EXIST(g_slots[i].ped) &&
                dist3D(center, ENTITY::GET_ENTITY_COORDS(g_slots[i].ped, FALSE)) <= 35.0f) {
                bool dup = false;
                for (const Ped& ex : out) {
                    if (ex == g_slots[i].ped) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) out.push_back(g_slots[i].ped);
            }
        }
    }

    std::sort(out.begin(), out.end(), [&](const Ped& a, const Ped& b) {
        return dist3D(center, ENTITY::GET_ENTITY_COORDS(a, FALSE)) <
               dist3D(center, ENTITY::GET_ENTITY_COORDS(b, FALSE));
    });
    return out;
}

void cycleSlotWeapon(CoopSlot& slot) {
    Ped ped = slot.ped;
    if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;

    Hash unarmedHash = joaat("WEAPON_UNARMED");
    for (int step = 0; step <= kNumWeaponGroups; ++step) {
        slot.weaponGroupIdx = (slot.weaponGroupIdx + 1) % (kNumWeaponGroups + 1);
        if (slot.weaponGroupIdx == kNumWeaponGroups) {
            WEAPON::SET_CURRENT_PED_WEAPON(ped, unarmedHash, TRUE, 0, TRUE, FALSE, 0);
            char msg[64]{};
            std::snprintf(msg, sizeof(msg), "P%d: Desarmado", slot.slotIndex + 2);
            showNotification(msg);
            return;
        }
        Hash w = WEAPON::_GET_BEST_PED_WEAPON_IN_GROUP(ped, kWeaponGroups[slot.weaponGroupIdx].groupHash, FALSE, FALSE);
        if (w != 0 && w != unarmedHash) {
            WEAPON::SET_CURRENT_PED_WEAPON(ped, w, TRUE, 0, TRUE, FALSE, 0);
            char msg[64]{};
            std::snprintf(msg, sizeof(msg), "P%d Arma: %s", slot.slotIndex + 2, kWeaponGroups[slot.weaponGroupIdx].label);
            showNotification(msg);
            return;
        }
    }
}

void fireCloneWeapon(CoopSlot& slot, Ped p1, const Vector3& pedPos, const PlayerInput& in) {
    uint64_t now = GetTickCount64();
    if (now - slot.lastShotMs < 170) return;
    slot.lastShotMs = now;

    Ped ped = slot.ped;
    Hash curWep = 0;
    WEAPON::GET_CURRENT_PED_WEAPON(ped, reinterpret_cast<Any>(&curWep), 0, FALSE);
    Hash unarmedHash = joaat("WEAPON_UNARMED");
    if (curWep == 0 || curWep == unarmedHash) {
        curWep = WEAPON::GET_BEST_PED_WEAPON(ped, FALSE, FALSE);
        if (curWep != 0 && curWep != unarmedHash) {
            WEAPON::SET_CURRENT_PED_WEAPON(ped, curWep, TRUE, 0, TRUE, FALSE, 0);
        } else {
            curWep = joaat("WEAPON_PISTOL");
        }
    }

    Vector3 startPos = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(ped, makeVec(0.0f, 0.55f, 0.45f));
    Vector3 targetPos{};
    if (slot.lockedTarget.valid() && ENTITY::DOES_ENTITY_EXIST(slot.lockedTarget) &&
        !PED::IS_PED_DEAD_OR_DYING(slot.lockedTarget, TRUE)) {
        targetPos = ENTITY::GET_ENTITY_COORDS(slot.lockedTarget, FALSE);
        targetPos.z += 0.35f;
        TASK::TASK_TURN_PED_TO_FACE_ENTITY(ped, slot.lockedTarget, 400, 0.0f, 0.0f, 0.0f);
    } else {
        float h = ENTITY::GET_ENTITY_HEADING(ped) * kDegToRad;
        float aimX = -std::sin(h);
        float aimY = std::cos(h);
        if (std::fabs(in.moveX) > 0.1f || std::fabs(in.moveY) > 0.1f) {
            float refYaw = (g_cam.active ? g_cam.yaw : CAM::GET_GAMEPLAY_CAM_ROT(2).z) * kDegToRad;
            aimX = (-std::sin(refYaw)) * in.moveY + std::cos(refYaw) * in.moveX;
            aimY = std::cos(refYaw) * in.moveY + std::sin(refYaw) * in.moveX;
            float n = std::sqrt(aimX * aimX + aimY * aimY);
            if (n > 0.01f) {
                aimX /= n;
                aimY /= n;
            }
        }
        targetPos = makeVec(pedPos.x + aimX * 32.0f, pedPos.y + aimY * 32.0f, pedPos.z + 0.38f);
    }

    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS_IGNORE_ENTITY(
        startPos, targetPos, 28, TRUE, curWep, ped, TRUE, -1.0f, FALSE, ped, Entity{});

    // If holding aim on a live target, briefly play combat stance/aim
    if (slot.lockedTarget.valid() && ENTITY::DOES_ENTITY_EXIST(slot.lockedTarget)) {
        if (!PED::IS_PED_IN_ANY_VEHICLE(ped, FALSE, FALSE, FALSE)) {
            if (g_cfg.friendlyFire || !isTeammatePed(slot.lockedTarget, p1)) {
                TASK::TASK_COMBAT_PED(ped, slot.lockedTarget, 0, 0, 16, 0);
            }
        }
    }
}

void updateSlotGameplay(CoopSlot& slot, Ped p1, bool focused) {
    if (!slot.active) return;

    if (!slot.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(slot.ped)) {
        slot.active = false;
        char msg[64]{};
        std::snprintf(msg, sizeof(msg), "Coop4P: Jogador P%d saiu do mapa", slot.slotIndex + 2);
        showNotification(msg);
        return;
    }

    Ped ped = slot.ped;
    uint64_t now = GetTickCount64();

    // Secondary protagonist swaps automatically if player switched character
    if (slot.isSecondaryProtag && ped == p1) {
        Ped newSec = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
        if (newSec.valid() && ENTITY::DOES_ENTITY_EXIST(newSec) && newSec != p1) {
            slot.ped = newSec;
            ped = newSec;
            configureClonePed(slot, p1);
        } else {
            removeCoopSlot(slot.slotIndex);
            return;
        }
    }

    // Check downed / revive state
    if (!slot.downed && (PED::IS_PED_DEAD_OR_DYING(ped, TRUE) || ENTITY::GET_ENTITY_HEALTH(ped) <= 102)) {
        slot.downed = true;
        slot.downedAtMs = now;
        slot.wasMoving = false;
        slot.lockedTarget = Entity{};
        ENTITY::SET_ENTITY_INVINCIBLE(ped, TRUE);
        char msg[64]{};
        std::snprintf(msg, sizeof(msg), "Coop4P: Jogador P%d caiu! (%s)",
                      slot.slotIndex + 2, g_cfg.reviveMode == REV_AUTO ? "Revive em 5s" : "Reanime perto dele");
        showNotification(msg);
    }

    if (slot.downed) {
        if (g_cfg.reviveMode == REV_AUTO && (now - slot.downedAtMs >= 5000)) {
            reviveCoopSlot(slot.slotIndex, p1);
        }
        return;
    }

    PlayerInput in = readSlotInput(slot, focused);
    Vector3 pedPos = ENTITY::GET_ENTITY_COORDS(ped, FALSE);

    if (in.cycleWeaponEdge) {
        cycleSlotWeapon(slot);
    }

    // Auto-aim targeting (both on foot and as vehicle passenger)
    if (in.aimHeld) {
        std::vector<Ped> targets = collectNearbyTargets(pedPos, ped, p1);
        if (targets.empty()) {
            slot.lockedTarget = Entity{};
        } else {
            int curIdx = -1;
            for (size_t i = 0; i < targets.size(); ++i) {
                if (targets[i] == slot.lockedTarget) {
                    curIdx = static_cast<int>(i);
                    break;
                }
            }
            if (curIdx < 0) {
                slot.lockedTarget = targets[0];
            } else if (in.targetNextEdge) {
                slot.lockedTarget = targets[(curIdx + 1) % static_cast<int>(targets.size())];
            } else if (in.targetPrevEdge) {
                int n = static_cast<int>(targets.size());
                slot.lockedTarget = targets[(curIdx - 1 + n) % n];
            }
            if (slot.lockedTarget.valid() && ENTITY::DOES_ENTITY_EXIST(slot.lockedTarget)) {
                TASK::TASK_TURN_PED_TO_FACE_ENTITY(ped, slot.lockedTarget, 250, 0.0f, 0.0f, 0.0f);
            }
        }
    } else {
        slot.lockedTarget = Entity{};
    }

    // Vehicle branch
    Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(ped, FALSE);
    if (veh.valid() && ENTITY::DOES_ENTITY_EXIST(veh)) {
        if (in.vehEdge) {
            TASK::TASK_LEAVE_VEHICLE(ped, veh, 0, Entity{}, 0, 0);
            slot.wasMoving = false;
            return;
        }

        Entity driver = VEHICLE::GET_PED_IN_VEHICLE_SEAT(veh, -1);
        if (driver == ped) {
            if (now - slot.lastVehTaskMs >= 90) {
                int action = 0;
                if (in.handbrake && ENTITY::GET_ENTITY_SPEED(veh) > 1.0f) {
                    action = 1;
                } else if (in.throttle > 0.2f) {
                    if (in.moveX < -0.25f) action = 7;
                    else if (in.moveX > 0.25f) action = 8;
                    else action = 9;
                } else if (in.brake > 0.2f) {
                    if (in.moveX < -0.25f) action = 13;
                    else if (in.moveX > 0.25f) action = 14;
                    else action = 28;
                } else if (ENTITY::GET_ENTITY_SPEED(veh) > 0.8f) {
                    action = 27;
                }
                if (action != 0) {
                    slot.lastVehTaskMs = now;
                    TASK::TASK_VEHICLE_TEMP_ACTION(ped, veh, action, 170);
                }
            }
        } else if (in.fireHeld) {
            fireCloneWeapon(slot, p1, pedPos, in);
        }
        return;
    }

    // Nearby manual teammate revive
    if (in.reviveEdge) {
        for (int j = 0; j < kMaxClones; ++j) {
            if (j != slot.slotIndex && g_slots[j].active && g_slots[j].downed && ENTITY::DOES_ENTITY_EXIST(g_slots[j].ped)) {
                if (dist3D(pedPos, ENTITY::GET_ENTITY_COORDS(g_slots[j].ped, FALSE)) <= 3.0f) {
                    reviveCoopSlot(j, p1);
                    return;
                }
            }
        }
    }

    // Enter vehicle
    if (in.vehEdge) {
        Vehicle p1Veh = PED::GET_VEHICLE_PED_IS_USING(p1, FALSE);
        if (p1Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p1Veh) &&
            dist3D(pedPos, ENTITY::GET_ENTITY_COORDS(p1Veh, FALSE)) < 25.0f) {
            for (int s = 0; s <= 3; ++s) {
                if (VEHICLE::IS_VEHICLE_SEAT_FREE(p1Veh, s)) {
                    TASK::TASK_ENTER_VEHICLE(ped, p1Veh, 10000, s, 2.0f, 1);
                    slot.wasMoving = false;
                    return;
                }
            }
        }
        Vehicle nearestVeh = VEHICLE::GET_CLOSEST_VEHICLE(pedPos, 20.0f, 0, 70);
        if (nearestVeh.valid() && ENTITY::DOES_ENTITY_EXIST(nearestVeh)) {
            int maxPass = VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(nearestVeh);
            int targetSeat = VEHICLE::IS_VEHICLE_SEAT_FREE(nearestVeh, -1) ? -1 : 0;
            if (targetSeat != -1) {
                for (int s = 0; s < std::max(1, maxPass); ++s) {
                    if (VEHICLE::IS_VEHICLE_SEAT_FREE(nearestVeh, s)) {
                        targetSeat = s;
                        break;
                    }
                }
            }
            TASK::TASK_ENTER_VEHICLE(ped, nearestVeh, 10000, targetSeat, 2.0f, 1);
            slot.wasMoving = false;
            return;
        }
    }

    // Firing on foot
    if (in.fireHeld) {
        fireCloneWeapon(slot, p1, pedPos, in);
        if (in.aimHeld) return;
    }

    // Jump on foot
    if (in.jumpEdge) {
        TASK::TASK_JUMP(ped, FALSE);
        return;
    }

    // Movement relative to active camera yaw
    float mag = std::sqrt(in.moveX * in.moveX + in.moveY * in.moveY);
    if (mag > 0.16f) {
        float yawDeg = g_cam.active ? g_cam.yaw : CAM::GET_GAMEPLAY_CAM_ROT(2).z;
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

        float blend = in.walk ? 1.0f : (in.sprint ? 3.0f : (mag > 0.65f ? 2.0f : 1.15f));
        float dot = worldX * slot.lastDirX + worldY * slot.lastDirY;
        bool dirChanged = !slot.wasMoving || dot < 0.94f || std::fabs(blend - slot.lastBlend) > 0.4f;

        if (dirChanged || (now - slot.lastMoveTaskMs >= 140)) {
            Vector3 dest = makeVec(pedPos.x + worldX * 6.0f, pedPos.y + worldY * 6.0f, pedPos.z);
            TASK::TASK_GO_TO_COORD_ANY_MEANS(ped, dest, blend, Entity{}, FALSE, 0, 0.0f);
            slot.lastDirX = worldX;
            slot.lastDirY = worldY;
            slot.lastBlend = blend;
            slot.lastMoveTaskMs = now;
        }
        slot.wasMoving = true;
    } else if (slot.wasMoving) {
        TASK::CLEAR_PED_TASKS(ped, TRUE, TRUE);
        slot.wasMoving = false;
    }
}

// ---------------------------------------------------------------------------
// Dynamic Shared-Screen Camera
// ---------------------------------------------------------------------------
void updateSharedCamera(float dt, Ped p1, bool focused) {
    if (!g_cfg.dynamicCamera || countActiveSlots() == 0 || !focused ||
        STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() || g_menuOpen.load()) {
        if (g_cam.active) {
            if (g_cam.handle >= 0) CAM::SET_CAM_ACTIVE(g_cam.handle, FALSE);
            CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
            g_cam.active = false;
        }
        g_cam.initialized = false;
        return;
    }

    std::vector<Vector3> pts;
    Vehicle p1Veh = PED::GET_VEHICLE_PED_IS_USING(p1, FALSE);
    bool allSameVeh = p1Veh.valid() && ENTITY::DOES_ENTITY_EXIST(p1Veh);
    pts.push_back(ENTITY::GET_ENTITY_COORDS(allSameVeh ? p1Veh : p1, FALSE));

    for (int i = 0; i < kMaxClones; ++i) {
        const CoopSlot& slot = g_slots[i];
        if (!slot.active || !slot.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(slot.ped)) continue;
        Vehicle v = PED::GET_VEHICLE_PED_IS_USING(slot.ped, FALSE);
        bool inVeh = v.valid() && ENTITY::DOES_ENTITY_EXIST(v);
        if (!allSameVeh || !inVeh || v != p1Veh) allSameVeh = false;
        pts.push_back(ENTITY::GET_ENTITY_COORDS(inVeh ? v : slot.ped, FALSE));
    }

    // Release dynamic camera back to GTA native driving view if whole team shares the same vehicle
    if (allSameVeh || pts.size() <= 1) {
        if (g_cam.active) {
            if (g_cam.handle >= 0) CAM::SET_CAM_ACTIVE(g_cam.handle, FALSE);
            CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
            g_cam.active = false;
        }
        g_cam.initialized = false;
        return;
    }

    if (g_cam.handle < 0) {
        g_cam.handle = CAM::CREATE_CAMERA(joaat("DEFAULT_SCRIPTED_CAMERA"), TRUE);
        if (g_cam.handle < 0) return;
        CAM::SET_CAM_FOV(g_cam.handle, 56.0f);
        CAM::SET_CAM_MOTION_BLUR_STRENGTH(g_cam.handle, 0.0f);
        CAM::ALLOW_MOTION_BLUR_DECAY(g_cam.handle, FALSE);
    }

    Vector3 sum = makeVec(0.0f, 0.0f, 0.0f);
    float minZ = pts[0].z;
    for (const auto& pt : pts) {
        sum.x += pt.x;
        sum.y += pt.y;
        sum.z += pt.z;
        if (pt.z < minZ) minZ = pt.z;
    }
    float invN = 1.0f / static_cast<float>(pts.size());
    Vector3 mid = makeVec(sum.x * invN, sum.y * invN, sum.z * invN + 0.55f);

    float maxSep = 0.0f;
    for (size_t i = 0; i < pts.size(); ++i) {
        for (size_t j = i + 1; j < pts.size(); ++j) {
            maxSep = (std::max)(maxSep, dist3D(pts[i], pts[j]));
        }
    }

    float gpYaw = CAM::GET_GAMEPLAY_CAM_ROT(2).z;
    if (!g_cam.initialized) {
        g_cam.yaw = gpYaw;
    } else {
        g_cam.yaw = lerpAngle(g_cam.yaw, gpYaw, (std::min)(1.0f, dt * 6.0f));
    }

    float dist = std::clamp(3.6f + maxSep * 0.85f, 3.6f, 24.0f);
    float height = std::clamp(1.15f + maxSep * 0.36f, 1.15f, 11.5f);
    float yawRad = g_cam.yaw * kDegToRad;
    Vector3 desiredPos = makeVec(mid.x + std::sin(yawRad) * dist,
                                 mid.y - std::cos(yawRad) * dist,
                                 mid.z + height);
    if (desiredPos.z < minZ + 0.65f) desiredPos.z = minZ + 0.65f;

    if (!g_cam.initialized) {
        g_cam.pos = desiredPos;
        g_cam.lookAt = mid;
        g_cam.initialized = true;
    } else {
        float s = (std::min)(1.0f, dt * 8.0f);
        g_cam.pos = lerpVec(g_cam.pos, desiredPos, s);
        g_cam.lookAt = lerpVec(g_cam.lookAt, mid, s);
    }

    CAM::SET_CAM_FOV(g_cam.handle, 56.0f);
    CAM::SET_CAM_COORD(g_cam.handle, g_cam.pos, FALSE);
    CAM::POINT_CAM_AT_COORD(g_cam.handle, g_cam.lookAt);

    if (!g_cam.active) {
        CAM::SET_CAM_ACTIVE(g_cam.handle, TRUE);
        CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
        g_cam.active = true;
    }
}

// ---------------------------------------------------------------------------
// HUD & Overhead Drawing
// ---------------------------------------------------------------------------
void getPedHpAndAmmoText(Ped ped, bool isDowned, char* ammoOut, size_t ammoSz, int* hpPctOut) {
    int hp = ENTITY::GET_ENTITY_HEALTH(ped);
    int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(ped, TRUE);
    if (maxHp <= 100) maxHp = 200;
    int adjHp = std::max(0, hp - 100);
    int adjMax = std::max(1, maxHp - 100);
    *hpPctOut = std::clamp((adjHp * 100) / adjMax, 0, 100);

    if (isDowned) {
        std::snprintf(ammoOut, ammoSz, "CAIDO");
        return;
    }
    if (!g_cfg.ammoDisplay) {
        ammoOut[0] = '\0';
        return;
    }

    Hash wep = 0;
    WEAPON::GET_CURRENT_PED_WEAPON(ped, reinterpret_cast<Any>(&wep), 0, FALSE);
    if (wep == 0 || wep == joaat("WEAPON_UNARMED")) {
        std::snprintf(ammoOut, ammoSz, "DESARMADO");
        return;
    }
    if (g_cfg.infiniteAmmo) {
        std::snprintf(ammoOut, ammoSz, "INF");
        return;
    }
    Hash ammoType = WEAPON::_GET_AMMO_RECOMMENDED_TYPE_FOR_WEAPON(wep);
    int totalAmmo = (ammoType != 0) ? WEAPON::GET_PED_AMMO_BY_TYPE(ped, ammoType) : -1;
    if (totalAmmo >= 0) {
        std::snprintf(ammoOut, ammoSz, "MUN: %d", totalAmmo);
    } else {
        std::snprintf(ammoOut, ammoSz, "ARMADO");
    }
}

void drawCoopHud(Ped p1) {
    if (countActiveSlots() == 0) return;

    // 1. Overhead health bars / tags for active clones
    if (g_cfg.healthBars == HB_OVERHEAD || g_cfg.healthBars == HB_BOTH) {
        for (int i = 0; i < kMaxClones; ++i) {
            const CoopSlot& slot = g_slots[i];
            if (!slot.active || !slot.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(slot.ped)) continue;

            Vector3 head = ENTITY::GET_ENTITY_COORDS(slot.ped, FALSE);
            head.z += 1.05f;
            float sx = 0.0f, sy = 0.0f;
            if (GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(head, reinterpret_cast<Any>(&sx), reinterpret_cast<Any>(&sy))) {
                if (sx >= 0.02f && sx <= 0.98f && sy >= 0.03f && sy <= 0.96f) {
                    char tag[32]{};
                    std::snprintf(tag, sizeof(tag), slot.downed ? "P%d [CAIDO]" : "P%d", i + 2);
                    drawText(tag, sx, sy - 0.024f, 0.017f, kPlayerColors[i + 1], 1);

                    int hp = ENTITY::GET_ENTITY_HEALTH(slot.ped);
                    int maxHp = std::max(101, ENTITY::GET_ENTITY_MAX_HEALTH(slot.ped, TRUE));
                    float frac = std::clamp(static_cast<float>(hp - 100) / static_cast<float>(maxHp - 100), 0.0f, 1.0f);
                    float bw = 0.044f;
                    float bh = 0.006f;
                    drawRect(sx - bw * 0.5f, sy - 0.004f, bw, bh, 0x0B0F1CD8u);
                    if (frac > 0.01f) {
                        drawRect(sx - bw * 0.5f, sy - 0.004f, bw * frac, bh, slot.downed ? 0xEF4444FFu : kPlayerColors[i + 1]);
                    }
                }
            }

            // Locked target reticle
            if (slot.lockedTarget.valid() && ENTITY::DOES_ENTITY_EXIST(slot.lockedTarget)) {
                Vector3 tPos = ENTITY::GET_ENTITY_COORDS(slot.lockedTarget, FALSE);
                tPos.z += 0.35f;
                float tx = 0.0f, ty = 0.0f;
                if (GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(tPos, reinterpret_cast<Any>(&tx), reinterpret_cast<Any>(&ty))) {
                    drawRect(tx - 0.008f, ty - 0.012f, 0.016f, 0.024f, 0xEF444488u);
                    drawText("+", tx, ty - 0.014f, 0.020f, 0xFFFFFFFFu, 1);
                }
            }
        }
    }

    // 2. Top-Right Side HUD cards (when health_bars = hud or both)
    if (g_cfg.healthBars == HB_HUD || g_cfg.healthBars == HB_BOTH) {
        float x = 0.805f;
        float w = 0.180f;
        float rowH = 0.042f;
        float y = 0.025f;

        auto drawCard = [&](const char* label, uint32_t col, Ped ped, bool downed, bool isTesting) {
            drawRect(x, y, w, rowH, 0x0B0F1CE0u);
            drawRect(x, y, 0.004f, rowH, col);

            char ammoBuf[32]{};
            int hpPct = 100;
            getPedHpAndAmmoText(ped, downed, ammoBuf, sizeof(ammoBuf), &hpPct);

            char leftTxt[48]{};
            std::snprintf(leftTxt, sizeof(leftTxt), "%s%s", label, isTesting ? " [TESTE]" : "");
            drawText(leftTxt, x + 0.009f, y + 0.004f, 0.016f, col, 0);
            if (ammoBuf[0]) {
                drawText(ammoBuf, x + w - 0.008f, y + 0.004f, 0.015f, 0xCBD5E1FFu, 2);
            }

            float barX = x + 0.009f;
            float barY = y + 0.027f;
            float barW = w - 0.018f;
            drawRect(barX, barY, barW, 0.007f, 0x1E293BFFu);
            if (hpPct > 0) {
                float frac = static_cast<float>(hpPct) / 100.0f;
                drawRect(barX, barY, barW * frac, 0.007f, downed ? 0xEF4444FFu : col);
            }
            y += rowH + 0.006f;
        };

        if (p1.valid() && ENTITY::DOES_ENTITY_EXIST(p1)) {
            drawCard("P1", kPlayerColors[0], p1, PED::IS_PED_DEAD_OR_DYING(p1, TRUE) != 0, false);
        }
        for (int i = 0; i < kMaxClones; ++i) {
            if (!g_slots[i].active || !g_slots[i].ped.valid() || !ENTITY::DOES_ENTITY_EXIST(g_slots[i].ped)) continue;
            char lbl[32]{};
            std::snprintf(lbl, sizeof(lbl), "P%d (%s)", i + 2, deviceShortTag(resolveEffectiveDevice(i)));
            drawCard(lbl, kPlayerColors[i + 1], g_slots[i].ped, g_slots[i].downed, g_testingSlot == i);
        }
    }
}

// ---------------------------------------------------------------------------
// F8 In-Game Mod Menu (Keyboard + Controller Navigation)
// ---------------------------------------------------------------------------
constexpr int kMenuItemCount = 17;

void executeMenuItem(int idx, int dir, Ped p1) {
    switch (idx) {
        case 0:
        case 1:
        case 2:
            if (g_slots[idx].active) removeCoopSlot(idx);
            else spawnCoopSlot(idx);
            break;
        case 3:
            reuniteTeam(p1);
            break;
        case 4: {
            int n = 0;
            for (int i = 0; i < kMaxClones; ++i) {
                if (g_slots[i].active) {
                    equipBasicLoadout(g_slots[i]);
                    ++n;
                }
            }
            showNotification(n > 0 ? "Coop4P: Armas entregues para P2-P4!" : "Coop4P: Nenhum clone ativo");
            break;
        }
        case 5: {
            int r = 0;
            for (int i = 0; i < kMaxClones; ++i) {
                if (g_slots[i].active && g_slots[i].downed) {
                    reviveCoopSlot(i, p1);
                    ++r;
                }
            }
            if (r == 0) showNotification("Coop4P: Nenhum jogador caido no momento");
            break;
        }
        case 6:
        case 7:
        case 8: {
            int s = idx - 6;
            int step = (dir < 0) ? (DEV_COUNT - 1) : 1;
            g_cfg.slotDevices[s] = (g_cfg.slotDevices[s] + step) % DEV_COUNT;
            saveConfig();
            break;
        }
        case 9: {
            int step = (dir < 0) ? 3 : 1;
            int val = (g_testingSlot + 1 + step) % 4;
            g_testingSlot = val - 1;
            break;
        }
        case 10:
            g_cfg.dynamicCamera = !g_cfg.dynamicCamera;
            if (!g_cfg.dynamicCamera) releaseCamera();
            saveConfig();
            break;
        case 11: {
            int step = (dir < 0) ? (HB_COUNT - 1) : 1;
            g_cfg.healthBars = (g_cfg.healthBars + step) % HB_COUNT;
            saveConfig();
            break;
        }
        case 12:
            g_cfg.ammoDisplay = !g_cfg.ammoDisplay;
            saveConfig();
            break;
        case 13:
            g_cfg.friendlyFire = !g_cfg.friendlyFire;
            applyFriendlyFireAndAmmoToAll(p1);
            saveConfig();
            break;
        case 14:
            g_cfg.infiniteAmmo = !g_cfg.infiniteAmmo;
            applyFriendlyFireAndAmmoToAll(p1);
            saveConfig();
            break;
        case 15:
            g_cfg.reviveMode = (g_cfg.reviveMode == REV_MANUAL) ? REV_AUTO : REV_MANUAL;
            saveConfig();
            break;
        case 16:
            if (dir != 0 && g_slots[0].active) {
                borrowNearestNpcModel(0);
            } else {
                g_cfg.useSecondaryProtagP2 = !g_cfg.useSecondaryProtagP2;
                saveConfig();
            }
            break;
    }
}

void drawAndHandleMenu(Ped p1, bool focused) {
    // Controller F8-equivalent toggle: RB + DPad Left OR L3 + R3
    XINPUT_STATE st{};
    bool padConnected = focused && readPadState(0, &st);
    WORD wBtn = padConnected ? st.Gamepad.wButtons : 0;

    bool padToggleNow = ((wBtn & XINPUT_GAMEPAD_RIGHT_SHOULDER) && (wBtn & XINPUT_GAMEPAD_DPAD_LEFT)) ||
                        ((wBtn & XINPUT_GAMEPAD_LEFT_THUMB) && (wBtn & XINPUT_GAMEPAD_RIGHT_THUMB));
    if (padToggleNow && !g_prevPadToggle) {
        g_menuOpen.store(!g_menuOpen.load());
    }
    g_prevPadToggle = padToggleNow;

    if (!g_menuOpen.load()) {
        g_prevPadUp = g_prevPadDown = g_prevPadLeft = g_prevPadRight = g_prevPadAccept = g_prevPadBack = false;
        return;
    }

    // Keep movement live when hovering Testing Mode while testing a clone
    if (!(g_menuCursor == 9 && g_testingSlot >= 0)) {
        blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
    }

    if (padConnected) {
        bool up = (wBtn & XINPUT_GAMEPAD_DPAD_UP) != 0;
        bool dn = (wBtn & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
        bool lf = (wBtn & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
        bool rt = (wBtn & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;
        bool ok = (wBtn & XINPUT_GAMEPAD_A) != 0;
        bool bk = (wBtn & XINPUT_GAMEPAD_B) != 0;

        if (up && !g_prevPadUp) g_menuCursor = (g_menuCursor - 1 + kMenuItemCount) % kMenuItemCount;
        if (dn && !g_prevPadDown) g_menuCursor = (g_menuCursor + 1) % kMenuItemCount;
        if (lf && !g_prevPadLeft) executeMenuItem(g_menuCursor, -1, p1);
        if (rt && !g_prevPadRight) executeMenuItem(g_menuCursor, 1, p1);
        if (ok && !g_prevPadAccept) executeMenuItem(g_menuCursor, 1, p1);
        if (bk && !g_prevPadBack) g_menuOpen.store(false);

        g_prevPadUp = up;
        g_prevPadDown = dn;
        g_prevPadLeft = lf;
        g_prevPadRight = rt;
        g_prevPadAccept = ok;
        g_prevPadBack = bk;
    }

    float x = 0.020f;
    float y = 0.045f;
    float w = 0.340f;
    float hdrH = 0.044f;
    float itemH = 0.027f;
    float totalH = hdrH + kMenuItemCount * itemH + 0.040f;

    drawRect(x, y, w, totalH, 0x0B0F1CEEu);
    drawRect(x, y, w, hdrH, 0x161D35FFu);
    drawRect(x, y + hdrH - 0.003f, w, 0.003f, 0xEC2B7AFFu);

    drawText("4PLAYERS CO-OP  |  VODKA EDITION", x + 0.012f, y + 0.006f, 0.019f, 0xF8FAFCFFu, 0);
    drawText("v1.1.0", x + w - 0.012f, y + 0.008f, 0.016f, 0x38BDF8FFu, 2);

    float iy = y + hdrH + 0.006f;
    for (int i = 0; i < kMenuItemCount; ++i) {
        bool sel = (i == g_menuCursor);
        if (sel) {
            drawRect(x + 0.006f, iy, w - 0.012f, itemH - 0.002f, 0x841842E0u);
            drawRect(x + 0.006f, iy, 0.004f, itemH - 0.002f, 0xEC2B7AFFu);
        }

        char left[72]{};
        char right[48]{};
        uint32_t rightCol = 0x38BDF8FFu;

        switch (i) {
            case 0:
            case 1:
            case 2:
                std::snprintf(left, sizeof(left), g_slots[i].active ? "Remover P%d" : "Criar P%d", i + 2);
                std::snprintf(right, sizeof(right), g_slots[i].active ? (g_slots[i].downed ? "CAIDO" : "ATIVO") : "OFF");
                rightCol = g_slots[i].active ? (g_slots[i].downed ? 0xEF4444FFu : 0x22C55EFFu) : 0x94A3B8FFu;
                break;
            case 3:
                std::snprintf(left, sizeof(left), "Reunir Equipe (Trazer Todos)");
                std::snprintf(right, sizeof(right), "[ENTER]");
                break;
            case 4:
                std::snprintf(left, sizeof(left), "Entregar Armas (P2-P4)");
                std::snprintf(right, sizeof(right), "[ENTER]");
                break;
            case 5:
                std::snprintf(left, sizeof(left), "Reviver Jogadores Caidos");
                std::snprintf(right, sizeof(right), "[ENTER]");
                break;
            case 6:
            case 7:
            case 8: {
                int s = i - 6;
                std::snprintf(left, sizeof(left), "Dispositivo P%d", s + 2);
                std::snprintf(right, sizeof(right), "< %s >", deviceDisplayName(g_cfg.slotDevices[s]));
                break;
            }
            case 9:
                std::snprintf(left, sizeof(left), "Modo Teste (1 Controle)");
                if (g_testingSlot < 0) std::snprintf(right, sizeof(right), "< P1 (Normal) >");
                else std::snprintf(right, sizeof(right), "< Controlando P%d >", g_testingSlot + 2);
                rightCol = g_testingSlot >= 0 ? 0x22C55EFFu : 0x94A3B8FFu;
                break;
            case 10:
                std::snprintf(left, sizeof(left), "Camera Dinamica Compartilhada");
                std::snprintf(right, sizeof(right), g_cfg.dynamicCamera ? "LIGADA" : "DESLIGADA");
                rightCol = g_cfg.dynamicCamera ? 0x22C55EFFu : 0x94A3B8FFu;
                break;
            case 11:
                std::snprintf(left, sizeof(left), "Barras de Vida");
                std::snprintf(right, sizeof(right), "< %s >", healthBarModeName(g_cfg.healthBars));
                break;
            case 12:
                std::snprintf(left, sizeof(left), "Mostrar Municao no HUD");
                std::snprintf(right, sizeof(right), g_cfg.ammoDisplay ? "LIGADO" : "DESLIGADO");
                rightCol = g_cfg.ammoDisplay ? 0x22C55EFFu : 0x94A3B8FFu;
                break;
            case 13:
                std::snprintf(left, sizeof(left), "Fogo Amigo (Friendly Fire)");
                std::snprintf(right, sizeof(right), g_cfg.friendlyFire ? "LIGADO" : "DESLIGADO");
                rightCol = g_cfg.friendlyFire ? 0xF43F5EFFu : 0x94A3B8FFu;
                break;
            case 14:
                std::snprintf(left, sizeof(left), "Municao Infinita (P2-P4)");
                std::snprintf(right, sizeof(right), g_cfg.infiniteAmmo ? "LIGADA" : "DESLIGADA");
                rightCol = g_cfg.infiniteAmmo ? 0x22C55EFFu : 0x94A3B8FFu;
                break;
            case 15:
                std::snprintf(left, sizeof(left), "Reviver P2-P4");
                std::snprintf(right, sizeof(right), g_cfg.reviveMode == REV_AUTO ? "Auto (5s)" : "Manual");
                break;
            case 16:
                if (g_slots[0].active) {
                    std::snprintf(left, sizeof(left), "Clonar Aparencia NPC -> P2");
                    std::snprintf(right, sizeof(right), "[ESQ/DIR]");
                } else {
                    std::snprintf(left, sizeof(left), "P2 usar 2o Protagonista");
                    std::snprintf(right, sizeof(right), g_cfg.useSecondaryProtagP2 ? "SIM" : "NAO");
                }
                break;
        }

        drawText(left, x + 0.016f, iy + 0.004f, 0.0155f, sel ? 0xFFFFFFFFu : 0xE2E8F0FFu, 0);
        drawText(right, x + w - 0.014f, iy + 0.004f, 0.0150f, rightCol, 2);
        iy += itemH;
    }

    drawText("F8 / L3+R3: Fechar  |  Setas/DPad: Navegar  |  Enter/A: Selecionar",
             x + 0.012f, y + totalH - 0.025f, 0.0135f, 0x94A3B8FFu, 0);
}

void onKeyboard(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL, BOOL isUpNow) {
    if (g_vimpStandby.load() || isViMpLoaded()) return;
    if (key < 256) {
        g_keyDown[key].store(!isUpNow);
    }
    if (isUpNow) return;

    if (key == VK_F8) {
        g_menuOpen.store(!g_menuOpen.load());
        return;
    }

    if (!g_menuOpen.load()) return;

    Ped p1 = PLAYER::PLAYER_PED_ID();
    if (key == VK_UP) {
        g_menuCursor = (g_menuCursor - 1 + kMenuItemCount) % kMenuItemCount;
    } else if (key == VK_DOWN) {
        g_menuCursor = (g_menuCursor + 1) % kMenuItemCount;
    } else if (key == VK_LEFT) {
        executeMenuItem(g_menuCursor, -1, p1);
    } else if (key == VK_RIGHT || key == VK_RETURN) {
        executeMenuItem(g_menuCursor, 1, p1);
    } else if (key == VK_BACK || key == VK_ESCAPE) {
        g_menuOpen.store(false);
    }
}

void handleFallbackHotkeys(Ped p1, bool focused) {
    if (!focused || g_menuOpen.load()) return;
    bool ctrl = isKeyPressed(VK_CONTROL) || isKeyPressed(VK_LCONTROL) || isKeyPressed(VK_RCONTROL);
    if (!ctrl) {
        for (int k = 0; k < 10; ++k) g_ctrlPressed[k] = false;
        return;
    }

    auto edgeDigit = [&](int d) -> bool {
        bool now = isKeyPressed('0' + d);
        bool edge = now && !g_ctrlPressed[d];
        g_ctrlPressed[d] = now;
        return edge;
    };

    if (edgeDigit(1)) {
        for (int i = 0; i < kMaxClones; ++i) {
            if (!g_slots[i].active) {
                spawnCoopSlot(i);
                break;
            }
        }
    }
    if (edgeDigit(2)) reuniteTeam(p1);
    if (edgeDigit(3)) {
        for (int i = kMaxClones - 1; i >= 0; --i) {
            if (g_slots[i].active) {
                removeCoopSlot(i);
                break;
            }
        }
    }
    if (edgeDigit(6)) {
        g_cfg.dynamicCamera = !g_cfg.dynamicCamera;
        if (!g_cfg.dynamicCamera) releaseCamera();
        saveConfig();
        showNotification(g_cfg.dynamicCamera ? "Coop4P: Camera Dinamica LIGADA" : "Coop4P: Camera Dinamica DESLIGADA");
    }
    if (edgeDigit(0)) {
        g_testingSlot = ((g_testingSlot + 2) % 4) - 1;
        if (g_testingSlot < 0) showNotification("Coop4P Testing: P1");
        else {
            char msg[48]{};
            std::snprintf(msg, sizeof(msg), "Coop4P Testing: Controlando P%d", g_testingSlot + 2);
            showNotification(msg);
        }
    }
}

void handleP1ManualRevive(Ped p1, bool focused) {
    if (!focused || g_menuOpen.load() || countActiveSlots() == 0) {
        g_prevP1Revive = false;
        return;
    }
    XINPUT_STATE st{};
    bool reviveNow = isKeyPressed('E') || (readPadState(0, &st) && (st.Gamepad.wButtons & XINPUT_GAMEPAD_B) != 0);
    bool edge = reviveNow && !g_prevP1Revive;
    g_prevP1Revive = reviveNow;
    if (!edge || !p1.valid() || !ENTITY::DOES_ENTITY_EXIST(p1)) return;

    Vector3 p1Pos = ENTITY::GET_ENTITY_COORDS(p1, FALSE);
    for (int i = 0; i < kMaxClones; ++i) {
        if (g_slots[i].active && g_slots[i].downed && ENTITY::DOES_ENTITY_EXIST(g_slots[i].ped)) {
            if (dist3D(p1Pos, ENTITY::GET_ENTITY_COORDS(g_slots[i].ped, FALSE)) <= 3.0f) {
                reviveCoopSlot(i, p1);
                return;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Script Entry Point
// ---------------------------------------------------------------------------
void scriptMain() {
    loadConfig();
    for (int i = 0; i < kMaxClones; ++i) g_slots[i].slotIndex = i;

    WAIT(1500);
    if (isViMpLoaded()) {
        g_vimpStandby.store(true);
        logLine("Coop4P: vimp.asi detectado -> modo standby automatico (sem conflito online)");
        while (true) {
            WAIT(2000);
        }
    }

    showNotification("4PlayersCoop (Vodka Edition) carregado! Pressione F8");

    uint64_t lastTick = GetTickCount64();

    while (true) {
        uint64_t now = GetTickCount64();
        float dt = std::clamp(static_cast<float>(now - lastTick) / 1000.0f, 0.001f, 0.1f);
        lastTick = now;

        Ped p1 = PLAYER::PLAYER_PED_ID();
        bool focused = gameHasFocus();
        bool playerReady = p1.valid() && ENTITY::DOES_ENTITY_EXIST(p1);

        drawAndHandleMenu(p1, focused);
        handleFallbackHotkeys(p1, focused);

        if (playerReady) {
            handleP1ManualRevive(p1, focused);

            // Prevent P1 from moving with keyboard if any active teammate uses WASD or Testing Mode
            if (focused && !g_menuOpen.load()) {
                bool needBlockKb = (g_testingSlot >= 0);
                for (int i = 0; i < kMaxClones && !needBlockKb; ++i) {
                    if (g_slots[i].active && resolveEffectiveDevice(i) == DEV_KB_WASD) {
                        needBlockKb = true;
                    }
                }
                if (needBlockKb) blockGameInput(VH_BLOCK_KEYBOARD);
            }

            for (int i = 0; i < kMaxClones; ++i) {
                updateSlotGameplay(g_slots[i], p1, focused);
            }

            updateSharedCamera(dt, p1, focused);
            drawCoopHud(p1);
        }

        WAIT(0);
    }
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = hMod;
        DisableThreadLibraryCalls(hMod);
        resolveIniPath(hMod);
        scriptRegister(hMod, scriptMain);
        keyboardHandlerRegister(onKeyboard);
    } else if (reason == DLL_PROCESS_DETACH) {
        releaseCamera();
        for (int i = 0; i < kMaxClones; ++i) {
            removeCoopSlot(i);
        }
        keyboardHandlerUnregister(onKeyboard);
        scriptUnregister(hMod);
    }
    return TRUE;
}
