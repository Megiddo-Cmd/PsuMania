#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

# 1. Fetch single-header MP3/OGG decoders if missing
mkdir -p third_party
if [[ ! -f third_party/minimp3.h ]]; then
  echo "[Psu!Mania] Downloading minimp3.h..."
  curl -fsSL "https://raw.githubusercontent.com/lieff/minimp3/master/minimp3.h" -o third_party/minimp3.h
fi
if [[ ! -f third_party/stb_vorbis.c ]]; then
  echo "[Psu!Mania] Downloading stb_vorbis.c..."
  curl -fsSL "https://raw.githubusercontent.com/nothings/stb/master/stb_vorbis.c" -o third_party/stb_vorbis.c
fi

# 2. Verify PSPSDK environment
if ! command -v psp-config >/dev/null 2>&1; then
  if [[ -d "${HOME}/pspdev/bin" ]]; then
    export PSPDEV="${HOME}/pspdev"
    export PATH="$PSPDEV/bin:$PATH"
  elif [[ -d "/opt/pspdev/bin" ]]; then
    export PSPDEV="/opt/pspdev"
    export PATH="$PSPDEV/bin:$PATH"
  else
    echo "[ERROR] psp-config not found. Install PSPDEV (https://pspdev.github.io/) and add \$PSPDEV/bin to PATH."
    exit 1
  fi
fi

# 3. Build EBOOT.PBP
make clean
make -j"$(nproc 2>/dev/null || echo 2)"
echo "[OK] Built: $SCRIPT_DIR/EBOOT.PBP"
