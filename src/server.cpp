#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "protocol.h"

namespace {

#ifdef _WIN32
using SocketHandle = SOCKET;
using SockLen = int;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
using SocketHandle = int;
using SockLen = socklen_t;
constexpr SocketHandle kInvalidSocket = -1;
#endif

constexpr size_t kMaxClients = 32;
constexpr uint64_t kClientTimeoutMs = 10000;
constexpr uint64_t kLobbyDurationMs = 20000;
constexpr uint64_t kCountdownDurationMs = 3000;
constexpr uint64_t kFinishedDurationMs = 10000;

std::atomic<bool> g_running{true};
std::mutex g_cmdMutex;
std::vector<std::string> g_cmdQueue;

void stdinThreadEntry() {
    std::string line;
    while (g_running.load() && std::getline(std::cin, line)) {
        size_t start = 0;
        while (start < line.size() && std::isspace(static_cast<unsigned char>(line[start]))) ++start;
        size_t end = line.size();
        while (end > start && std::isspace(static_cast<unsigned char>(line[end - 1]))) --end;
        std::string trimmed = line.substr(start, end - start);
        if (!trimmed.empty()) {
            std::lock_guard<std::mutex> lk(g_cmdMutex);
            g_cmdQueue.push_back(trimmed);
        }
    }
}

#ifdef _WIN32
BOOL WINAPI consoleHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT || ctrlType == CTRL_CLOSE_EVENT) {
        g_running.store(false);
        return TRUE;
    }
    return FALSE;
}

bool initSockets() {
    WSADATA wsa{};
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
}

void cleanupSockets() {
    WSACleanup();
}

void closeSocket(SocketHandle s) {
    if (s != kInvalidSocket) closesocket(s);
}

void setNonBlocking(SocketHandle s) {
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
}

int lastSockErr() {
    return WSAGetLastError();
}

bool isWouldBlockOrReset(int err) {
    return err == WSAEWOULDBLOCK || err == WSAECONNRESET;
}

uint64_t nowMs() {
    return GetTickCount64();
}

void sleepMs(int ms) {
    Sleep(static_cast<DWORD>(ms));
}
#else
void posixSignalHandler(int) {
    g_running.store(false);
}

bool initSockets() {
    return true;
}

void cleanupSockets() {}

void closeSocket(SocketHandle s) {
    if (s != kInvalidSocket) close(s);
}

void setNonBlocking(SocketHandle s) {
    int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0) fcntl(s, F_SETFL, flags | O_NONBLOCK);
}

int lastSockErr() {
    return errno;
}

bool isWouldBlockOrReset(int err) {
    return err == EWOULDBLOCK || err == EAGAIN || err == EINTR;
}

uint64_t nowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void sleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
#endif

struct Endpoint {
    uint32_t addr = 0;  // network byte order
    uint16_t port = 0;  // network byte order

    bool operator==(const Endpoint& o) const {
        return addr == o.addr && port == o.port;
    }
};

Endpoint makeEndpoint(const sockaddr_in& sin) {
    Endpoint ep{};
    ep.addr = sin.sin_addr.s_addr;
    ep.port = sin.sin_port;
    return ep;
}

std::string endpointStr(const sockaddr_in& sin) {
    char ipBuf[INET_ADDRSTRLEN]{};
    inet_ntop(AF_INET, &sin.sin_addr, ipBuf, sizeof(ipBuf));
    char out[64]{};
    std::snprintf(out, sizeof(out), "%s:%u", ipBuf, ntohs(sin.sin_port));
    return std::string(out);
}

struct ClientSession {
    uint32_t playerId = 0;
    uint32_t mirrorId = 0;
    char name[32]{};
    Endpoint ep{};
    sockaddr_in sin{};
    uint64_t lastSeenMs = 0;
    bool mirrorEnabled = false;
    bool hasState = false;
    dmp::PktState lastState{};
};

struct ServerEvent {
    uint32_t nextEventId = 1;
    uint32_t eventId = 0;
    uint32_t hostId = 0;
    uint8_t eventType = dmp::EVT_NONE;
    uint8_t phase = dmp::EVT_PHASE_IDLE;
    uint8_t laps = 1;
    uint8_t cpCount = 0;
    uint16_t durationSec = 180;
    char title[48]{};
    float checkpoints[dmp::kMaxEventCheckpoints][3]{};
    uint64_t phaseStartMs = 0;
    uint64_t lastSyncMs = 0;
    std::vector<dmp::EventEntry> entries;
};

void sendPacket(SocketHandle sock, const sockaddr_in& dst, const void* data, int len) {
    sendto(sock, reinterpret_cast<const char*>(data), len, 0,
           reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
}

void printLocalIPs(uint16_t port) {
    std::printf("Enderecos IPv4 locais detectados:\n");
#ifdef _WIN32
    char hostname[256]{};
    if (gethostname(hostname, sizeof(hostname)) == 0) {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;

        addrinfo* res = nullptr;
        if (getaddrinfo(hostname, nullptr, &hints, &res) == 0 && res) {
            for (addrinfo* p = res; p != nullptr; p = p->ai_next) {
                auto* sin = reinterpret_cast<sockaddr_in*>(p->ai_addr);
                char ip[INET_ADDRSTRLEN]{};
                if (inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip))) {
                    if (std::strcmp(ip, "127.0.0.1") != 0) {
                        std::printf("  -> %s:%u\n", ip, port);
                    }
                }
            }
            freeaddrinfo(res);
        }
    }
#else
    struct ifaddrs* ifa = nullptr;
    if (getifaddrs(&ifa) == 0 && ifa) {
        for (struct ifaddrs* p = ifa; p != nullptr; p = p->ifa_next) {
            if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(p->ifa_addr);
            char ip[INET_ADDRSTRLEN]{};
            if (inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip))) {
                if (std::strcmp(ip, "127.0.0.1") != 0) {
                    std::printf("  -> %s:%u (%s)\n", ip, port, p->ifa_name ? p->ifa_name : "eth");
                }
            }
        }
        freeifaddrs(ifa);
    }
