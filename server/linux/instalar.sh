#!/bin/bash
# Instala ou atualiza o servidor VI:MP em /opt/vimp (Debian 12+ / Ubuntu 22.04+, x86_64). Rode como root:
#   bash server/linux/instalar.sh
# Guarda a instalacao anterior em /opt/vimp-backup-<data> e volta para ela se o servidor novo nao subir.
# server.cfg (se ja for o novo), admins.cfg, resources.key, bans, banco e resources seus sao mantidos.
set -euo pipefail

DEST=/opt/vimp
UNITS=/etc/systemd/system
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BACKUP="/opt/vimp-backup-$(date +%Y%m%d-%H%M%S)"
PORT=7757

[ "$(id -u)" = 0 ] || { echo "Rode como root."; exit 1; }
[ "$(uname -m)" = x86_64 ] || { echo "Este binario e so para x86_64."; exit 1; }

if ! command -v curl >/dev/null; then   # a lista publica (sv_master 1) usa o curl
    apt-get update -q && apt-get install -y -q curl ca-certificates
fi
id vimp >/dev/null 2>&1 || useradd -r -s /usr/sbin/nologin vimp

# Reiniciar tira do servidor quem esta jogando.
players="$(curl -fsS -m 3 "http://127.0.0.1:$PORT/players.json" 2>/dev/null || true)"
if [ "${1:-}" != --mesmo-com-jogadores ] && [ -n "$players" ] && [ "$(tr -d '[:space:]' <<<"$players")" != "[]" ]; then
    echo "Ha jogadores no servidor. Rode quando estiver vazio, ou com --mesmo-com-jogadores."
    exit 1
fi

had_old=0; had_mux=0
systemctl is-enabled --quiet vimp-mux 2>/dev/null && had_mux=1

echo "== Parando o servidor atual"
systemctl stop vimp-mux vimp-server 2>/dev/null || true
if [ -d "$DEST" ]; then
    had_old=1
    cp -a "$DEST" "$BACKUP"
    for u in vimp-server vimp-mux; do
        [ -f "$UNITS/$u.service" ] && cp -a "$UNITS/$u.service" "$BACKUP/"
    done
    echo "   copia em $BACKUP"
fi

rollback() {
    set +e
    trap - ERR
    echo "!! O servidor novo nao subiu."
    journalctl -u vimp-server -n 30 --no-pager || true
    systemctl stop vimp-server 2>/dev/null || true
    if [ "$had_old" = 1 ]; then
        echo "!! Voltando para a instalacao anterior."
        rm -rf "$DEST"
        cp -a "$BACKUP" "$DEST"
        for u in vimp-server vimp-mux; do
            [ -f "$BACKUP/$u.service" ] && cp -a "$BACKUP/$u.service" "$UNITS/"
        done
        systemctl daemon-reload
        systemctl start vimp-server || true
        [ "$had_mux" = 1 ] && { systemctl enable vimp-mux; systemctl start vimp-mux; }
    fi
    exit 1
}
trap rollback ERR

echo "== Instalando"
mkdir -p "$DEST/resources"
install -m 755 "$SRC/linux/vimp-server" "$DEST/vimp-server"
if [ -f "$DEST/server.cfg" ] && grep -q '^set sv_master' "$DEST/server.cfg"; then
    install -m 644 "$SRC/server.cfg" "$DEST/server.cfg.novo"
    echo "   server.cfg mantido; o do repositorio ficou em server.cfg.novo"
    # O que esta versao precisa e um server.cfg de antes nao tem.
    if ! grep -qE '^ensure +vimp-criador' "$DEST/server.cfg" && grep -qE '^ensure +vimp-online' "$DEST/server.cfg"; then
        sed -i -E '0,/^ensure +vimp-online/s//ensure vimp-criador\n&/' "$DEST/server.cfg"
        echo "   + ensure vimp-criador"
    fi
    if ! grep -qE '^sets?r? +vimp_mods' "$DEST/server.cfg"; then
        # (Antes dos resources, numa linha so dela, mesmo se o arquivo nao termina em fim de linha.)
        sed -i '1i set vimp_mods "off"' "$DEST/server.cfg"
        echo "   + set vimp_mods \"off\""
    fi
else
    install -m 644 "$SRC/server.cfg" "$DEST/server.cfg"
fi
install -m 644 "$SRC/server.cfg.example" "$DEST/server.cfg.example"
[ -f "$DEST/admins.cfg" ] || install -m 644 "$SRC/admins.cfg.example" "$DEST/admins.cfg"
for r in "$SRC"/resources/*/; do
    n="$(basename "$r")"
    rm -rf "${DEST:?}/resources/$n"
    cp -r "$r" "$DEST/resources/$n"
done
# Pecas do 0.1.0 que nao servem mais (continuam na copia).
rm -f "$DEST/vimp-mux" "$DEST/vimp-mux.c"
chown -R vimp:vimp "$DEST"

systemctl disable vimp-mux 2>/dev/null || true
rm -f "$UNITS/vimp-mux.service"
install -m 644 "$SRC/linux/vimp-server.service" "$UNITS/vimp-server.service"
systemctl daemon-reload

echo "== Conferindo a configuracao"
(cd "$DEST" && runuser -u vimp -- ./vimp-server check --cfg "$DEST/server.cfg")

echo "== Iniciando"
systemctl enable vimp-server
systemctl restart vimp-server
ok=0
for _ in $(seq 1 20); do
    if curl -fsS -m 2 "http://127.0.0.1:$PORT/info.json" >/dev/null 2>&1; then ok=1; break; fi
    sleep 1
done
[ "$ok" = 1 ] || rollback
trap - ERR

curl -fsS -m 5 "http://127.0.0.1:$PORT/info.json" | grep -o '"server":"[^"]*"'
sleep 8
journalctl -u vimp-server -n 80 --no-pager | grep -E 'masterlist|upnp|VI:MP server' || true
echo "Pronto. 'masterlist: listed (verified)' quer dizer que ele ja aparece na lista publica."
echo "Console ao vivo: journalctl -u vimp-server -f"
