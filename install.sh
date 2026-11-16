#!/bin/sh
# Lion and Sun server: install or update with one command (as root):
#
#   curl -fsSL https://github.com/EmadNajafi/lionandsun-server/releases/latest/download/install.sh | sudo sh
#
# Options (environment variables):
#   LIONSUN_PORT=7700            UDP+TCP port
#   LIONSUN_NAME="My Server"     name shown in the app (first install only)
#   LIONSUN_ADDRESS=1.2.3.4      the address people will use (default: detected)
#   LIONSUN_BASE=<url or dir>    where to get the files (default: GitHub release)
#
# Running it again updates the server and keeps accounts, channels and the
# certificate. It needs a 64-bit Linux with systemd (Ubuntu, Debian, ...).
set -eu

REPO="EmadNajafi/lionandsun-server"
BASE="${LIONSUN_BASE:-https://github.com/$REPO/releases/latest/download}"
PORT="${LIONSUN_PORT:-7700}"
NAME="${LIONSUN_NAME:-Lion and Sun}"
DATA=/var/lib/lionsun
BIN=/usr/local/bin/lionsun-server
UNIT=/etc/systemd/system/lionsun.service

say() { printf '%s\n' "$*"; }
die() { say "ERROR: $*" >&2; exit 1; }

[ "$(id -u)" = 0 ] || die "run as root (put sudo before sh)"
command -v systemctl >/dev/null 2>&1 || die "this server has no systemd"
case "$(uname -m)" in
    x86_64 | amd64) ARCH=x86_64 ;;
    *) die "only 64-bit x86 servers are supported for now (this is $(uname -m))" ;;
esac

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# Download from a URL (curl or wget) or copy from a local folder.
fetch() {
    case "$BASE" in
        http://* | https://*)
            if command -v curl >/dev/null 2>&1; then
                curl -fsSL --retry 3 -o "$2" "$BASE/$1"
            elif command -v wget >/dev/null 2>&1; then
                wget -q -O "$2" "$BASE/$1"
            else
                die "need curl or wget"
            fi ;;
        *) cp "$BASE/$1" "$2" ;;
    esac
}

say "== Lion and Sun server installer"
say "downloading the server..."
fetch "lionsun-server-linux-$ARCH" "$TMP/lionsun-server" || die "download failed ($BASE)"
fetch "lionsun-server-linux-$ARCH.sha256" "$TMP/sum" || die "download failed (checksum)"
EXPECTED=$(cut -d' ' -f1 < "$TMP/sum")
ACTUAL=$(sha256sum "$TMP/lionsun-server" | cut -d' ' -f1)
[ "$EXPECTED" = "$ACTUAL" ] || die "the download is damaged (checksum mismatch); try again"
chmod 755 "$TMP/lionsun-server"
say "ok (checksum verified)"

# --- Service user and data ---
id lionsun >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin lionsun

# Migrate a server installed under the project's first name.
if [ -f /etc/systemd/system/pazhvak.service ]; then
    say "migrating the old 'pazhvak' service"
    systemctl stop pazhvak 2>/dev/null || true
    systemctl disable pazhvak >/dev/null 2>&1 || true
    [ -d /var/lib/pazhvak ] && [ ! -e "$DATA" ] && mv /var/lib/pazhvak "$DATA"
    rm -f /etc/systemd/system/pazhvak.service /usr/local/bin/pazhvak-server
fi
mkdir -p "$DATA"
chown -R lionsun:lionsun "$DATA"
chmod 700 "$DATA"

if ss -tulnp 2>/dev/null | grep -E "[:.]$PORT " | grep -vq lionsun-server; then
    die "port $PORT is already used by another program (set LIONSUN_PORT=...)"
fi

# --- Program and service ---
systemctl stop lionsun 2>/dev/null || true
install -m 0755 "$TMP/lionsun-server" "$BIN.new"
mv "$BIN.new" "$BIN"

if [ ! -f "$UNIT" ]; then
    cat > "$UNIT" <<EOF
[Unit]
Description=Lion and Sun voice server
After=network-online.target
Wants=network-online.target

[Service]
User=lionsun
Group=lionsun
Environment=LIONSUN_DATA=$DATA
Environment=LIONSUN_BIND=0.0.0.0:$PORT
Environment="LIONSUN_NAME=$NAME"
ExecStart=$BIN
Restart=on-failure
RestartSec=3
# Small and contained: a few MB normally; hard cap so it can never starve
# other services on a small VPS.
MemoryMax=128M
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes
PrivateDevices=yes
ProtectKernelTunables=yes
ProtectKernelModules=yes
ProtectControlGroups=yes
RestrictSUIDSGID=yes
LockPersonality=yes
MemoryDenyWriteExecute=yes
ReadWritePaths=$DATA