#endif
    std::printf("  -> 127.0.0.1:%u (teste local no mesmo PC)\n", port);
}

void broadcastSystemChat(SocketHandle sock, const std::vector<ClientSession>& clients, const char* msg) {
    dmp::PktChat pkt{};
    pkt.playerId = 0;
    pkt.flags = 1;
    dmp::copyFixedStr(pkt.sender, "SISTEMA");
    dmp::copyFixedStr(pkt.text, msg);
    for (const auto& c : clients) {
        sendPacket(sock, c.sin, &pkt, sizeof(pkt));
    }
    std::printf("[EVENTO/CHAT] %s\n", msg);
    std::fflush(stdout);
}

dmp::PktEventSync buildEventSyncPacket(const ServerEvent& ev, uint64_t tNow) {
    dmp::PktEventSync sync{};
    sync.eventId = ev.eventId;
    sync.hostId = ev.hostId;
    sync.eventType = ev.eventType;
    sync.phase = ev.phase;
    sync.laps = ev.laps;
    sync.cpCount = ev.cpCount;
    dmp::copyFixedStr(sync.title, ev.title);
    std::memcpy(sync.checkpoints, ev.checkpoints, sizeof(ev.checkpoints));

    uint64_t elapsed = (tNow >= ev.phaseStartMs) ? (tNow - ev.phaseStartMs) : 0;
    if (ev.phase == dmp::EVT_PHASE_LOBBY) {
        uint64_t rem = (kLobbyDurationMs > elapsed) ? (kLobbyDurationMs - elapsed + 999) / 1000 : 0;
        sync.timeRemainingSec = static_cast<uint16_t>(rem);
    } else if (ev.phase == dmp::EVT_PHASE_COUNTDOWN) {
        uint64_t rem = (kCountdownDurationMs > elapsed) ? (kCountdownDurationMs - elapsed + 999) / 1000 : 1;
        sync.countdownSec = static_cast<uint8_t>((std::min<uint64_t>)(3, rem));
        sync.timeRemainingSec = ev.durationSec;
    } else if (ev.phase == dmp::EVT_PHASE_ACTIVE) {
        uint64_t durMs = static_cast<uint64_t>(ev.durationSec) * 1000ULL;
        uint64_t rem = (durMs > elapsed) ? (durMs - elapsed + 999) / 1000 : 0;
        sync.timeRemainingSec = static_cast<uint16_t>(rem);
    }

    size_t count = (std::min)(ev.entries.size(), dmp::kMaxEventEntries);
    sync.entryCount = static_cast<uint8_t>(count);
    for (size_t i = 0; i < count; ++i) {
        sync.entries[i] = ev.entries[i];
    }
    return sync;
}

void sendEventSyncToAll(SocketHandle sock, const std::vector<ClientSession>& clients, const ServerEvent& ev, uint64_t tNow) {
    dmp::PktEventSync sync = buildEventSyncPacket(ev, tNow);
    for (const auto& c : clients) {
        sendPacket(sock, c.sin, &sync, sizeof(sync));
    }
}

void sortEventEntries(ServerEvent& ev) {
    bool isRace = (ev.eventType == dmp::EVT_RACE_POINT || ev.eventType == dmp::EVT_RACE_CIRCUIT);
    std::sort(ev.entries.begin(), ev.entries.end(),
              [isRace](const dmp::EventEntry& a, const dmp::EventEntry& b) {
                  if (isRace) {
                      if (a.finished != b.finished) return a.finished > b.finished;
                      if (a.finished && b.finished && a.finishMs != b.finishMs) return a.finishMs < b.finishMs;
                      if (a.cpIdx != b.cpIdx) return a.cpIdx > b.cpIdx;
                      return a.score > b.score;
                  }
                  if (a.score != b.score) return a.score > b.score;
                  return a.playerId < b.playerId;
              });
}

void finishEvent(SocketHandle sock, const std::vector<ClientSession>& clients, ServerEvent& ev, uint64_t tNow) {
    if (ev.phase == dmp::EVT_PHASE_FINISHED || ev.phase == dmp::EVT_PHASE_IDLE) return;
    sortEventEntries(ev);
    ev.phase = dmp::EVT_PHASE_FINISHED;
    ev.phaseStartMs = tNow;
    ev.lastSyncMs = tNow;

    char msg[128]{};
    if (!ev.entries.empty()) {
        const auto& w = ev.entries[0];
        if (ev.eventType == dmp::EVT_TOP_SPEED) {
            std::snprintf(msg, sizeof(msg), "Fim '%s'! 1o: %s (%.0f km/h)", ev.title, w.name, w.score);
        } else if (ev.eventType == dmp::EVT_KING_HILL) {
            std::snprintf(msg, sizeof(msg), "Fim '%s'! 1o: %s (%.1fs na zona)", ev.title, w.name, w.score);
        } else if (w.finished) {
            std::snprintf(msg, sizeof(msg), "Fim '%s'! Vencedor: %s (%.1fs)",
                          ev.title, w.name, static_cast<float>(w.finishMs) / 1000.0f);
        } else {
            std::snprintf(msg, sizeof(msg), "Fim '%s'! Lider: %s (CP %u)", ev.title, w.name, w.cpIdx);
        }
    } else {
        std::snprintf(msg, sizeof(msg), "Evento '%s' encerrado.", ev.title);
    }
    broadcastSystemChat(sock, clients, msg);
    sendEventSyncToAll(sock, clients, ev, tNow);
}

