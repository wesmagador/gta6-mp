#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MUX_PORT 7757
#define BACKEND_PORT 17757
#define MAX_VMP_CLIENTS 64
#define MAX_NAT_SLOTS 64
#define VMP_TIMEOUT_SEC 15
#define NAT_TIMEOUT_SEC 60
#define MAX_ROSTER_ENTRIES 24

enum {
    TYPE_STATE = 1,
    TYPE_CHAT = 2,
    TYPE_VOICE = 3,
    TYPE_LEAVE = 4,
    TYPE_ROSTER = 10
};

#pragma pack(push, 1)
typedef struct {
    char magic[4];
    uint8_t ver;
    uint8_t type;
} VmpHeader;

typedef struct {
    VmpHeader h;
    uint32_t clientId;
    float x;
    float y;
    float z;
    uint8_t inVeh;
    uint8_t speaking;
    char name[32];
} VmpState;

typedef struct {
    uint32_t id;
    float x;
    float y;
    float z;
    uint8_t inVeh;
    uint8_t speaking;
    char name[32];
} VmpRosterEntry;

typedef struct {
    VmpHeader h;
    uint8_t count;
    VmpRosterEntry entries[MAX_ROSTER_ENTRIES];
} VmpRoster;

typedef struct {
    VmpHeader h;
    uint32_t clientId;
    char sender[32];
    char text[160];
} VmpChat;

typedef struct {
    VmpHeader h;
    uint32_t clientId;
    uint32_t seq;
    uint16_t sampleCount;
    char sender[32];
    uint8_t ulaw[320];
} VmpVoice;

typedef struct {
    VmpHeader h;
    uint32_t clientId;
} VmpLeave;
#pragma pack(pop)

typedef struct {
    int active;
    struct sockaddr_in addr;
    uint32_t id;
    float x, y, z;
    uint8_t inVeh;
    uint8_t speaking;
    char name[32];
    time_t lastSeen;
    time_t speakUntil;
} VmpClient;

typedef struct {
    int active;
    int backendFd;
    struct sockaddr_in clientAddr;
    time_t lastSeen;
} NatSlot;

static VmpClient g_clients[MAX_VMP_CLIENTS];
static NatSlot g_nats[MAX_NAT_SLOTS];

