#!/usr/bin/env bash
# i3 upstream kaynagini third_party/i3 altina aktarir (istege bagli).
# Kullanim: scripts/import_i3.sh [commit]
set -euo pipefail
cd "$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
COMMIT="${1:-8a97b0feaf1aefc1a3a9828c29df8d540344f741}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
git clone --filter=blob:none --no-checkout https://github.com/i3/i3.git "$TMP/i3"
git -C "$TMP/i3" checkout "$COMMIT"
rm -rf third_party/i3
mkdir -p third_party/i3
(cd "$TMP/i3" && tar --exclude=.git -cf - .) | (cd third_party/i3 && tar -xf -)
printf '%s  i3 upstream (https://github.com/i3/i3)\n' "$COMMIT" > third_party/i3/UPSTREAM
echo "i3 kaynagi third_party/i3 altina aktarildi ($COMMIT)"