void resetEventIdle(SocketHandle sock, const std::vector<ClientSession>& clients, ServerEvent& ev, uint64_t tNow, const char* chatReason) {
    ev.phase = dmp::EVT_PHASE_IDLE;
    ev.eventType = dmp::EVT_NONE;
    ev.entries.clear();
    ev.cpCount = 0;
    ev.title[0] = '\0';
    ev.lastSyncMs = tNow;
    if (chatReason && chatReason[0]) {
        broadcastSystemChat(sock, clients, chatReason);
    }
    sendEventSyncToAll(sock, clients, ev, tNow);
}

void broadcastJoin(SocketHandle sock, const std::vector<ClientSession>& clients,
                   uint32_t newId, const char* name, uint32_t excludeId) {
    dmp::PktPlayerJoin pkt{};
    pkt.playerId = newId;
    dmp::copyName(pkt.name, name);
    for (const auto& c : clients) {
        if (c.playerId == excludeId) continue;
        sendPacket(sock, c.sin, &pkt, sizeof(pkt));
    }
}

void broadcastLeave(SocketHandle sock, const std::vector<ClientSession>& clients,
                    uint32_t leftId, uint32_t excludeId) {
    dmp::PktPlayerLeave pkt{};
    pkt.playerId = leftId;
    for (const auto& c : clients) {
        if (c.playerId == excludeId) continue;
        sendPacket(sock, c.sin, &pkt, sizeof(pkt));
    }
}

void setClientMirror(SocketHandle sock, ClientSession& c, bool enable) {
    if (c.mirrorEnabled == enable) return;
    c.mirrorEnabled = enable;
    if (enable) {
        dmp::PktPlayerJoin botJoin{};
        botJoin.playerId = c.mirrorId;
        dmp::copyName(botJoin.name, "AmigoBot");
        sendPacket(sock, c.sin, &botJoin, sizeof(botJoin));
        std::printf("[MIRROR] %s ativou AmigoBot (ID %u)\n", c.name, c.mirrorId);
    } else {
        dmp::PktPlayerLeave botLeave{};
        botLeave.playerId = c.mirrorId;
        sendPacket(sock, c.sin, &botLeave, sizeof(botLeave));
        std::printf("[MIRROR] %s desativou AmigoBot\n", c.name);
    }
    std::fflush(stdout);
}

void removeClientAt(SocketHandle sock, std::vector<ClientSession>& clients, ServerEvent& ev, size_t idx, const char* reason) {
    ClientSession removed = clients[idx];
    clients.erase(clients.begin() + static_cast<ptrdiff_t>(idx));

    std::printf("[LEAVE] %s (ID %u, %s) - %s | Jogadores: %zu\n",
                removed.name, removed.playerId, endpointStr(removed.sin).c_str(),
                reason, clients.size());
    std::fflush(stdout);

    broadcastLeave(sock, clients, removed.playerId, 0);
    if (removed.mirrorEnabled && removed.mirrorId != 0) {
        broadcastLeave(sock, clients, removed.mirrorId, 0);
    }

    for (auto it = ev.entries.begin(); it != ev.entries.end();) {
        if (it->playerId == removed.playerId) it = ev.entries.erase(it);
        else ++it;
    }
}

// ---------------------------------------------------------------------------
// Built-in HTTP Update Server (TCP on same port as UDP)
// ---------------------------------------------------------------------------
struct UpdateFileInfo {
    uint64_t size = 0;
    char hash[17]{};
};

void setSocketTimeoutMs(SocketHandle s, int ms) {
#ifdef _WIN32
    DWORD tv = static_cast<DWORD>(ms);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
    timeval tv{};
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}

bool sendAllTcp(SocketHandle s, const char* data, size_t len) {
    size_t sentTotal = 0;
    while (sentTotal < len) {
        int chunk = static_cast<int>((std::min<size_t>)(len - sentTotal, 65536));
        int n = static_cast<int>(send(s, data + sentTotal, chunk, 0));
        if (n <= 0) return false;
        sentTotal += static_cast<size_t>(n);
    }
    return true;
}

bool inspectUpdateFile(const std::string& path, UpdateFileInfo& out) {
    out = UpdateFileInfo{};
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    uint64_t h = dmp::kFnv1aOffset;
    uint64_t total = 0;
    char buf[32768];
    while (true) {
        size_t got = std::fread(buf, 1, sizeof(buf), f);
        if (got == 0) break;
        h = dmp::fnv1a64Update(h, buf, got);
        total += got;
    }
    std::fclose(f);
    out.size = total;
    dmp::formatHex64(h, out.hash);
    return true;
}

std::string readUpdateVersion(const std::string& updatesDir) {
    FILE* f = std::fopen((updatesDir + "/version.txt").c_str(), "rb");
    if (!f) return "2.1";
    char buf[64]{};
    size_t got = std::fread(buf, 1, sizeof(buf) - 1, f);
    std::fclose(f);
    buf[got] = '\0';
    std::string ver(buf);
    while (!ver.empty() && (ver.back() == '\r' || ver.back() == '\n' || ver.back() == ' ' || ver.back() == '\t')) {
        ver.pop_back();
    }
    return ver.empty() ? std::string("2.1") : ver;
}

bool isAllowedUpdateFile(const std::string& name) {
    return name == "ViceMP.asi" || name == "ViceMPLauncher.exe" ||
           name == "ViceHook.dll" || name == "ViceMP.ini" ||
           name == "ViceMP_Amigo.zip";
}

void sendHttpText(SocketHandle s, const char* statusLine, const char* contentType, const std::string& body) {
    char hdr[512]{};
    int hdrLen = std::snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 %s\r\n"
        "Content-Type: %s\r\n"
        "Cache-Control: no-cache, no-store, must-revalidate\r\n"
        "Content-Length: %llu\r\n"
        "Connection: close\r\n\r\n",
        statusLine, contentType, static_cast<unsigned long long>(body.size()));
    if (hdrLen > 0 && sendAllTcp(s, hdr, static_cast<size_t>(hdrLen)) && !body.empty()) {
        sendAllTcp(s, body.data(), body.size());
    }
}

