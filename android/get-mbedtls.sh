#!/usr/bin/env bash
# get-mbedtls.sh FOLDER [ARCHIVE]: the source of Mbed TLS, which Wi-Fi play needs, checked and unpacked into the new FOLDER.
set -euo pipefail

VERSION=4.1.2
SHA256=392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126
URL="https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-${VERSION}/mbedtls-${VERSION}.tar.bz2"

fail() { echo "Error: $*" >&2; exit 1; }

if [[ $# -lt 1 || $# -gt 2 || "$1" == -* || -z "$1" ]]; then
    echo "Usage: get-mbedtls.sh FOLDER [ARCHIVE]" >&2
    echo "Downloads Mbed TLS ${VERSION}, or takes ARCHIVE, checks it and unpacks it into FOLDER, which must not exist yet." >&2
    exit 2
fi
[[ ! -e "$1" && ! -L "$1" ]] || fail "$1 is already there; nothing was changed"

REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
NEAREST="$(dirname -- "$1")"
while [[ ! -d "${NEAREST}" ]]; do NEAREST="$(dirname -- "${NEAREST}")"; done
NEAREST="$(cd -- "${NEAREST}" && pwd -P)"
[[ "${NEAREST}/" != "${REPO_ROOT}/"* ]] || fail "$1 is inside the source tree; choose a folder outside it"
mkdir -p -- "$(dirname -- "$1")"
PARENT="$(cd -- "$(dirname -- "$1")" && pwd -P)"
TARGET="${PARENT%/}/$(basename -- "$1")"
[[ "${TARGET}/" != "${REPO_ROOT}/"* ]] || fail "${TARGET} is inside the source tree; choose a folder outside it"

WORK="$(mktemp -d "${PARENT%/}/.mbedtls-XXXXXX")"
trap 'rm -rf -- "${WORK}"' EXIT

if [[ $# -eq 2 ]]; then
    [[ -f "$2" ]] || fail "no archive at $2"
    cp -- "$2" "${WORK}/archive"
else
    curl --fail --location --silent --show-error --proto '=https' --connect-timeout 20 -o "${WORK}/archive" "${URL}" ||
        fail "could not download ${URL}"
fi

if command -v sha256sum >/dev/null 2>&1; then
    SUM="$(sha256sum < "${WORK}/archive")"
else
    SUM="$(shasum -a 256 < "${WORK}/archive")"
fi
[[ "${SUM%% *}" == "${SHA256}" ]] || fail "the archive is not the release of Mbed TLS ${VERSION}: SHA-256 ${SUM%% *}, expected ${SHA256}"

mkdir "${WORK}/source"
tar -xjf "${WORK}/archive" -C "${WORK}/source" --strip-components=1 || fail "could not unpack the archive"
mv -- "${WORK}/source" "${TARGET}"
echo "Mbed TLS ${VERSION} is in ${TARGET}"
echo "Build with D2_MBEDTLS_DIR=${TARGET} (android/build-apk.sh) or -DD2_MBEDTLS_DIR=${TARGET} (cmake)"
