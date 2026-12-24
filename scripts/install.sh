#!/usr/bin/env bash
# Knomi-USB Linux Host Installer (systemd + Embedded Config Studio Web UI)
# Works on Raspberry Pi OS, Armbian, MainsailOS, FluiddPi, Debian, and Ubuntu Klipper hosts.
#
# Usage:
#   bash scripts/install.sh
#   bash scripts/install.sh --port 6969 --dir "$HOME/knomi-usb" --read-only
#   bash scripts/install.sh --uninstall
set -euo pipefail

REPO_URL="${KNOMI_REPO_URL:-https://github.com/MysteriousRSA/Knomi-USB.git}"
INSTALL_DIR="${KNOMI_INSTALL_DIR:-$HOME/knomi-usb}"
WEB_PORT="${KNOMI_WEB_PORT:-6969}"
WEB_HOST="${KNOMI_WEB_HOST:-0.0.0.0}"
VID_PID="${KNOMI_VID_PID:-1a86:7522}"
READ_ONLY=0
UNINSTALL=0
SKIP_APT=0
SERVICE_NAME="knomi-usb.service"

usage() {
  cat <<EOF
Knomi-USB Linux Host Installer

Options:
  --dir <path>        Installation directory (default: \$HOME/knomi-usb)
  --port <num>        Config Studio Web UI port (default: 6969)
  --host <addr>       Config Studio bind address (default: 0.0.0.0)
  --vid-pid <id>      KNOMI V2 USB VID:PID (default: 1a86:7522)
  --read-only         Disable touchscreen Klipper G-code control (monitor-only mode)
  --skip-apt          Skip installing optional python3-pil via apt
  --uninstall         Stop, disable, and remove the systemd service
  -h, --help          Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --dir)       INSTALL_DIR="$2"; shift 2 ;;
    --port)      WEB_PORT="$2"; shift 2 ;;
    --host)      WEB_HOST="$2"; shift 2 ;;
    --vid-pid)   VID_PID="$2"; shift 2 ;;
    --read-only) READ_ONLY=1; shift ;;
    --skip-apt)  SKIP_APT=1; shift ;;
    --uninstall) UNINSTALL=1; shift ;;
    -h|--help)   usage; exit 0 ;;
    *)           echo "Unknown option: $1" >&2; usage; exit 1 ;;
  esac
done

RUN_USER="${SUDO_USER:-$USER}"
RUN_GROUP="$(id -gn "$RUN_USER")"
RUN_HOME="$(eval echo "~$RUN_USER")"
if [[ "$INSTALL_DIR" == "$HOME/knomi-usb" && "$RUN_USER" != "$USER" ]]; then
  INSTALL_DIR="$RUN_HOME/knomi-usb"
fi

if [[ "$UNINSTALL" -eq 1 ]]; then
  echo "==> Stopping and removing ${SERVICE_NAME}..."
  sudo systemctl stop "$SERVICE_NAME" 2>/dev/null || true
  sudo systemctl disable "$SERVICE_NAME" 2>/dev/null || true
  sudo rm -f "/etc/systemd/system/${SERVICE_NAME}"
  sudo systemctl daemon-reload
  echo "Removed ${SERVICE_NAME}. Files in ${INSTALL_DIR} were kept (delete manually if desired)."
  exit 0
fi

echo "==> Knomi-USB Installer"
echo "    User:        ${RUN_USER}"
echo "    Install dir: ${INSTALL_DIR}"
echo "    Web UI:      http://$(hostname -f 2>/dev/null || hostname):${WEB_PORT}"
echo "    USB VID:PID: ${VID_PID}"
echo "    Control:     $([[ "$READ_ONLY" -eq 1 ]] && echo 'Read-only (monitor only)' || echo 'Enabled (allowlisted touch controls)')"

if ! command -v python3 >/dev/null 2>&1; then
  echo "ERROR: python3 is required. Install python3 first and re-run." >&2
  exit 1
fi

# Optional Pillow install for automatic web GIF -> 240x240 GIF89a+GCT conversion
if [[ "$SKIP_APT" -eq 0 ]] && ! python3 -c "import PIL" >/dev/null 2>&1; then
  if command -v apt-get >/dev/null 2>&1; then
    echo "==> Installing optional python3-pil for automatic GIF optimization..."
    sudo apt-get update -qq || true
    sudo apt-get install -y -qq python3-pil || echo "WARN: Could not install python3-pil; GIF auto-resize will be disabled."
  else
    echo "NOTE: python3-pil not found (install Pillow for automatic GIF resizing/conversion)."
  fi
fi

