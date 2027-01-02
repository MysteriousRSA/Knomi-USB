#!/usr/bin/env bash
# Knomi-USB Linux Host Installer (systemd + Embedded Config Studio Web UI)
# Works on Raspberry Pi OS, Armbian, MainsailOS, FluiddPi, Debian, and Ubuntu Klipper hosts.
#
# Usage:
#   bash scripts/install.sh
#   bash scripts/install.sh --port 6969 --dir "$HOME/knomi-usb" --read-only
#   bash scripts/install.sh --moonraker-url http://printer.local:7125 --hz 4
#   bash scripts/install.sh --uninstall
#   bash scripts/install.sh --uninstall --purge
set -euo pipefail

REPO_URL="${KNOMI_REPO_URL:-https://github.com/MysteriousRSA/Knomi-USB.git}"
INSTALL_DIR="${KNOMI_INSTALL_DIR:-$HOME/knomi-usb}"
WEB_PORT="${KNOMI_WEB_PORT:-6969}"
WEB_HOST="${KNOMI_WEB_HOST:-0.0.0.0}"
VID_PID="${KNOMI_VID_PID:-1a86:7522}"
MOONRAKER_URL="${KNOMI_MOONRAKER_URL:-http://127.0.0.1:7125}"
TELEM_HZ="${KNOMI_HZ:-2}"
READ_ONLY=0
LITE_MODE=0
HEADLESS=0
UNINSTALL=0
PURGE=0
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
  --moonraker-url <url>  Initial Moonraker URL and port (default: http://127.0.0.1:7125)
  --hz <num>          Active telemetry update rate in Hz (default: 2)
  --lite              Skip motion_report/toolhead queries for low-power hosts
  --headless          Disable embedded Config Studio Web UI (--web-port 0)
  --read-only         Disable touchscreen Klipper G-code control (monitor-only mode)
  --skip-apt          Skip installing optional python3-pil via apt
  --uninstall         Stop, disable, and remove the systemd service
  --purge             With --uninstall, also delete the installation directory
  -h, --help          Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --dir)       INSTALL_DIR="$2"; shift 2 ;;
    --port)      WEB_PORT="$2"; shift 2 ;;
    --host)      WEB_HOST="$2"; shift 2 ;;
    --vid-pid)   VID_PID="$2"; shift 2 ;;
    --moonraker-url) MOONRAKER_URL="$2"; shift 2 ;;
    --hz)        TELEM_HZ="$2"; shift 2 ;;
    --lite)      LITE_MODE=1; shift ;;
    --headless)  HEADLESS=1; WEB_PORT=0; shift ;;
    --read-only) READ_ONLY=1; shift ;;
    --skip-apt)  SKIP_APT=1; shift ;;
    --uninstall) UNINSTALL=1; shift ;;
    --purge)     PURGE=1; shift ;;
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
  if [[ "$PURGE" -eq 1 && -n "$INSTALL_DIR" && "$INSTALL_DIR" != "/" && -d "$INSTALL_DIR" ]]; then
    echo "==> Removing ${INSTALL_DIR}..."
    rm -rf "$INSTALL_DIR"
    echo "Removed ${SERVICE_NAME} and ${INSTALL_DIR}."
  else
    echo "Removed ${SERVICE_NAME}. Files in ${INSTALL_DIR} were kept (pass --purge to delete)."
  fi
  exit 0
fi

echo "==> Knomi-USB Installer"
echo "    User:        ${RUN_USER}"
echo "    Install dir: ${INSTALL_DIR}"
if [[ "$WEB_PORT" -gt 0 ]]; then
  echo "    Web UI:      http://$(hostname -f 2>/dev/null || hostname):${WEB_PORT}"
else
  echo "    Web UI:      disabled (headless)"
fi
echo "    USB VID:PID: ${VID_PID}"
echo "    Rate:        ${TELEM_HZ} Hz"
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

