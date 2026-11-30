#!/usr/bin/env bash
# Build the Bridge fork's engine tests for air/OS. The test binary hosts a
# disposable Proton API server and is also the engine that Mail's test programs
# start (tools/test-native-proton.py). The Bridge checkout is not changed.
set -euo pipefail
MAIL_ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
MAIL_BRIDGE_SOURCE=${MAIL_BRIDGE_SOURCE:-$MAIL_ROOT/../proton-bridge}
MAIL_PROTON_BUILD=${MAIL_PROTON_BUILD:-$MAIL_ROOT/.cache/proton-engine}
mkdir -p "$MAIL_PROTON_BUILD"
MAIL_PROTON_BUILD=$(cd -- "$MAIL_PROTON_BUILD" && pwd)
cd "$MAIL_BRIDGE_SOURCE"
[[ -f vendor/modules.txt ]] || { echo 'Prepare the Bridge vendor tree first: bash tools/build-proton-engine.sh.' >&2; exit 1; }
source tools/haiku/env.sh
go test -mod=vendor -p "${JOBS:-4}" -ldflags '-s -w' -c -o "$MAIL_PROTON_BUILD/mailengine.test" ./internal/mailengine
git rev-parse HEAD > "$MAIL_PROTON_BUILD/fixture-revision.txt"
printf '%s\n' "$MAIL_PROTON_BUILD/mailengine.test"
