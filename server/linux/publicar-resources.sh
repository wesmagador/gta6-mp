#!/bin/bash
# Troca so os resources do servidor em /opt/vimp, com copia de tudo antes. O programa, o server.cfg e o banco ficam (o server.cfg ganha as linhas
# `ensure` que faltarem para os resources pedidos). Nao roda com jogadores conectados, e volta para a copia se o servidor nao subir.
#   bash server/linux/publicar-resources.sh vimp-criador vimp-online ...
set -euo pipefail
DEST=/opt/vimp
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/resources"
URL=http://127.0.0.1:7757
BACKUP="/opt/vimp-backup-$(date +%Y%m%d-%H%M%S)"

[ "$(id -u)" = 0 ] || { echo "Rode como root."; exit 1; }
[ $# -gt 0 ] || { echo "Diga os resources."; exit 1; }
for r in "$@"; do [ -f "$SRC/$r/fxmanifest.lua" ] || { echo "Nao ha $r em $SRC."; exit 1; }; done
if ! players="$(curl -fsS -m 3 "$URL/players.json")"; then echo "O servidor nao respondeu quem esta jogando: nada foi mudado."; exit 1; fi
[ "$(tr -d '[:space:]' <<<"$players")" = "[]" ] || { echo "Ha jogadores no servidor: nada foi mudado."; exit 2; }

volta() {
    trap - ERR
    set +e
    echo "!! Nao deu certo: volta tudo para $BACKUP"
    journalctl -u vimp-server -n 30 --no-pager
    systemctl stop vimp-server
    if [ -f "$BACKUP/.completa" ]; then rm -rf "$DEST" && cp -a "$BACKUP" "$DEST" && rm -f "$DEST/.completa"; fi
    systemctl start vimp-server
    exit 1
}
trap volta ERR

systemctl stop vimp-server # (parado, o banco esta inteiro nos arquivos dele)
cp -a "$DEST" "$BACKUP"
touch "$BACKUP/.completa"
echo "copia em $BACKUP"
for r in "$@"; do
    rm -rf "${DEST:?}/resources/$r"
    cp -r "$SRC/$r" "$DEST/resources/$r"
    chown -R vimp:vimp "$DEST/resources/$r"
    if ! grep -qE "^ensure +$r *(#.*)?\$" "$DEST/server.cfg"; then
        # (O vimp-criador vem antes do vimp-online, que pergunta por ele.)
        if [ "$r" = vimp-criador ]; then sed -i -E '0,/^ensure +vimp-online/s//ensure vimp-criador\n&/' "$DEST/server.cfg"; else printf '\nensure %s\n' "$r" >> "$DEST/server.cfg"; fi
        echo "+ ensure $r"
    fi
done
(cd "$DEST" && runuser -u vimp -- ./vimp-server check --cfg "$DEST/server.cfg")
systemctl start vimp-server
for _ in $(seq 1 20); do
    sleep 1
    if curl -fsS -m 2 "$URL/info.json" >/tmp/info.json 2>/dev/null; then break; fi
done
for r in "$@"; do grep -q "\"$r\"" /tmp/info.json; done
trap - ERR
echo "no ar, com: $*"