# Optional esptool hint for browser .bin firmware updates
if command -v esptool >/dev/null 2>&1 || command -v esptool.py >/dev/null 2>&1 || python3 -m esptool version >/dev/null 2>&1; then
  ESPTOOL_STATUS="available (browser .bin updates enabled)"
else
  ESPTOOL_STATUS="not found (optional — install 'pip install esptool' for browser .bin flashing)"
fi

# Locate source host/ directory (safe under `set -u` when piped via `curl | bash`)
SCRIPT_SRC="${BASH_SOURCE[0]:-}"
SCRIPT_DIR=""
if [[ -n "$SCRIPT_SRC" && -e "$SCRIPT_SRC" ]]; then
  SCRIPT_DIR="$(cd "$(dirname "$SCRIPT_SRC")" 2>/dev/null && pwd || true)"
fi

SRC_HOST_DIR=""
if [[ -n "$SCRIPT_DIR" && -f "${SCRIPT_DIR}/../host/knomi_usb_bridge.py" ]]; then
  SRC_HOST_DIR="$(cd "${SCRIPT_DIR}/../host" && pwd)"
else
  if ! command -v git >/dev/null 2>&1; then
    echo "ERROR: git is required when running install.sh outside a cloned repo." >&2
    exit 1
  fi
  TMP_CLONE="$(mktemp -d)"
  trap 'rm -rf "$TMP_CLONE"' EXIT
  echo "==> Cloning Knomi-USB from ${REPO_URL}..."
  git clone --depth 1 "$REPO_URL" "$TMP_CLONE"
  SRC_HOST_DIR="${TMP_CLONE}/host"
fi

echo "==> Installing host bridge, Config Studio, and GIF packs into ${INSTALL_DIR}..."
MOONRAKER_URL="$(PYTHONPATH="$SRC_HOST_DIR" python3 -c \
  'from knomi_moonraker import normalize_url; import sys; print(normalize_url(sys.argv[1]))' "$MOONRAKER_URL")"
echo "    Initial Moonraker URL: ${MOONRAKER_URL}"
mkdir -p "${INSTALL_DIR}/default_gifs"
for f in knomi_usb_bridge.py knomi_moonraker.py knomi_studio.py knomi_hbb.py knomi_gifs.py generate_default_gifs.py test_bridge.py test_moonraker.py test_hbb.py; do
  if [[ -f "${SRC_HOST_DIR}/${f}" ]]; then
    cp -f "${SRC_HOST_DIR}/${f}" "${INSTALL_DIR}/"
  fi
done
if [[ -d "${SRC_HOST_DIR}/default_gifs" ]]; then
  cp -f "${SRC_HOST_DIR}/default_gifs/"*.gif "${INSTALL_DIR}/default_gifs/" 2>/dev/null || true
fi
if [[ -d "${SRC_HOST_DIR}/gif_packs" ]]; then
  mkdir -p "${INSTALL_DIR}/gif_packs"
  cp -rf "${SRC_HOST_DIR}/gif_packs/." "${INSTALL_DIR}/gif_packs/" 2>/dev/null || true
fi
chmod +x "${INSTALL_DIR}/knomi_usb_bridge.py" "${INSTALL_DIR}/knomi_studio.py" "${INSTALL_DIR}/knomi_gifs.py"

if [[ "$(id -u)" -eq 0 && "$RUN_USER" != "root" ]]; then
  chown -R "${RUN_USER}:${RUN_GROUP}" "${INSTALL_DIR}"
fi

# Ensure user can access /dev/ttyUSB*
if getent group dialout >/dev/null 2>&1; then
  if ! id -nG "$RUN_USER" | grep -qw dialout; then
    echo "==> Adding ${RUN_USER} to 'dialout' group for USB serial access..."
    sudo usermod -aG dialout "$RUN_USER"
  fi
fi

# Verify unit tests cleanly before starting/restarting service
echo "==> Running host self-tests..."
python3 -m unittest discover -s "${INSTALL_DIR}" -v