void handleHttpClient(SocketHandle clientSock, const std::string& updatesDir) {
    setSocketTimeoutMs(clientSock, 10000);

    char reqBuf[2048]{};
    int received = 0;
    while (received < static_cast<int>(sizeof(reqBuf)) - 1) {
        int n = static_cast<int>(recv(clientSock, reqBuf + received, static_cast<int>(sizeof(reqBuf)) - 1 - received, 0));
        if (n <= 0) break;
        received += n;
        reqBuf[received] = '\0';
        if (std::strstr(reqBuf, "\r\n\r\n") != nullptr || std::strstr(reqBuf, "\n\n") != nullptr) break;
    }

    if (received <= 0) {
        closeSocket(clientSock);
        return;
    }

    std::string req(reqBuf, static_cast<size_t>(received));
    size_t sp1 = req.find(' ');
    size_t sp2 = (sp1 != std::string::npos) ? req.find(' ', sp1 + 1) : std::string::npos;
    if (sp1 == std::string::npos || sp2 == std::string::npos) {
        sendHttpText(clientSock, "400 Bad Request", "text/plain", "Bad Request\n");
        closeSocket(clientSock);
        return;
    }

    std::string method = req.substr(0, sp1);
    std::string rawPath = req.substr(sp1 + 1, sp2 - sp1 - 1);
    size_t qpos = rawPath.find('?');
    if (qpos != std::string::npos) rawPath.resize(qpos);

    if (method != "GET" && method != "HEAD") {
        sendHttpText(clientSock, "405 Method Not Allowed", "text/plain", "Method Not Allowed\n");
        closeSocket(clientSock);
        return;
    }

    if (rawPath == "/version.ini" || rawPath == "/manifest") {
        std::string ver = readUpdateVersion(updatesDir);
        UpdateFileInfo modInfo{}, launcherInfo{}, hookInfo{}, iniInfo{};
        inspectUpdateFile(updatesDir + "/ViceMP.asi", modInfo);
        inspectUpdateFile(updatesDir + "/ViceMPLauncher.exe", launcherInfo);
        inspectUpdateFile(updatesDir + "/ViceHook.dll", hookInfo);
        inspectUpdateFile(updatesDir + "/ViceMP.ini", iniInfo);

        char body[1024]{};
        std::snprintf(
            body, sizeof(body),
            "[Update]\r\n"
            "Version=%s\r\n"
            "ModFile=ViceMP.asi\r\n"
            "ModHash=%s\r\n"
            "ModSize=%llu\r\n"
            "LauncherFile=ViceMPLauncher.exe\r\n"
            "LauncherHash=%s\r\n"
            "LauncherSize=%llu\r\n"
            "HookFile=ViceHook.dll\r\n"
            "HookHash=%s\r\n"
            "HookSize=%llu\r\n"
            "IniFile=ViceMP.ini\r\n"
            "IniHash=%s\r\n"
            "IniSize=%llu\r\n",
            ver.c_str(),
            modInfo.hash, static_cast<unsigned long long>(modInfo.size),
            launcherInfo.hash, static_cast<unsigned long long>(launcherInfo.size),
            hookInfo.hash, static_cast<unsigned long long>(hookInfo.size),
            iniInfo.hash, static_cast<unsigned long long>(iniInfo.size));
        if (method == "HEAD") {
            char hdr[512]{};
            int hdrLen = std::snprintf(
                hdr, sizeof(hdr),
                "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nCache-Control: no-cache\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                std::strlen(body));
            if (hdrLen > 0) sendAllTcp(clientSock, hdr, static_cast<size_t>(hdrLen));
        } else {
            sendHttpText(clientSock, "200 OK", "text/plain; charset=utf-8", body);
        }
        closeSocket(clientSock);
        return;
    }

    std::string fileName;
    if (rawPath == "/download") {
        fileName = "ViceMP_Amigo.zip";
    } else if (rawPath.rfind("/updates/", 0) == 0) {
        fileName = rawPath.substr(9);
    } else if (!rawPath.empty() && rawPath[0] == '/') {
        fileName = rawPath.substr(1);
    }

    if (!isAllowedUpdateFile(fileName)) {
        sendHttpText(clientSock, "404 Not Found", "text/plain", "Not Found\n");
        closeSocket(clientSock);
        return;
    }

    std::string fullPath = updatesDir + "/" + fileName;
    FILE* f = std::fopen(fullPath.c_str(), "rb");
    if (!f) {
        sendHttpText(clientSock, "404 Not Found", "text/plain", "File not present on server\n");
        closeSocket(clientSock);
        return;
    }

    if (std::fseek(f, 0, SEEK_END) != 0) {
        std::fclose(f);
        sendHttpText(clientSock, "500 Internal Server Error", "text/plain", "Read error\n");
        closeSocket(clientSock);
        return;
    }
    long fileSizeLong = std::ftell(f);
    std::rewind(f);
    uint64_t fileSize = (fileSizeLong > 0) ? static_cast<uint64_t>(fileSizeLong) : 0ULL;

    const char* mime = (fileName.size() > 4 && fileName.substr(fileName.size() - 4) == ".zip")
                           ? "application/zip"
                           : "application/octet-stream";

    char hdr[512]{};
    int hdrLen = std::snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Disposition: attachment; filename=\"%s\"\r\n"
        "Cache-Control: no-cache, no-store, must-revalidate\r\n"
        "Content-Length: %llu\r\n"
        "Connection: close\r\n\r\n",
        mime, fileName.c_str(), static_cast<unsigned long long>(fileSize));

    bool ok = (hdrLen > 0) && sendAllTcp(clientSock, hdr, static_cast<size_t>(hdrLen));
    if (ok && method == "GET") {
        char buf[65536];
        while (ok) {
            size_t got = std::fread(buf, 1, sizeof(buf), f);
            if (got == 0) break;
            ok = sendAllTcp(clientSock, buf, got);
        }
    }
    std::fclose(f);
    closeSocket(clientSock);
}

