#!/bin/sh
# Build gangstarwch_nx.nro (the launcher) with the runtime's launcher build
# (devkitPro's 64-bit toolchain container). Build the wrapper first
# (../build.sh): the NRO carries ../gangstarwch_nx.nsp and ../gangstarwch_nx.build.
HERE="$(cd "$(dirname "$0")" && pwd)"
LAUNCHER_DIR="$HERE" PAYLOAD=gangstarwch_nx exec "$HERE/../runtime/launcher/build.sh" "$@"
