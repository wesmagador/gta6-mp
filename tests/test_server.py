import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request

MAGIC = 0x444D5036
VER = 1

PKT_HELLO = 1
PKT_WELCOME = 2
PKT_STATE = 3
PKT_PLAYER_JOIN = 4
PKT_PLAYER_LEAVE = 5
PKT_PING = 6
PKT_PONG = 7
PKT_GOODBYE = 8
PKT_TOGGLE_MIRROR = 9
PKT_CHAT = 10
PKT_VOICE = 11
PKT_EVENT_CREATE = 12
PKT_EVENT_ACTION = 13
PKT_EVENT_PROGRESS = 14
PKT_EVENT_SYNC = 15
PKT_QUERY = 16
PKT_QUERY_REPLY = 17

EVT_RACE_POINT = 1
EVT_PHASE_LOBBY = 1
EVT_PHASE_COUNTDOWN = 2
EVT_PHASE_ACTIVE = 3
EVT_PHASE_FINISHED = 4
EVT_ACT_JOIN = 1
EVT_ACT_START = 3

HDR_FMT = "<IBB"
HELLO_FMT = "<IBB32sQ"
WELCOME_FMT = "<IBBIBB"
STATE_FMT = "<IBBIIHQQ3f3f3fffbhBB"
JOIN_FMT = "<IBBI32s"
LEAVE_FMT = "<IBBI"
PING_FMT = "<IBBQ"
GOODBYE_FMT = "<IBBI"
MIRROR_FMT = "<IBBIB"
CHAT_FMT = "<IBBIB32s128s"
VOICE_HDR_FMT = "<IBBIIHH"
EVT_CREATE_FMT = "<IBBIBBBH48s24f"
EVT_ACTION_FMT = "<IBBIIB"
EVT_PROGRESS_FMT = "<IBBIIHBfI"
EVT_ENTRY_FMT = "<I32sHBfI"
EVT_SYNC_HDR_FMT = "<IBBIIBBBBHB48s24fB"
QUERY_FMT = "<IBBQ"
QUERY_REPLY_FMT = "<IBBQHH48s48s"