void httpServerThreadEntry(uint16_t port, std::string updatesDir) {
    SocketHandle listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == kInvalidSocket) {
        std::printf("[HTTP] Aviso: falha ao criar socket TCP %u (%d)\n", port, lastSockErr());
        std::fflush(stdout);
        return;
    }

    int opt = 1;
    setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(listenSock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0 || listen(listenSock, 16) < 0) {
        std::printf("[HTTP] Aviso: porta TCP %u indisponivel (%d)\n", port, lastSockErr());
        std::fflush(stdout);
        closeSocket(listenSock);
        return;
    }

    std::printf("Servidor HTTP de updates ativo em TCP 0.0.0.0:%u (pasta: %s)\n", port, updatesDir.c_str());
    std::fflush(stdout);

    while (g_running.load()) {
        fd_set rfds{};
        FD_ZERO(&rfds);
        FD_SET(listenSock, &rfds);
        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 250000;

        int sel = select(static_cast<int>(listenSock) + 1, &rfds, nullptr, nullptr, &tv);
        if (sel <= 0) continue;

        sockaddr_in cliAddr{};
        SockLen cliLen = sizeof(cliAddr);
        SocketHandle cliSock = accept(listenSock, reinterpret_cast<sockaddr*>(&cliAddr), &cliLen);
        if (cliSock == kInvalidSocket) continue;

        std::thread(handleHttpClient, cliSock, updatesDir).detach();
    }

    closeSocket(listenSock);
}

}  // namespace

int main(int argc, char* argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(consoleHandler, TRUE);
#else
    std::signal(SIGINT, posixSignalHandler);
    std::signal(SIGTERM, posixSignalHandler);
    std::signal(SIGPIPE, SIG_IGN);
#endif

    uint16_t port = dmp::kDefaultPort;
    if (argc >= 2) {
        int parsed = std::atoi(argv[1]);
        if (parsed > 0 && parsed <= 65535) {
            port = static_cast<uint16_t>(parsed);
        }
    }

    char serverName[48]{};
    dmp::copyFixedStr(serverName, (argc >= 3 && argv[2] && argv[2][0]) ? argv[2] : "ViceMP GTA VI Server");

    if (!initSockets()) {
        std::fprintf(stderr, "Erro ao inicializar sockets.\n");
        return 1;
    }

    SocketHandle sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == kInvalidSocket) {
        std::fprintf(stderr, "Erro ao criar socket UDP (%d).\n", lastSockErr());
        cleanupSockets();
        return 1;
    }

    setNonBlocking(sock);

    int bufSize = 1024 * 1024;
    setsockopt(sock, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufSize), sizeof(bufSize));
    setsockopt(sock, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&bufSize), sizeof(bufSize));

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = INADDR_ANY;
    bindAddr.sin_port = htons(port);

    if (bind(sock, reinterpret_cast<const sockaddr*>(&bindAddr), sizeof(bindAddr)) < 0) {
        std::fprintf(stderr, "Erro no bind da porta UDP %u (%d).\n", port, lastSockErr());
        closeSocket(sock);
        cleanupSockets();
        return 1;
    }

    std::printf("==================================================\n");
    std::printf("      ViceMP Server v2.0 (GTA VI / CNF-Larp)      \n");
    std::printf("==================================================\n");
    std::printf("Escutando em UDP 0.0.0.0:%u\n\n", port);
    printLocalIPs(port);
    std::printf("\nRecursos Online ativos:\n");
    std::printf("  - Chat de texto (T no jogo) + Chat de voz UDP\n");
    std::printf("  - Eventos do mapa (Corridas, Circuito, Rei da Area, Vel. Max)\n");
    std::printf("Comandos: 'status', 'say <texto>' ou 'bot' + Enter.\n");
    std::printf("Pressione Ctrl+C para encerrar.\n");
    std::printf("==================================================\n");
    std::fflush(stdout);

#ifdef _WIN32
    std::thread(stdinThreadEntry).detach();
#else
    if (isatty(STDIN_FILENO)) {
        std::thread(stdinThreadEntry).detach();
    }
