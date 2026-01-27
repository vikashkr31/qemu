#!/bin/bash
#
# cxl-ct3-watermark.sh - Inject watermark interrupts on a CXL CT3 device
#
# Usage:
#   ./cxl-ct3-watermark.sh hthresh [QMP_SOCK] [DEVICE_PATH]
#   ./cxl-ct3-watermark.sh lthresh [QMP_SOCK] [DEVICE_PATH]
#
# Arguments:
#   hthresh|lthresh
#                 - Which watermark interrupt to inject
#   QMP_SOCK      - Path to QMP unix socket (default: /tmp/qmp.sock)
#   DEVICE_PATH   - QOM path to the cxl-ct3 device
#                   (default: /machine/peripheral/cxl-ct3-0)
#
# ============================================================================
# QEMU Configuration
# ============================================================================
#
# To use this device, launch QEMU with arguments like the following.
# Adjust machine, kernel, memory, etc. to suit your setup.
#
#   qemu-system-x86_64 \
#     -machine q35,cxl=on \
#     -m 4G,maxmem=8G,slots=8 \
#     -smp 4 \
#     -kernel /path/to/bzImage \
#     -append "root=/dev/vda console=ttyS0" \
#     -drive file=/path/to/rootfs.qcow2,if=virtio,format=qcow2 \
#     -nographic \
#     \
#     `# --- QMP monitor socket ---` \
#     -qmp unix:/tmp/qmp.sock,server=on,wait=off \
#     \
#     `# --- CXL topology: host bridge + root port ---` \
#     -object memory-backend-file,id=cxl-mem0,share=on,mem-path=/tmp/cxl-ct3.raw,size=256M \
#     -object memory-backend-file,id=cxl-lsa0,share=on,mem-path=/tmp/cxl-lsa0.raw,size=256M \
#     -device pxb-cxl,bus_nr=12,bus=pcie.0,id=cxl.1 \
#     -device cxl-rp,port=0,bus=cxl.1,id=root_port0,chassis=0,slot=2 \
#     \
#     `# --- CXL Compressed Type3 device ---` \
#     -device cxl-ct3,bus=root_port0,volatile-memdev=cxl-mem0,lsa=cxl-lsa0,id=cxl-ct3-0 \
#     \
#     `# --- CFMWS window (required for CXL memory) ---` \
#     -M cxl-fmw.0.targets.0=cxl.1,cxl-fmw.0.size=4G,cxl-fmw.0.interleave-granularity=8k
#
# ============================================================================
# MSI-X Vector Map for the driver
# ============================================================================
#
#   Vector 12 = Low threshold watermark interrupt
#   Vector 13 = High threshold watermark interrupt
#
# The driver should request at least 14 MSI-X vectors via
# pci_alloc_irq_vectors() and register handlers for vectors 12 and 13.
#
# ============================================================================

set -euo pipefail

usage() {
    cat <<'EOF'
cxl-ct3-watermark.sh - Inject watermark interrupts on a CXL CT3 device

Usage:
    ./cxl-ct3-watermark.sh hthresh|lthresh [QMP_SOCK] [DEVICE_PATH]

Arguments:
    hthresh       Fire MSI-X vector 13, signaling the driver that free
                  memory has crossed above the high threshold.
    lthresh       Fire MSI-X vector 12, signaling the driver that free
                  memory has crossed below the low threshold.
    QMP_SOCK      Path to the QMP unix socket (default: /tmp/qmp.sock).
    DEVICE_PATH   QOM path to the cxl-ct3 device
                  (default: /machine/peripheral/cxl-ct3-0).

Examples:
    ./cxl-ct3-watermark.sh hthresh
    ./cxl-ct3-watermark.sh lthresh /tmp/qmp.sock
    ./cxl-ct3-watermark.sh lthresh /tmp/qmp.sock /machine/peripheral/my-ct3

Requires:
    socat         Used to speak QMP over the unix socket.

QEMU launch example:
    qemu-system-x86_64 \
      -machine q35,cxl=on \
      -m 4G,maxmem=8G,slots=8 \
      -qmp unix:/tmp/qmp.sock,server=on,wait=off \
      -object memory-backend-file,id=cxl-mem0,share=on,mem-path=/tmp/cxl-ct3.raw,size=256M \
      -object memory-backend-file,id=cxl-lsa0,share=on,mem-path=/tmp/cxl-lsa0.raw,size=256M \
      -device pxb-cxl,bus_nr=12,bus=pcie.0,id=cxl.1 \
      -device cxl-rp,port=0,bus=cxl.1,id=root_port0,chassis=0,slot=2 \
      -device cxl-ct3,bus=root_port0,volatile-memdev=cxl-mem0,lsa=cxl-lsa0,id=cxl-ct3-0 \
      -M cxl-fmw.0.targets.0=cxl.1,cxl-fmw.0.size=4G,cxl-fmw.0.interleave-granularity=8k
EOF
    exit 0
}

if [[ "${1:-}" == "-h" || "${1:-}" == "--help" || $# -eq 0 ]]; then
    usage
fi

ACTION="$1"
QMP_SOCK="${2:-/tmp/qmp.sock}"
DEVICE_PATH="${3:-/machine/peripheral/cxl-ct3-0}"

case "$ACTION" in
    hthresh)
        CMD="cxl-inject-ct3-hthresh-watermark"
        ;;
    lthresh)
        CMD="cxl-inject-ct3-lthresh-watermark"
        ;;
    *)
        echo "Error: first argument must be 'hthresh' or 'lthresh'" >&2
        echo "Run '$0 --help' for usage." >&2
        exit 1
        ;;
esac

# Send QMP handshake + command, then close.
# Use coproc for bidirectional communication with socat.
coproc SOCAT { socat - UNIX-CONNECT:"$QMP_SOCK"; }

# Read server greeting
read -r _greeting <&${SOCAT[0]}

# Negotiate capabilities
echo '{"execute":"qmp_capabilities"}' >&${SOCAT[1]}
read -r _response <&${SOCAT[0]}

# Send the watermark command
echo "{\"execute\":\"${CMD}\",\"arguments\":{\"path\":\"${DEVICE_PATH}\"}}" >&${SOCAT[1]}
read -r response <&${SOCAT[0]}
echo "$response"

# Close write end and wait for socat to exit
exec {SOCAT[1]}>&-
wait $SOCAT_PID 2>/dev/null

echo "${ACTION} watermark injected on ${DEVICE_PATH}"
