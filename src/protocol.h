#pragma once

#include <cstdint>
#include <cstring>

namespace dmp {

constexpr uint32_t kProtocolMagic = 0x444D5036u;  // "DMP6"
constexpr uint8_t kProtocolVersion = 1;
constexpr uint16_t kDefaultPort = 7777;
constexpr uint64_t kDefaultPedModelKey = 0x6B13B6B43F959856ull;

constexpr size_t kVoiceSampleRate = 8000;
constexpr size_t kVoiceFrameSamples = 320;  // 40 ms @ 8 kHz (G.711 u-law)
constexpr size_t kMaxEventCheckpoints = 8;
constexpr size_t kMaxEventEntries = 8;

enum PacketType : uint8_t {
    PKT_HELLO = 1,
    PKT_WELCOME = 2,
    PKT_STATE = 3,
    PKT_PLAYER_JOIN = 4,
    PKT_PLAYER_LEAVE = 5,
    PKT_PING = 6,
    PKT_PONG = 7,
    PKT_GOODBYE = 8,
    PKT_TOGGLE_MIRROR = 9,
    PKT_CHAT = 10,
    PKT_VOICE = 11,
    PKT_EVENT_CREATE = 12,
    PKT_EVENT_ACTION = 13,
    PKT_EVENT_PROGRESS = 14,
    PKT_EVENT_SYNC = 15,
    PKT_QUERY = 16,
    PKT_QUERY_REPLY = 17,
};

enum StateFlags : uint16_t {
    FLAG_IN_VEHICLE = 1 << 0,
    FLAG_WALKING    = 1 << 1,
    FLAG_RUNNING    = 1 << 2,
    FLAG_SPRINTING  = 1 << 3,
    FLAG_JUMPING    = 1 << 4,
    FLAG_SHOOTING   = 1 << 5,
    FLAG_DEAD       = 1 << 6,
};

enum EventType : uint8_t {
    EVT_NONE = 0,
    EVT_RACE_POINT = 1,
    EVT_RACE_CIRCUIT = 2,
    EVT_KING_HILL = 3,
    EVT_TOP_SPEED = 4,
};

enum EventPhase : uint8_t {
    EVT_PHASE_IDLE = 0,
    EVT_PHASE_LOBBY = 1,
    EVT_PHASE_COUNTDOWN = 2,
    EVT_PHASE_ACTIVE = 3,
    EVT_PHASE_FINISHED = 4,
};

enum EventAction : uint8_t {
    EVT_ACT_JOIN = 1,
    EVT_ACT_LEAVE = 2,
    EVT_ACT_START = 3,
    EVT_ACT_CANCEL = 4,
};

#pragma pack(push, 1)

struct PacketHeader {
    uint32_t magic = kProtocolMagic;
    uint8_t version = kProtocolVersion;
    uint8_t type = 0;
};

struct PktHello {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_HELLO};
    char name[32]{};
    uint64_t pedModelKey = kDefaultPedModelKey;
};

struct PktWelcome {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_WELCOME};
    uint32_t playerId = 0;
    uint8_t clockHour = 12;
    uint8_t clockMinute = 0;
};

struct PktState {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_STATE};
    uint32_t playerId = 0;
    uint32_t seq = 0;
    uint16_t flags = 0;
    uint64_t pedModelKey = 0;
    uint64_t vehModelKey = 0;
    float pos[3]{};
    float rot[3]{};
    float vel[3]{};
    float heading = 0.0f;
    float speed = 0.0f;
    int8_t seatIndex = -1;
    int16_t health = 200;
    uint8_t clockHour = 12;
    uint8_t clockMinute = 0;
};

struct PktPlayerJoin {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_PLAYER_JOIN};
    uint32_t playerId = 0;
    char name[32]{};
};

struct PktPlayerLeave {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_PLAYER_LEAVE};
    uint32_t playerId = 0;
};

struct PktPingPong {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_PING};
    uint64_t timestampMs = 0;
};

struct PktQuery {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_QUERY};
    uint64_t timestampMs = 0;
};

