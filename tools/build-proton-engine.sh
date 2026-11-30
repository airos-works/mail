#!/usr/bin/env bash
# Build Mail's Proton engine helper from the adjacent Proton Mail Bridge fork
# (cmd/mail-engine, GPL-3.0-or-later). Mail runs it as lib/mail/ProtonEngine;
# see docs/PROTON_SETUP.md. The Bridge checkout is only read and built in: its
# sources are not changed.
set -euo pipefail
MAIL_ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
MAIL_BRIDGE_SOURCE=${MAIL_BRIDGE_SOURCE:-$MAIL_ROOT/../proton-bridge}
MAIL_PROTON_BUILD=${MAIL_PROTON_BUILD:-$MAIL_ROOT/.cache/proton-engine}
[[ -x $MAIL_BRIDGE_SOURCE/tools/haiku/build-mail-engine.sh ]] || {
    echo "No Bridge fork with the mail engine at $MAIL_BRIDGE_SOURCE (set MAIL_BRIDGE_SOURCE)." >&2; exit 1; }
MAIL_BRIDGE_SOURCE=$(cd -- "$MAIL_BRIDGE_SOURCE" && pwd)
mkdir -p "$MAIL_PROTON_BUILD"
MAIL_PROTON_BUILD=$(cd -- "$MAIL_PROTON_BUILD" && pwd)
(
    cd "$MAIL_BRIDGE_SOURCE"
    # A caller with its own Haiku Go toolchain and compilers sets GOOS=haiku.
    [[ ${GOOS:-} == haiku ]] || source tools/haiku/env.sh
    BRIDGE_BUILD_DIR=$MAIL_PROTON_BUILD tools/haiku/build-mail-engine.sh
)
# What the package says about the helper it carries.
{
    echo 'Proton engine helper of Mail (lib/mail/ProtonEngine)'
    echo 'Built from cmd/mail-engine of the air/OS port of Proton Mail Bridge.'
    echo "Source:   $(git -C "$MAIL_BRIDGE_SOURCE" remote get-url origin 2>/dev/null | sed -e 's#^git@github.com:#https://github.com/#' || echo unknown)"
    echo "Revision: $(git -C "$MAIL_BRIDGE_SOURCE" rev-parse HEAD 2>/dev/null || echo unknown)$(
        [[ -z $(git -C "$MAIL_BRIDGE_SOURCE" status --porcelain 2>/dev/null) ]] || echo ' plus uncommitted changes')"
    echo 'License:  GNU General Public License, version 3 or later (see LICENSE and COPYING_NOTES.md)'
} > "$MAIL_PROTON_BUILD/SOURCE.txt"
printf '%s\n' "$MAIL_PROTON_BUILD/mail-engine"