#endif
    std::thread(httpServerThreadEntry, port, std::string("updates")).detach();

    std::vector<ClientSession> clients;
    ServerEvent ev{};
    uint32_t nextPlayerId = 1;
    uint8_t serverHour = 12;
    uint8_t serverMinute = 0;

    char buf[2048]{};
    uint64_t lastTimeoutSweep = nowMs();

    while (g_running.load()) {
        for (int batch = 0; batch < 128; ++batch) {
            sockaddr_in from{};
            SockLen fromLen = sizeof(from);
            int n = static_cast<int>(recvfrom(sock, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fromLen));
            if (n < 0) {
                int err = lastSockErr();
                if (isWouldBlockOrReset(err)) break;
                break;
            }

            dmp::PacketHeader hdr{};
            if (!dmp::validHeader(buf, n, &hdr)) continue;

            Endpoint ep = makeEndpoint(from);
            uint64_t tNow = nowMs();

            auto findByEp = [&]() -> int {
                for (size_t i = 0; i < clients.size(); ++i) {
                    if (clients[i].ep == ep) return static_cast<int>(i);
                }
                return -1;
            };

            if (hdr.type == dmp::PKT_PING && n >= static_cast<int>(sizeof(dmp::PktPingPong))) {
                dmp::PktPingPong ping{};
                std::memcpy(&ping, buf, sizeof(ping));
                ping.hdr.type = dmp::PKT_PONG;
                sendPacket(sock, from, &ping, sizeof(ping));
                int idx = findByEp();
                if (idx >= 0) clients[idx].lastSeenMs = tNow;
                continue;
            }

            if (hdr.type == dmp::PKT_QUERY && n >= static_cast<int>(sizeof(dmp::PktQuery))) {
                dmp::PktQuery query{};
                std::memcpy(&query, buf, sizeof(query));
                dmp::PktQueryReply reply{};
                reply.timestampMs = query.timestampMs;
                reply.playerCount = static_cast<uint16_t>(clients.size());
                reply.maxPlayers = static_cast<uint16_t>(kMaxClients);
                dmp::copyFixedStr(reply.serverName, serverName);
                const char* evtLabel = (ev.phase != dmp::EVT_PHASE_IDLE && ev.title[0]) ? ev.title : "Modo Livre";
                dmp::copyFixedStr(reply.activeEvent, evtLabel);
                sendPacket(sock, from, &reply, sizeof(reply));
                continue;
            }

            if (hdr.type == dmp::PKT_HELLO && n >= static_cast<int>(sizeof(dmp::PktHello))) {
                dmp::PktHello hello{};
                std::memcpy(&hello, buf, sizeof(hello));
                hello.name[31] = '\0';
                if (hello.name[0] == '\0') dmp::copyName(hello.name, "Jogador");

                int idx = findByEp();
                if (idx < 0) {
                    if (clients.size() >= kMaxClients) {
                        std::printf("[FULL] Conexao recusada de %s (servidor lotado)\n", endpointStr(from).c_str());
                        std::fflush(stdout);
                        continue;
                    }
                    ClientSession s{};
                    s.playerId = nextPlayerId++;
                    s.mirrorId = 0x80000000u | s.playerId;
                    dmp::copyName(s.name, hello.name);
                    s.ep = ep;
                    s.sin = from;
                    s.lastSeenMs = tNow;
                    clients.push_back(s);
                    idx = static_cast<int>(clients.size() - 1);

                    std::printf("[JOIN] %s (ID %u, %s) | Jogadores: %zu\n",
                                s.name, s.playerId, endpointStr(from).c_str(), clients.size());
                    std::fflush(stdout);

                    broadcastJoin(sock, clients, s.playerId, s.name, s.playerId);
                } else {
                    clients[idx].lastSeenMs = tNow;
                    dmp::copyName(clients[idx].name, hello.name);
                }

                const ClientSession& me = clients[idx];
                dmp::PktWelcome welcome{};
                welcome.playerId = me.playerId;
                welcome.clockHour = serverHour;
                welcome.clockMinute = serverMinute;
                sendPacket(sock, me.sin, &welcome, sizeof(welcome));

                for (const auto& other : clients) {
                    if (other.playerId == me.playerId) continue;
                    dmp::PktPlayerJoin joinPkt{};
                    joinPkt.playerId = other.playerId;
                    dmp::copyName(joinPkt.name, other.name);
                    sendPacket(sock, me.sin, &joinPkt, sizeof(joinPkt));
                    if (other.hasState) {
                        sendPacket(sock, me.sin, &other.lastState, sizeof(other.lastState));
                    }
                }
                if (ev.phase != dmp::EVT_PHASE_IDLE) {
                    dmp::PktEventSync sync = buildEventSyncPacket(ev, tNow);
                    sendPacket(sock, me.sin, &sync, sizeof(sync));
                }
                if (me.mirrorEnabled) {
                    dmp::PktPlayerJoin botJoin{};
                    botJoin.playerId = me.mirrorId;
                    dmp::copyName(botJoin.name, "AmigoBot");
                    sendPacket(sock, me.sin, &botJoin, sizeof(botJoin));
                }
                continue;
            }

            int idx = findByEp();
            if (idx < 0) continue;

            clients[idx].lastSeenMs = tNow;

            if (hdr.type == dmp::PKT_STATE && n >= static_cast<int>(sizeof(dmp::PktState))) {
                dmp::PktState st{};
                std::memcpy(&st, buf, sizeof(st));
                st.playerId = clients[idx].playerId;
                if (!clients[idx].hasState) {
                    std::printf("[STATE] Primeiro pacote de %s: (%.1f, %.1f, %.1f) ped=0x%llX\n",
                                clients[idx].name, st.pos[0], st.pos[1], st.pos[2],
                                static_cast<unsigned long long>(st.pedModelKey));
                    std::fflush(stdout);
                }
                clients[idx].lastState = st;
                clients[idx].hasState = true;

                if (idx == 0) {
                    serverHour = st.clockHour;
                    serverMinute = st.clockMinute;
                }

                for (size_t i = 0; i < clients.size(); ++i) {
                    if (static_cast<int>(i) == idx) continue;
                    sendPacket(sock, clients[i].sin, &st, sizeof(st));
                }

                if (clients[idx].mirrorEnabled) {
                    dmp::PktState bot = st;
                    bot.playerId = clients[idx].mirrorId;
                    bot.pos[0] += 3.0f;
                    sendPacket(sock, clients[idx].sin, &bot, sizeof(bot));
                }
            } else if (hdr.type == dmp::PKT_CHAT && n >= static_cast<int>(sizeof(dmp::PktChat))) {
                dmp::PktChat chat{};
                std::memcpy(&chat, buf, sizeof(chat));
                chat.playerId = clients[idx].playerId;
                chat.flags = 0;
                dmp::copyName(chat.sender, clients[idx].name);
                chat.text[sizeof(chat.text) - 1] = '\0';
                if (chat.text[0] != '\0') {
                    std::printf("[CHAT] %s: %s\n", chat.sender, chat.text);
                    std::fflush(stdout);
                    for (size_t i = 0; i < clients.size(); ++i) {
                        if (static_cast<int>(i) == idx) continue;
                        sendPacket(sock, clients[i].sin, &chat, sizeof(chat));
                    }
                }
            } else if (hdr.type == dmp::PKT_VOICE && n >= static_cast<int>(sizeof(dmp::PacketHeader) + 12)) {
                dmp::PktVoice vp{};
                std::memcpy(&vp, buf, (std::min)(n, static_cast<int>(sizeof(vp))));
                if (vp.sampleCount > 0 && vp.sampleCount <= dmp::kVoiceFrameSamples) {
                    int pktLen = static_cast<int>(sizeof(dmp::PktVoice) - dmp::kVoiceFrameSamples + vp.sampleCount);
                    if (n >= pktLen) {
                        vp.playerId = clients[idx].playerId;
                        for (size_t i = 0; i < clients.size(); ++i) {
                            if (static_cast<int>(i) == idx) continue;
                            sendPacket(sock, clients[i].sin, &vp, pktLen);
                        }
                    }
                }
            } else if (hdr.type == dmp::PKT_EVENT_CREATE && n >= static_cast<int>(sizeof(dmp::PktEventCreate))) {
                dmp::PktEventCreate ec{};
                std::memcpy(&ec, buf, sizeof(ec));
                ec.title[sizeof(ec.title) - 1] = '\0';

                ev.eventId = ev.nextEventId++;
                ev.hostId = clients[idx].playerId;
                ev.eventType = ec.eventType;
                ev.phase = dmp::EVT_PHASE_LOBBY;
                ev.laps = (ec.laps == 0) ? 1 : ec.laps;
                ev.cpCount = static_cast<uint8_t>((std::min)(static_cast<size_t>(ec.cpCount), dmp::kMaxEventCheckpoints));
                ev.durationSec = (ec.durationSec < 15) ? 15 : ((ec.durationSec > 600) ? 600 : ec.durationSec);
                dmp::copyFixedStr(ev.title, ec.title[0] ? ec.title : "Evento GTA 6");
                std::memcpy(ev.checkpoints, ec.checkpoints, sizeof(ev.checkpoints));
                ev.phaseStartMs = tNow;
                ev.lastSyncMs = tNow;
                ev.entries.clear();

                dmp::EventEntry hostEntry{};
                hostEntry.playerId = clients[idx].playerId;
                dmp::copyName(hostEntry.name, clients[idx].name);
                ev.entries.push_back(hostEntry);

                char msg[128]{};
                std::snprintf(msg, sizeof(msg), "%s criou '%s' (aperte Y para entrar)",
                              clients[idx].name, ev.title);
                broadcastSystemChat(sock, clients, msg);
                sendEventSyncToAll(sock, clients, ev, tNow);
            } else if (hdr.type == dmp::PKT_EVENT_ACTION && n >= static_cast<int>(sizeof(dmp::PktEventAction))) {
                dmp::PktEventAction act{};
                std::memcpy(&act, buf, sizeof(act));
                if (ev.phase == dmp::EVT_PHASE_IDLE || (act.eventId != 0 && act.eventId != ev.eventId)) continue;

                uint32_t pid = clients[idx].playerId;
                if (act.action == dmp::EVT_ACT_JOIN) {
                    if (ev.phase == dmp::EVT_PHASE_LOBBY || ev.phase == dmp::EVT_PHASE_COUNTDOWN ||
                        ev.phase == dmp::EVT_PHASE_ACTIVE) {
                        bool exists = false;
                        for (const auto& e : ev.entries) {
                            if (e.playerId == pid) {
                                exists = true;
                                break;
                            }
                        }
                        if (!exists && ev.entries.size() < dmp::kMaxEventEntries) {
                            dmp::EventEntry ne{};
                            ne.playerId = pid;
                            dmp::copyName(ne.name, clients[idx].name);
                            ev.entries.push_back(ne);
                            char msg[128]{};
                            std::snprintf(msg, sizeof(msg), "%s entrou no evento (%zu participantes)",
                                          clients[idx].name, ev.entries.size());
                            broadcastSystemChat(sock, clients, msg);
                            sendEventSyncToAll(sock, clients, ev, tNow);
                        }
                    }
                } else if (act.action == dmp::EVT_ACT_LEAVE) {
                    for (auto it = ev.entries.begin(); it != ev.entries.end(); ++it) {
                        if (it->playerId == pid) {
                            ev.entries.erase(it);
                            sendEventSyncToAll(sock, clients, ev, tNow);
                            break;
                        }
                    }
                } else if (act.action == dmp::EVT_ACT_START) {
                    if (ev.phase == dmp::EVT_PHASE_LOBBY && (pid == ev.hostId || ev.entries.size() >= 1)) {
                        ev.phase = dmp::EVT_PHASE_COUNTDOWN;
                        ev.phaseStartMs = tNow;
                        ev.lastSyncMs = tNow;
                        broadcastSystemChat(sock, clients, "Contagem regressiva iniciada!");
                        sendEventSyncToAll(sock, clients, ev, tNow);
                    }
                } else if (act.action == dmp::EVT_ACT_CANCEL) {
                    if (pid == ev.hostId) {
                        resetEventIdle(sock, clients, ev, tNow, "Evento cancelado pelo host.");
                    }
                }
            } else if (hdr.type == dmp::PKT_EVENT_PROGRESS && n >= static_cast<int>(sizeof(dmp::PktEventProgress))) {
                dmp::PktEventProgress prog{};
                std::memcpy(&prog, buf, sizeof(prog));
                if (ev.phase != dmp::EVT_PHASE_ACTIVE || (prog.eventId != 0 && prog.eventId != ev.eventId)) continue;

                uint32_t pid = clients[idx].playerId;
                for (auto& e : ev.entries) {
                    if (e.playerId == pid) {
                        e.cpIdx = prog.cpIdx;
                        e.score = prog.score;
                        if (prog.finished && !e.finished) {
                            e.finished = 1;
                            e.finishMs = prog.elapsedMs;
                            char msg[128]{};
                            std::snprintf(msg, sizeof(msg), "%s cruzou a linha! (%.1fs)",
                                          e.name, static_cast<float>(e.finishMs) / 1000.0f);
                            broadcastSystemChat(sock, clients, msg);
                        }
                        break;
                    }
                }
                sortEventEntries(ev);

                bool isRace = (ev.eventType == dmp::EVT_RACE_POINT || ev.eventType == dmp::EVT_RACE_CIRCUIT);
                if (isRace && !ev.entries.empty()) {
                    bool allDone = true;
                    for (const auto& e : ev.entries) {
                        if (!e.finished) {
                            allDone = false;
                            break;
                        }
                    }
                    if (allDone) {
                        finishEvent(sock, clients, ev, tNow);
                        continue;
                    }
                }
                sendEventSyncToAll(sock, clients, ev, tNow);
            } else if (hdr.type == dmp::PKT_TOGGLE_MIRROR && n >= static_cast<int>(sizeof(dmp::PktToggleMirror))) {
                dmp::PktToggleMirror tm{};
                std::memcpy(&tm, buf, sizeof(tm));
                setClientMirror(sock, clients[idx], tm.enabled != 0);
            } else if (hdr.type == dmp::PKT_GOODBYE) {
                removeClientAt(sock, clients, ev, static_cast<size_t>(idx), "desconectou");
            }
        }

        std::vector<std::string> cmds;
        {
            std::lock_guard<std::mutex> lk(g_cmdMutex);
            if (!g_cmdQueue.empty()) cmds.swap(g_cmdQueue);
        }
        for (const auto& rawCmd : cmds) {
            std::string lower;
            for (unsigned char ch : rawCmd) lower.push_back(static_cast<char>(std::tolower(ch)));
            if (lower == "bot") {
                if (clients.empty()) {
                    std::printf("[CMD] Nenhum jogador conectado ainda.\n");
                    std::fflush(stdout);
                } else {
                    for (auto& c : clients) {
                        setClientMirror(sock, c, !c.mirrorEnabled);
                    }
                }
            } else if (lower == "status") {
                std::printf("[STATUS] Jogadores: %zu | Evento: phase=%u (%zu participantes)\n",
                            clients.size(), ev.phase, ev.entries.size());
                for (const auto& c : clients) {
                    if (c.hasState) {
                        std::printf("  - ID %u | %s (%s) | pos=(%.1f, %.1f, %.1f) | AmigoBot=%s\n",
                                    c.playerId, c.name, endpointStr(c.sin).c_str(),
                                    c.lastState.pos[0], c.lastState.pos[1], c.lastState.pos[2],
                                    c.mirrorEnabled ? "ON" : "OFF");
                    } else {
                        std::printf("  - ID %u | %s (%s) | sem PKT_STATE ainda | AmigoBot=%s\n",
                                    c.playerId, c.name, endpointStr(c.sin).c_str(),
                                    c.mirrorEnabled ? "ON" : "OFF");
                    }
                }
                std::fflush(stdout);
            } else if (lower.rfind("say ", 0) == 0 && rawCmd.size() > 4) {
                broadcastSystemChat(sock, clients, rawCmd.substr(4).c_str());
            }
        }

        uint64_t tNow = nowMs();

        // Update Event Phase Timers
        if (ev.phase == dmp::EVT_PHASE_LOBBY) {
            if (tNow - ev.phaseStartMs >= kLobbyDurationMs) {
                ev.phase = dmp::EVT_PHASE_COUNTDOWN;
                ev.phaseStartMs = tNow;
                ev.lastSyncMs = tNow;
                broadcastSystemChat(sock, clients, "Lobby encerrado! Preparar...");
                sendEventSyncToAll(sock, clients, ev, tNow);
            }
        } else if (ev.phase == dmp::EVT_PHASE_COUNTDOWN) {
            if (tNow - ev.phaseStartMs >= kCountdownDurationMs) {
                ev.phase = dmp::EVT_PHASE_ACTIVE;
                ev.phaseStartMs = tNow;
                ev.lastSyncMs = tNow;
                broadcastSystemChat(sock, clients, "VAI! Evento iniciado!");
                sendEventSyncToAll(sock, clients, ev, tNow);
            }
        } else if (ev.phase == dmp::EVT_PHASE_ACTIVE) {
            uint64_t durMs = static_cast<uint64_t>(ev.durationSec) * 1000ULL;
            if (tNow - ev.phaseStartMs >= durMs) {
                finishEvent(sock, clients, ev, tNow);
            }
        } else if (ev.phase == dmp::EVT_PHASE_FINISHED) {
            if (tNow - ev.phaseStartMs >= kFinishedDurationMs) {
                resetEventIdle(sock, clients, ev, tNow, nullptr);
            }
        }

        if (ev.phase != dmp::EVT_PHASE_IDLE && (tNow - ev.lastSyncMs >= 500)) {
            ev.lastSyncMs = tNow;
            sendEventSyncToAll(sock, clients, ev, tNow);
        }

        if (tNow - lastTimeoutSweep >= 1000) {
            lastTimeoutSweep = tNow;
            for (size_t i = clients.size(); i > 0; --i) {
                if (tNow - clients[i - 1].lastSeenMs > kClientTimeoutMs) {
                    removeClientAt(sock, clients, ev, i - 1, "timeout");
                }
            }
        }

        sleepMs(2);
    }

    std::printf("Encerrando ViceMP Server...\n");
    std::fflush(stdout);
    closeSocket(sock);
    cleanupSockets();
    return 0;
}