[Install]
WantedBy=multi-user.target
EOF
fi
PORT=$(sed -n 's/^Environment=LIONSUN_BIND=.*:\([0-9]*\)$/\1/p' "$UNIT" | head -1)
PORT=${PORT:-7700}

# --- Latest app for automatic updates (signed; the server only hands it out) ---
if fetch "manifest.json" "$TMP/manifest.json" 2>/dev/null && fetch "LionAndSunSetup.exe" "$TMP/LionAndSunSetup.exe" 2>/dev/null; then
    install -d -o lionsun -g lionsun -m 0755 "$DATA/update"
    install -o lionsun -g lionsun -m 0644 "$TMP/LionAndSunSetup.exe" "$DATA/update/LionAndSunSetup.exe.new"
    mv "$DATA/update/LionAndSunSetup.exe.new" "$DATA/update/LionAndSunSetup.exe"
    install -o lionsun -g lionsun -m 0644 "$TMP/manifest.json" "$DATA/update/manifest.json"
fi

# --- Firewall (only if one is active on this machine) ---
if command -v ufw >/dev/null 2>&1 && ufw status 2>/dev/null | grep -q "Status: active"; then
    ufw allow "$PORT/udp" >/dev/null && ufw allow "$PORT/tcp" >/dev/null
fi
if command -v firewall-cmd >/dev/null 2>&1 && firewall-cmd --state >/dev/null 2>&1; then
    firewall-cmd --permanent --add-port="$PORT/udp" >/dev/null && firewall-cmd --permanent --add-port="$PORT/tcp" >/dev/null
    firewall-cmd --reload >/dev/null
fi

systemctl daemon-reload
systemctl enable lionsun >/dev/null 2>&1
STARTED=$(date '+%Y-%m-%d %H:%M:%S')
systemctl restart lionsun
i=0
until systemctl is-active --quiet lionsun; do
    i=$((i + 1))
    [ $i -gt 20 ] && { journalctl -u lionsun -n 20 --no-pager; die "the server didn't start"; }
    sleep 0.5
done
sleep 1

# --- Address people will use ---
ADDR="${LIONSUN_ADDRESS:-}"
if [ -z "$ADDR" ]; then
    ADDR=$(ip -4 route get 1.1.1.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p' | head -1)
    [ -n "$ADDR" ] || ADDR=$(hostname -I 2>/dev/null | cut -d' ' -f1)
fi
PRIVATE=""
case "$ADDR" in 10.* | 192.168.* | 172.1[6-9].* | 172.2[0-9].* | 172.3[01].* | 100.6[4-9].* | 100.[7-9][0-9].* | 100.1[01][0-9].* | 100.12[0-7].*) PRIVATE=1 ;; esac
[ "$PORT" = 7700 ] && SHOW="$ADDR" || SHOW="$ADDR:$PORT"

LOG=$(journalctl -u lionsun --since "$STARTED" -o cat --no-pager 2>/dev/null || true)
CODE=$(printf '%s\n' "$LOG" | sed -n 's/.*OWNER CODE: \([A-Z0-9-]*\).*/\1/p' | tail -1)
OWNER=$(printf '%s\n' "$LOG" | sed -n 's/.*owner: \(.*\)$/\1/p' | tail -1)

say ""
say "=============================================================="
say "  Lion and Sun server is running"
say ""
say "  Server address:  $SHOW"
if [ -n "$CODE" ]; then
    say "  OWNER CODE:      $CODE"
    say ""
    say "  In the Lion and Sun app press \"I set up a new server\","
    say "  enter the address, this code, and the username and password"
    say "  you want. That account becomes the server's owner."
    say "  Keep the code private; it works once."
elif [ -n "$OWNER" ]; then
    say "  Owner:           $OWNER   (updated; accounts and data kept)"
fi
say ""
say "  Friends: \"+ Join a server\" with the address above."
say "  App download: https://github.com/$REPO/releases/latest/download/LionAndSunSetup.exe"
say ""
say "  Open port $PORT for BOTH UDP and TCP in your hosting"
say "  provider's firewall panel, if it has one."
[ -n "$PRIVATE" ] && say "  NOTE: $ADDR looks like a private address. Use your server's public IP instead."
say "=============================================================="
say "Logs: journalctl -u lionsun -f    Show the owner code again: rerun this installer."
