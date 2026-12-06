#!/bin/sh
# Fetches the station file parser of Smart Parks Protect (MIT) at a pinned commit, for the
# line-format test in tests/host. The parser is the contract; it is not copied into this
# repository (docs/decisions.md, D14). To move the pin, change the commit and the checksum
# together and record why in docs/decisions.md.
set -eu

COMMIT="8ae4c5a7169113fb83e6a04f8ef17764a5650c93"
SHA256="4bf6fd6967c1a0984c945b3ce9a69fee8601aebcfe7dfe92a14b4d19a85eedcd"
URL="https://raw.githubusercontent.com/SmartParksOrg/smartparks-protect/${COMMIT}/shared/shared/station_files.py"

DIR="$(cd "$(dirname "$0")/.." && pwd)/tests/host/.cache"
FILE="${DIR}/station_files.py"

mkdir -p "$DIR"
curl --fail --silent --show-error --location --output "${FILE}.tmp" "$URL"
echo "${SHA256}  ${FILE}.tmp" | sha256sum --check --quiet
mv "${FILE}.tmp" "$FILE"
echo "Protect parser at ${COMMIT} in ${FILE}"