EXTRA_FLAGS="--hz ${TELEM_HZ}"
if [[ "$READ_ONLY" -eq 1 ]]; then
  EXTRA_FLAGS="${EXTRA_FLAGS} --read-only"
fi
if [[ "$LITE_MODE" -eq 1 ]]; then
  EXTRA_FLAGS="${EXTRA_FLAGS} --lite"
fi

SERVICE_FILE="/etc/systemd/system/${SERVICE_NAME}"
# Escape systemd specifiers and environment expansion in the URL.
UNIT_MOONRAKER_URL="${MOONRAKER_URL//%/%%}"
UNIT_MOONRAKER_URL="${UNIT_MOONRAKER_URL//\$/\$\$}"
echo "==> Installing systemd service ${SERVICE_FILE}..."
sudo tee "$SERVICE_FILE" >/dev/null <<EOF
[Unit]
Description=Knomi-USB Moonraker Telemetry Bridge & Config Studio
After=network.target

[Service]
Type=simple
User=${RUN_USER}
Group=${RUN_GROUP}
WorkingDirectory=${INSTALL_DIR}
ExecStart=/usr/bin/python3 -u ${INSTALL_DIR}/knomi_usb_bridge.py --moonraker-url "${UNIT_MOONRAKER_URL}" --serial-vid-pid ${VID_PID} --web-host ${WEB_HOST} --web-port ${WEB_PORT} ${EXTRA_FLAGS}
Restart=always
RestartSec=2
TimeoutStopSec=5
Nice=10
IOSchedulingClass=best-effort
IOSchedulingPriority=7
StandardOutput=journal
StandardError=journal

[Install]
WantedBy=multi-user.target
EOF

sudo systemctl daemon-reload
sudo systemctl enable "$SERVICE_NAME"
sudo systemctl restart "$SERVICE_NAME"
sleep 1.5

# Detect KNOMI V2 USB device via sysfs
TARGET_VID="$(echo "$VID_PID" | cut -d: -f1 | tr '[:upper:]' '[:lower:]')"
TARGET_PID="$(echo "$VID_PID" | cut -d: -f2 | tr '[:upper:]' '[:lower:]')"
USB_DETECTED="not detected yet (plug in KNOMI V2 via USB-C; bridge auto-connects)"
for dev in /sys/bus/usb/devices/*; do
  if [[ -r "${dev}/idVendor" && -r "${dev}/idProduct" ]]; then
    v="$(tr '[:upper:]' '[:lower:]' < "${dev}/idVendor")"
    p="$(tr '[:upper:]' '[:lower:]' < "${dev}/idProduct")"
    if [[ "$v" == "$TARGET_VID" && "$p" == "$TARGET_PID" ]]; then
      USB_DETECTED="detected (${VID_PID})"
      break
    fi
  fi
done

HOST_IP="$(hostname -I 2>/dev/null | awk '{print $1}' || true)"
HOST_NAME="$(hostname 2>/dev/null || echo 'localhost')"

echo ""
echo "================================================================="
echo "  Knomi-USB installed and running!"
echo "================================================================="
echo "  KNOMI V2 USB:    ${USB_DETECTED}"
echo "  esptool:         ${ESPTOOL_STATUS}"
echo "  Service status:  sudo systemctl status ${SERVICE_NAME}"
echo "  Live logs:       journalctl -u ${SERVICE_NAME} -f"
echo "  Config Studio:   http://${HOST_NAME}.local:${WEB_PORT}"
if [[ -n "$HOST_IP" ]]; then
  echo "                   http://${HOST_IP}:${WEB_PORT}"
fi
echo ""
echo "  Re-run this installer anytime to update host files & restart."
echo "  Note: Make sure your KNOMI V2 is flashed with Knomi-USB firmware"
echo "  (see README.md for esptool / PlatformIO flashing instructions)."
echo "================================================================="