def recv_until(sock, pred, timeout=2.5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        sock.settimeout(max(0.05, deadline - time.time()))
        try:
            data, _ = sock.recvfrom(2048)
        except socket.timeout:
            continue
        if len(data) < struct.calcsize(HDR_FMT):
            continue
        magic, ver, ptype = struct.unpack_from(HDR_FMT, data, 0)
        if magic != MAGIC or ver != VER:
            continue
        if pred(ptype, data):
            return ptype, data
    raise AssertionError("Timed out waiting for expected UDP packet")


def fnv1a_64_hex(data: bytes) -> str:
    h = 14695981039346656037
    for b in data:
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def main():
    server_exe = os.path.abspath(sys.argv[1])
    port = 17777
    tmp_root = tempfile.mkdtemp(prefix="vicemp_srvtest_")
    updates_dir = os.path.join(tmp_root, "updates")
    os.makedirs(updates_dir, exist_ok=True)
    asi_dummy = b"MZ" + b"VICEMP_MOD_PAYLOAD_" * 50
    launcher_dummy = b"MZ" + b"VICEMP_LAUNCHER_PAYLOAD_" * 40
    with open(os.path.join(updates_dir, "version.txt"), "wb") as f:
        f.write(b"2.1\n")
    with open(os.path.join(updates_dir, "ViceMP.asi"), "wb") as f:
        f.write(asi_dummy)
    with open(os.path.join(updates_dir, "ViceMPLauncher.exe"), "wb") as f:
        f.write(launcher_dummy)

    proc = subprocess.Popen(
        [server_exe, str(port)],
        cwd=tmp_root,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    try:
        time.sleep(0.4)
        assert proc.poll() is None, f"Server exited prematurely: {proc.stdout.read()}"

        addr = ("127.0.0.1", port)
        c1 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        c2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

        # 1. Client 1 HELLO -> WELCOME
        c1.sendto(struct.pack(HELLO_FMT, MAGIC, VER, PKT_HELLO, b"Wesley\x00", 0x6B13B6B43F959856), addr)
        _, w1 = recv_until(c1, lambda t, _: t == PKT_WELCOME)
        _, _, _, id1, ch1, cm1 = struct.unpack_from(WELCOME_FMT, w1)
        assert id1 == 1, f"Expected id1=1, got {id1}"

        # 2. Client 2 HELLO -> WELCOME + Client 1 receives PLAYER_JOIN
        c2.sendto(struct.pack(HELLO_FMT, MAGIC, VER, PKT_HELLO, b"Amigo\x00", 0x6B13B6B43F959856), addr)
        _, w2 = recv_until(c2, lambda t, _: t == PKT_WELCOME)
        _, _, _, id2, _, _ = struct.unpack_from(WELCOME_FMT, w2)
        assert id2 == 2, f"Expected id2=2, got {id2}"

        _, j_for_c1 = recv_until(c1, lambda t, _: t == PKT_PLAYER_JOIN)
        _, _, _, jid, jname = struct.unpack_from(JOIN_FMT, j_for_c1)
        assert jid == 2 and jname.split(b"\x00", 1)[0] == b"Amigo"

        _, j_for_c2 = recv_until(c2, lambda t, _: t == PKT_PLAYER_JOIN)
        _, _, _, jid2, jname2 = struct.unpack_from(JOIN_FMT, j_for_c2)
        assert jid2 == 1 and jname2.split(b"\x00", 1)[0] == b"Wesley"

        # 3. Client 1 STATE -> Client 2 receives exact 64-bit model keys & coords
        ped_key = 0x6B13B6B43F959856
        veh_key = 0x123456789ABCDEF0
        pkt_state = struct.pack(
            STATE_FMT,
            MAGIC, VER, PKT_STATE,
            id1, 42, 1, ped_key, veh_key,
            100.5, -250.25, 32.0,
            1.0, 2.0, 90.0,
            5.0, 0.0, 0.0,
            90.0, 12.5, -1, 200, 15, 45
        )
        c1.sendto(pkt_state, addr)
        _, st_rx = recv_until(c2, lambda t, _: t == PKT_STATE)
        fields = struct.unpack_from(STATE_FMT, st_rx)
        assert fields[3] == id1 and fields[4] == 42 and fields[5] == 1
        assert fields[6] == ped_key and fields[7] == veh_key
        assert abs(fields[8] - 100.5) < 1e-4 and abs(fields[9] + 250.25) < 1e-4

        # 4. PING -> PONG & QUERY -> QUERY_REPLY
        c1.sendto(struct.pack(PING_FMT, MAGIC, VER, PKT_PING, 987654321), addr)
        _, pong = recv_until(c1, lambda t, _: t == PKT_PONG)
        _, _, _, ts = struct.unpack_from(PING_FMT, pong)
        assert ts == 987654321

        q_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        q_sock.sendto(struct.pack(QUERY_FMT, MAGIC, VER, PKT_QUERY, 1122334455), addr)
        _, q_rep = recv_until(q_sock, lambda t, _: t == PKT_QUERY_REPLY)
        _, _, _, q_ts, q_cnt, q_max, q_srv, q_evt = struct.unpack_from(QUERY_REPLY_FMT, q_rep)
        assert q_ts == 1122334455
        assert q_cnt == 2, f"Expected playerCount=2, got {q_cnt}"
        assert q_max == 32
        assert q_srv.split(b"\x00", 1)[0] == b"ViceMP GTA VI Server"
        assert q_evt.split(b"\x00", 1)[0] == b"Modo Livre"
        q_sock.close()

        # 5. TOGGLE_MIRROR -> AmigoBot JOIN + +3.0m X STATE echo
        c1.sendto(struct.pack(MIRROR_FMT, MAGIC, VER, PKT_TOGGLE_MIRROR, id1, 1), addr)
        _, bot_join = recv_until(c1, lambda t, _: t == PKT_PLAYER_JOIN)
        _, _, _, bot_id, bot_name = struct.unpack_from(JOIN_FMT, bot_join)
        assert bot_id == (0x80000000 | id1) and bot_name.split(b"\x00", 1)[0] == b"AmigoBot"

        c1.sendto(pkt_state, addr)
        _, bot_state = recv_until(c1, lambda t, _: t == PKT_STATE)
        bf = struct.unpack_from(STATE_FMT, bot_state)
        assert bf[3] == bot_id and abs(bf[8] - 103.5) < 1e-4

        # 6. CHAT -> Client 1 sends text chat, Client 2 receives it with sender name
        chat_pkt = struct.pack(CHAT_FMT, MAGIC, VER, PKT_CHAT, id1, 0, b"Ignorar", b"Bora correr!")
        c1.sendto(chat_pkt, addr)
        _, chat_rx = recv_until(c2, lambda t, _: t == PKT_CHAT)
        _, _, _, c_pid, c_flags, c_sender, c_text = struct.unpack_from(CHAT_FMT, chat_rx)
        assert c_pid == id1 and c_flags == 0
        assert c_sender.split(b"\x00", 1)[0] == b"Wesley"
        assert c_text.split(b"\x00", 1)[0] == b"Bora correr!"

        # 7. VOICE -> Client 1 sends 320-sample G.711 u-law packet, Client 2 receives exact payload
        voice_payload = bytes((i * 7) & 0xFF for i in range(320))
        voice_pkt = struct.pack(VOICE_HDR_FMT, MAGIC, VER, PKT_VOICE, id1, 99, 8000, 320) + voice_payload
        c1.sendto(voice_pkt, addr)
        _, voice_rx = recv_until(c2, lambda t, _: t == PKT_VOICE)
        _, _, _, v_pid, v_seq, v_rate, v_cnt = struct.unpack_from(VOICE_HDR_FMT, voice_rx)
        assert v_pid == id1 and v_seq == 99 and v_rate == 8000 and v_cnt == 320
        assert voice_rx[struct.calcsize(VOICE_HDR_FMT):] == voice_payload

        # 8. MAP EVENT -> Create -> Join -> Start -> Countdown -> Active -> Finish Podium
        cps = [float(i) for i in range(24)]
        evt_create = struct.pack(EVT_CREATE_FMT, MAGIC, VER, PKT_EVENT_CREATE,
                                 id1, EVT_RACE_POINT, 1, 5, 120, b"Corrida Vice Beach", *cps)
        c1.sendto(evt_create, addr)
        _, sync_lobby = recv_until(
            c2,
            lambda t, d: t == PKT_EVENT_SYNC and struct.unpack_from(EVT_SYNC_HDR_FMT, d)[6] == EVT_PHASE_LOBBY,
        )
        sf = struct.unpack_from(EVT_SYNC_HDR_FMT, sync_lobby)
        ev_id = sf[3]
        assert sf[4] == id1 and sf[8] == 5 and sf[11].split(b"\x00", 1)[0] == b"Corrida Vice Beach"

        # Client 2 joins
        c2.sendto(struct.pack(EVT_ACTION_FMT, MAGIC, VER, PKT_EVENT_ACTION, id2, ev_id, EVT_ACT_JOIN), addr)
        _, sync_joined = recv_until(
            c1,
            lambda t, d: t == PKT_EVENT_SYNC and struct.unpack_from(EVT_SYNC_HDR_FMT, d)[36] == 2,
        )
        assert struct.unpack_from(EVT_SYNC_HDR_FMT, sync_joined)[36] == 2

        # Client 1 starts countdown
        c1.sendto(struct.pack(EVT_ACTION_FMT, MAGIC, VER, PKT_EVENT_ACTION, id1, ev_id, EVT_ACT_START), addr)
        recv_until(
            c2,
            lambda t, d: t == PKT_EVENT_SYNC and struct.unpack_from(EVT_SYNC_HDR_FMT, d)[6] == EVT_PHASE_COUNTDOWN,
        )

        # Wait for 3s server countdown -> EVT_PHASE_ACTIVE
        recv_until(
            c1,
            lambda t, d: t == PKT_EVENT_SYNC and struct.unpack_from(EVT_SYNC_HDR_FMT, d)[6] == EVT_PHASE_ACTIVE,
            timeout=5.0,
        )

        # Both finish: Client 1 in 4500ms, Client 2 in 5200ms -> EVT_PHASE_FINISHED ranked 1st=Wesley
        c1.sendto(struct.pack(EVT_PROGRESS_FMT, MAGIC, VER, PKT_EVENT_PROGRESS, id1, ev_id, 5, 1, 0.0, 4500), addr)
        c2.sendto(struct.pack(EVT_PROGRESS_FMT, MAGIC, VER, PKT_EVENT_PROGRESS, id2, ev_id, 5, 1, 0.0, 5200), addr)
        _, sync_fin = recv_until(
            c2,
            lambda t, d: t == PKT_EVENT_SYNC and struct.unpack_from(EVT_SYNC_HDR_FMT, d)[6] == EVT_PHASE_FINISHED,
        )
        hdr_sz = struct.calcsize(EVT_SYNC_HDR_FMT)
        ent_sz = struct.calcsize(EVT_ENTRY_FMT)
        e1 = struct.unpack_from(EVT_ENTRY_FMT, sync_fin, hdr_sz)
        e2 = struct.unpack_from(EVT_ENTRY_FMT, sync_fin, hdr_sz + ent_sz)
        assert e1[0] == id1 and e1[3] == 1 and e1[5] == 4500
        assert e2[0] == id2 and e2[3] == 1 and e2[5] == 5200

        # 9. GOODBYE -> Client 1 receives PLAYER_LEAVE for Client 2
        c2.sendto(struct.pack(GOODBYE_FMT, MAGIC, VER, PKT_GOODBYE, id2), addr)
        _, leave_pkt = recv_until(c1, lambda t, _: t == PKT_PLAYER_LEAVE)
        _, _, _, left_id = struct.unpack_from(LEAVE_FMT, leave_pkt)
        assert left_id == id2

        c1.close()
        c2.close()

        # 10. HTTP UPDATE SERVER (TCP on same port 17777) -> /version.ini + /ViceMP.asi
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/version.ini", timeout=3.0) as resp:
            assert resp.status == 200
            manifest = resp.read().decode("utf-8")
        kv = {}
        for line in manifest.splitlines():
            if "=" in line:
                k, v = line.strip().split("=", 1)
                kv[k] = v
        assert kv.get("Version") == "2.1"
        assert kv.get("ModHash") == fnv1a_64_hex(asi_dummy)
        assert kv.get("ModSize") == str(len(asi_dummy))
        assert kv.get("LauncherHash") == fnv1a_64_hex(launcher_dummy)
        assert kv.get("LauncherSize") == str(len(launcher_dummy))

        with urllib.request.urlopen(f"http://127.0.0.1:{port}/ViceMP.asi", timeout=3.0) as resp:
            assert resp.status == 200
            rx_asi = resp.read()
        assert rx_asi == asi_dummy

        print("ALL DarnerMPServer UDP + HTTP TESTS PASSED!")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()
        shutil.rmtree(tmp_root, ignore_errors=True)


if __name__ == "__main__":
    main()