static int same_addr(const struct sockaddr_in* a, const struct sockaddr_in* b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

static void set_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static VmpClient* upsert_client(const struct sockaddr_in* addr, uint32_t id, time_t now) {
    int freeIdx = -1;
    int oldestIdx = 0;
    time_t oldestTime = now;

    for (int i = 0; i < MAX_VMP_CLIENTS; ++i) {
        if (g_clients[i].active) {
            if (same_addr(&g_clients[i].addr, addr) || (id != 0 && g_clients[i].id == id)) {
                g_clients[i].addr = *addr;
                if (id != 0) g_clients[i].id = id;
                g_clients[i].lastSeen = now;
                return &g_clients[i];
            }
            if (g_clients[i].lastSeen < oldestTime) {
                oldestTime = g_clients[i].lastSeen;
                oldestIdx = i;
            }
        } else if (freeIdx < 0) {
            freeIdx = i;
        }
    }

    int idx = (freeIdx >= 0) ? freeIdx : oldestIdx;
    memset(&g_clients[idx], 0, sizeof(VmpClient));
    g_clients[idx].active = 1;
    g_clients[idx].addr = *addr;
    g_clients[idx].id = id;
    g_clients[idx].lastSeen = now;
    return &g_clients[idx];
}

static void send_roster_to(int udpFd, const struct sockaddr_in* dst, time_t now) {
    VmpRoster pkt;
    memset(&pkt, 0, sizeof(pkt));
    memcpy(pkt.h.magic, "VMP+", 4);
    pkt.h.ver = 1;
    pkt.h.type = TYPE_ROSTER;

    uint8_t n = 0;
    for (int i = 0; i < MAX_VMP_CLIENTS && n < MAX_ROSTER_ENTRIES; ++i) {
        if (!g_clients[i].active) continue;
        VmpRosterEntry* e = &pkt.entries[n++];
        e->id = g_clients[i].id;
        e->x = g_clients[i].x;
        e->y = g_clients[i].y;
        e->z = g_clients[i].z;
        e->inVeh = g_clients[i].inVeh;
        e->speaking = (g_clients[i].speaking || now <= g_clients[i].speakUntil) ? 1 : 0;
        memcpy(e->name, g_clients[i].name, 31);
        e->name[31] = '\0';
    }
    pkt.count = n;
    size_t sz = sizeof(VmpHeader) + 1 + (size_t)n * sizeof(VmpRosterEntry);
    sendto(udpFd, &pkt, sz, 0, (const struct sockaddr*)dst, sizeof(*dst));
}

static void handle_vmp_packet(int udpFd, const struct sockaddr_in* src, const uint8_t* buf, ssize_t len, time_t now) {
    const VmpHeader* h = (const VmpHeader*)buf;
    if (h->type == TYPE_STATE && (size_t)len >= sizeof(VmpState)) {
        const VmpState* st = (const VmpState*)buf;
        VmpClient* c = upsert_client(src, st->clientId, now);
        c->x = st->x;
        c->y = st->y;
        c->z = st->z;
        c->inVeh = st->inVeh;
        c->speaking = st->speaking;
        if (st->speaking) c->speakUntil = now + 1;
        memcpy(c->name, st->name, 31);
        c->name[31] = '\0';
        send_roster_to(udpFd, src, now);
    } else if (h->type == TYPE_CHAT && (size_t)len >= sizeof(VmpChat)) {
        VmpChat pkt;
        memcpy(&pkt, buf, sizeof(VmpChat));
        pkt.sender[31] = '\0';
        pkt.text[159] = '\0';
        upsert_client(src, pkt.clientId, now);
        printf("[CHAT] %s: %s\n", pkt.sender[0] ? pkt.sender : "Player", pkt.text);
        fflush(stdout);
        for (int i = 0; i < MAX_VMP_CLIENTS; ++i) {
            if (!g_clients[i].active) continue;
            sendto(udpFd, &pkt, sizeof(VmpChat), 0, (const struct sockaddr*)&g_clients[i].addr, sizeof(g_clients[i].addr));
        }
    } else if (h->type == TYPE_VOICE && (size_t)len >= (sizeof(VmpHeader) + 4 + 4 + 2 + 32)) {
        const VmpVoice* vp = (const VmpVoice*)buf;
        VmpClient* c = upsert_client(src, vp->clientId, now);
        c->speaking = 1;
        c->speakUntil = now + 1;
        if (vp->sender[0]) {
            memcpy(c->name, vp->sender, 31);
            c->name[31] = '\0';
        }
        for (int i = 0; i < MAX_VMP_CLIENTS; ++i) {
            if (!g_clients[i].active) continue;
            if (same_addr(&g_clients[i].addr, src)) continue;
            sendto(udpFd, buf, (size_t)len, 0, (const struct sockaddr*)&g_clients[i].addr, sizeof(g_clients[i].addr));
        }
    } else if (h->type == TYPE_LEAVE && (size_t)len >= sizeof(VmpLeave)) {
        const VmpLeave* lv = (const VmpLeave*)buf;
        for (int i = 0; i < MAX_VMP_CLIENTS; ++i) {
            if (g_clients[i].active && (same_addr(&g_clients[i].addr, src) || (lv->clientId != 0 && g_clients[i].id == lv->clientId))) {
                g_clients[i].active = 0;
            }
        }
    }
}

static NatSlot* get_nat_slot(const struct sockaddr_in* src, const struct sockaddr_in* backendAddr, time_t now) {
    int freeIdx = -1;
    int oldestIdx = 0;
    time_t oldestTime = now;

    for (int i = 0; i < MAX_NAT_SLOTS; ++i) {
        if (g_nats[i].active) {
            if (same_addr(&g_nats[i].clientAddr, src)) {
                g_nats[i].lastSeen = now;
                return &g_nats[i];
            }
            if (g_nats[i].lastSeen < oldestTime) {
                oldestTime = g_nats[i].lastSeen;
                oldestIdx = i;
            }
        } else if (freeIdx < 0) {
            freeIdx = i;
        }
    }

    int idx = (freeIdx >= 0) ? freeIdx : oldestIdx;
    if (g_nats[idx].active && g_nats[idx].backendFd >= 0) {
        close(g_nats[idx].backendFd);
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return NULL;
    set_nonblock(fd);
    if (connect(fd, (const struct sockaddr*)backendAddr, sizeof(*backendAddr)) < 0) {
        close(fd);
        return NULL;
    }

    g_nats[idx].active = 1;
    g_nats[idx].backendFd = fd;
    g_nats[idx].clientAddr = *src;
    g_nats[idx].lastSeen = now;
    return &g_nats[idx];
}

typedef struct {
    int clientFd;
} TcpRelayArg;

static void* tcp_relay_thread(void* arg) {
    TcpRelayArg* ta = (TcpRelayArg*)arg;
    int cfd = ta->clientFd;
    free(ta);

    int bfd = socket(AF_INET, SOCK_STREAM, 0);
    if (bfd < 0) {
        close(cfd);
        return NULL;
    }

    struct sockaddr_in baddr;
    memset(&baddr, 0, sizeof(baddr));
    baddr.sin_family = AF_INET;
    baddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    baddr.sin_port = htons(BACKEND_PORT);

    if (connect(bfd, (const struct sockaddr*)&baddr, sizeof(baddr)) < 0) {
        close(bfd);
        close(cfd);
        return NULL;
    }

    struct pollfd pfds[2];
    pfds[0].fd = cfd;
    pfds[0].events = POLLIN;
    pfds[1].fd = bfd;
    pfds[1].events = POLLIN;

    uint8_t buf[8192];
    while (1) {
        int rc = poll(pfds, 2, 30000);
        if (rc <= 0) break;
        for (int i = 0; i < 2; ++i) {
            if (pfds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                int srcFd = (i == 0) ? cfd : bfd;
                int dstFd = (i == 0) ? bfd : cfd;
                ssize_t n = recv(srcFd, buf, sizeof(buf), 0);
                if (n <= 0) goto done;
                ssize_t sent = 0;
                while (sent < n) {
                    ssize_t w = send(dstFd, buf + sent, (size_t)(n - sent), 0);
                    if (w <= 0) goto done;
                    sent += w;
                }
            }
        }
    }

done:
    close(bfd);
    close(cfd);
    return NULL;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    memset(g_clients, 0, sizeof(g_clients));
    for (int i = 0; i < MAX_NAT_SLOTS; ++i) {
        g_nats[i].active = 0;
        g_nats[i].backendFd = -1;
    }

    int udpFd = socket(AF_INET, SOCK_DGRAM, 0);
    int tcpFd = socket(AF_INET, SOCK_STREAM, 0);
    if (udpFd < 0 || tcpFd < 0) {
        perror("socket");
        return 1;
    }

    int yes = 1;
    setsockopt(udpFd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    setsockopt(tcpFd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    set_nonblock(udpFd);
    set_nonblock(tcpFd);

    struct sockaddr_in laddr;
    memset(&laddr, 0, sizeof(laddr));
    laddr.sin_family = AF_INET;
    laddr.sin_addr.s_addr = htonl(INADDR_ANY);
    laddr.sin_port = htons(MUX_PORT);

    if (bind(udpFd, (const struct sockaddr*)&laddr, sizeof(laddr)) < 0) {
        perror("bind udp");
        return 1;
    }
    if (bind(tcpFd, (const struct sockaddr*)&laddr, sizeof(laddr)) < 0) {
        perror("bind tcp");
        return 1;
    }
    if (listen(tcpFd, 64) < 0) {
        perror("listen tcp");
        return 1;
    }

    struct sockaddr_in backendUdp;
    memset(&backendUdp, 0, sizeof(backendUdp));
    backendUdp.sin_family = AF_INET;
    backendUdp.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    backendUdp.sin_port = htons(BACKEND_PORT);

    printf("vimp-mux active on 0.0.0.0:%d -> 127.0.0.1:%d (UDP+TCP+VMP+Chat/Voice)\n", MUX_PORT, BACKEND_PORT);
    fflush(stdout);

    struct pollfd pfds[2 + MAX_NAT_SLOTS];
    uint8_t buf[4096];
    time_t lastSweep = time(NULL);

    while (1) {
        pfds[0].fd = udpFd;
        pfds[0].events = POLLIN;
        pfds[1].fd = tcpFd;
        pfds[1].events = POLLIN;
        for (int i = 0; i < MAX_NAT_SLOTS; ++i) {
            pfds[2 + i].fd = g_nats[i].active ? g_nats[i].backendFd : -1;
            pfds[2 + i].events = POLLIN;
            pfds[2 + i].revents = 0;
        }

        int rc = poll(pfds, 2 + MAX_NAT_SLOTS, 1000);
        time_t now = time(NULL);

        if (rc > 0) {
            if (pfds[0].revents & POLLIN) {
                while (1) {
                    struct sockaddr_in src;
                    socklen_t slen = sizeof(src);
                    ssize_t n = recvfrom(udpFd, buf, sizeof(buf), 0, (struct sockaddr*)&src, &slen);
                    if (n < 0) break;
                    if (n >= 6 && memcmp(buf, "VMP+", 4) == 0 && buf[4] == 1) {
                        handle_vmp_packet(udpFd, &src, buf, n, now);
                    } else {
                        NatSlot* slot = get_nat_slot(&src, &backendUdp, now);
                        if (slot && slot->backendFd >= 0) {
                            send(slot->backendFd, buf, (size_t)n, 0);
                        }
                    }
                }
            }

            if (pfds[1].revents & POLLIN) {
                while (1) {
                    int cfd = accept(tcpFd, NULL, NULL);
                    if (cfd < 0) break;
                    TcpRelayArg* ta = (TcpRelayArg*)malloc(sizeof(TcpRelayArg));
                    if (!ta) {
                        close(cfd);
                        continue;
                    }
                    ta->clientFd = cfd;
                    pthread_t tid;
                    pthread_attr_t attr;
                    pthread_attr_init(&attr);
                    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
                    if (pthread_create(&tid, &attr, tcp_relay_thread, ta) != 0) {
                        free(ta);
                        close(cfd);
                    }
                    pthread_attr_destroy(&attr);
                }
            }

            for (int i = 0; i < MAX_NAT_SLOTS; ++i) {
                if (g_nats[i].active && (pfds[2 + i].revents & POLLIN)) {
                    while (1) {
                        ssize_t n = recv(g_nats[i].backendFd, buf, sizeof(buf), 0);
                        if (n <= 0) break;
                        sendto(udpFd, buf, (size_t)n, 0,
                               (const struct sockaddr*)&g_nats[i].clientAddr,
                               sizeof(g_nats[i].clientAddr));
                    }
                }
            }
        }

        if (now - lastSweep >= 5) {
            lastSweep = now;
            for (int i = 0; i < MAX_VMP_CLIENTS; ++i) {
                if (g_clients[i].active) {
                    if (g_clients[i].speaking && now > g_clients[i].speakUntil) {
                        g_clients[i].speaking = 0;
                    }
                    if (now - g_clients[i].lastSeen > VMP_TIMEOUT_SEC) {
                        g_clients[i].active = 0;
                    }
                }
            }
            for (int i = 0; i < MAX_NAT_SLOTS; ++i) {
                if (g_nats[i].active && (now - g_nats[i].lastSeen > NAT_TIMEOUT_SEC)) {
                    if (g_nats[i].backendFd >= 0) close(g_nats[i].backendFd);
                    g_nats[i].active = 0;
                    g_nats[i].backendFd = -1;
                }
            }
        }
    }
    return 0;
}