# Locate source host/ directory (either running inside a cloned repo or clone fresh)
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" 2>/dev/null && pwd || true)"
SRC_HOST_DIR=""
if [[ -n "$SCRIPT_DIR" && -f "${SCRIPT_DIR}/../host/knomi_usb_bridge.py" ]]; then
  SRC_HOST_DIR="$(cd "${SCRIPT_DIR}/../host" && pwd)"
else
  TMP_CLONE="$(mktemp -d)"
  trap 'rm -rf "$TMP_CLONE"' EXIT
  echo "==> Cloning Knomi-USB from ${REPO_URL}..."
  git clone --depth 1 "$REPO_URL" "$TMP_CLONE"
  SRC_HOST_DIR="${TMP_CLONE}/host"
fi

echo "==> Installing host bridge, Config Studio, and default GIF pack into ${INSTALL_DIR}..."
mkdir -p "${INSTALL_DIR}/default_gifs"
cp -f "${SRC_HOST_DIR}/knomi_usb_bridge.py" "${INSTALL_DIR}/"
cp -f "${SRC_HOST_DIR}/knomi_studio.py" "${INSTALL_DIR}/"
cp -f "${SRC_HOST_DIR}/knomi_gifs.py" "${INSTALL_DIR}/"
cp -f "${SRC_HOST_DIR}/test_bridge.py" "${INSTALL_DIR}/"
if [[ -d "${SRC_HOST_DIR}/default_gifs" ]]; then
  cp -f "${SRC_HOST_DIR}/default_gifs/"*.gif "${INSTALL_DIR}/default_gifs/" 2>/dev/null || true
fi
if [[ -d "${SRC_HOST_DIR}/gif_packs" ]]; then
  mkdir -p "${INSTALL_DIR}/gif_packs"
  cp -rf "${SRC_HOST_DIR}/gif_packs/." "${INSTALL_DIR}/gif_packs/" 2>/dev/null || true
fi
chmod +x "${INSTALL_DIR}/knomi_usb_bridge.py" "${INSTALL_DIR}/knomi_studio.py" "${INSTALL_DIR}/knomi_gifs.py"

# Ensure user can access /dev/ttyUSB*
if getent group dialout >/dev/null 2>&1; then
  if ! id -nG "$RUN_USER" | grep -qw dialout; then
    echo "==> Adding ${RUN_USER} to 'dialout' group for USB serial access..."
    sudo usermod -aG dialout "$RUN_USER"
  fi
fi

# Verify unit tests cleanly before starting service
echo "==> Running host self-tests..."
python3 -m unittest discover -s "${INSTALL_DIR}" -v

EXTRA_FLAGS=""
if [[ "$READ_ONLY" -eq 1 ]]; then
  EXTRA_FLAGS="--read-only"
fi

SERVICE_FILE="/etc/systemd/system/${SERVICE_NAME}"
echo "==> Installing systemd service ${SERVICE_FILE}..."
sudo tee "$SERVICE_FILE" >/dev/null <<EOF
[Unit]
Description=Knomi-USB Klipper UDS Telemetry Bridge & Config Studio
After=network.target klipper.service
Wants=klipper.service

[Service]
Type=simple
User=${RUN_USER}
Group=${RUN_GROUP}
WorkingDirectory=${INSTALL_DIR}
ExecStart=/usr/bin/python3 -u ${INSTALL_DIR}/knomi_usb_bridge.py --serial-vid-pid ${VID_PID} --web-host ${WEB_HOST} --web-port ${WEB_PORT} ${EXTRA_FLAGS}
Restart=always
RestartSec=2
TimeoutStopSec=5
StandardOutput=journal
StandardError=journal

[Install]
WantedBy=multi-user.target
EOF

sudo systemctl daemon-reload
sudo systemctl enable --now "$SERVICE_NAME"
sleep 1.5

HOST_IP="$(hostname -I 2>/dev/null | awk '{print $1}' || true)"
HOST_NAME="$(hostname 2>/dev/null || echo 'localhost')"

echo ""
echo "================================================================="
echo "  Knomi-USB installed and running!"
echo "================================================================="
echo "  Service status:  sudo systemctl status ${SERVICE_NAME}"
echo "  Live logs:       journalctl -u ${SERVICE_NAME} -f"
echo "  Config Studio:   http://${HOST_NAME}.local:${WEB_PORT}"
if [[ -n "$HOST_IP" ]]; then
  echo "                   http://${HOST_IP}:${WEB_PORT}"
fi
echo ""
echo "  Note: Make sure your KNOMI V2 is flashed with Knomi-USB firmware"
echo "  (see README.md for esptool / PlatformIO flashing instructions)."
echo "================================================================="