struct PktQueryReply {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_QUERY_REPLY};
    uint64_t timestampMs = 0;
    uint16_t playerCount = 0;
    uint16_t maxPlayers = 32;
    char serverName[48]{};
    char activeEvent[48]{};
};

struct PktGoodbye {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_GOODBYE};
    uint32_t playerId = 0;
};

struct PktToggleMirror {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_TOGGLE_MIRROR};
    uint32_t playerId = 0;
    uint8_t enabled = 0;
};

struct PktChat {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_CHAT};
    uint32_t playerId = 0;
    uint8_t flags = 0;  // 0 = player, 1 = system
    char sender[32]{};
    char text[128]{};
};

struct PktVoice {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_VOICE};
    uint32_t playerId = 0;
    uint32_t seq = 0;
    uint16_t sampleRate = static_cast<uint16_t>(kVoiceSampleRate);
    uint16_t sampleCount = 0;
    uint8_t data[kVoiceFrameSamples]{};
};

struct PktEventCreate {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_EVENT_CREATE};
    uint32_t hostId = 0;
    uint8_t eventType = 0;
    uint8_t laps = 1;
    uint8_t cpCount = 0;
    uint16_t durationSec = 180;
    char title[48]{};
    float checkpoints[kMaxEventCheckpoints][3]{};
};

struct PktEventAction {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_EVENT_ACTION};
    uint32_t playerId = 0;
    uint32_t eventId = 0;
    uint8_t action = 0;
};

struct PktEventProgress {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_EVENT_PROGRESS};
    uint32_t playerId = 0;
    uint32_t eventId = 0;
    uint16_t cpIdx = 0;
    uint8_t finished = 0;
    float score = 0.0f;
    uint32_t elapsedMs = 0;
};

struct EventEntry {
    uint32_t playerId = 0;
    char name[32]{};
    uint16_t cpIdx = 0;
    uint8_t finished = 0;
    float score = 0.0f;
    uint32_t finishMs = 0;
};

struct PktEventSync {
    PacketHeader hdr{kProtocolMagic, kProtocolVersion, PKT_EVENT_SYNC};
    uint32_t eventId = 0;
    uint32_t hostId = 0;
    uint8_t eventType = 0;
    uint8_t phase = EVT_PHASE_IDLE;
    uint8_t laps = 1;
    uint8_t cpCount = 0;
    uint16_t timeRemainingSec = 0;
    uint8_t countdownSec = 0;
    char title[48]{};
    float checkpoints[kMaxEventCheckpoints][3]{};
    uint8_t entryCount = 0;
    EventEntry entries[kMaxEventEntries]{};
};

#pragma pack(pop)

inline bool validHeader(const void* data, int len, PacketHeader* outHdr = nullptr) {
    if (!data || len < static_cast<int>(sizeof(PacketHeader))) return false;
    PacketHeader h{};
    std::memcpy(&h, data, sizeof(PacketHeader));
    if (h.magic != kProtocolMagic || h.version != kProtocolVersion) return false;
    if (outHdr) *outHdr = h;
    return true;
}

template <size_t N>
inline void copyFixedStr(char (&dst)[N], const char* src) {
    std::memset(dst, 0, sizeof(dst));
    if (!src) return;
    for (size_t i = 0; i + 1 < N && src[i] != '\0'; ++i) {
        dst[i] = src[i];
    }
}

inline void copyName(char (&dst)[32], const char* src) {
    copyFixedStr(dst, src);
}

constexpr uint64_t kFnv1aOffset = 14695981039346656037ULL;
constexpr uint64_t kFnv1aPrime = 1099511628211ULL;

inline uint64_t fnv1a64Update(uint64_t h, const void* data, size_t len) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(bytes[i]);
        h *= kFnv1aPrime;
    }
    return h;
}

inline void formatHex64(uint64_t v, char (&out)[17]) {
    static constexpr char kHex[] = "0123456789abcdef";
    for (int i = 15; i >= 0; --i) {
        out[i] = kHex[v & 0xFULL];
        v >>= 4;
    }
    out[16] = '\0';
}

}  // namespace dmp
