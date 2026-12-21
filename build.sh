#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DOCKER_DIR="${ROOT_DIR}/docker"
SOURCE_DIR="${ROOT_DIR}"
OUTPUT_DIR="${ROOT_DIR}/build-output"
IMAGE_NAME="pudimcoin-builder:ubuntu18.04"
CACHE_VOLUME="pudimcoin-build-cache"

TARGET="${1:-windows}"
shift || true

NO_QT=0
CLEAN=0
REBUILD_IMAGE=0
JOBS=""

while [ $# -gt 0 ]; do
    case "$1" in
        --no-qt) NO_QT=1 ;;
        --clean) CLEAN=1 ;;
        --rebuild-image) REBUILD_IMAGE=1 ;;
        --jobs) JOBS="$2"; shift ;;
        *) echo "Opcao desconhecida: $1" >&2; exit 1 ;;
    esac
    shift
done

if [ "${REBUILD_IMAGE}" = "1" ] || [ -z "$(docker images -q "${IMAGE_NAME}")" ]; then
    docker build -t "${IMAGE_NAME}" "${DOCKER_DIR}"
fi

mkdir -p "${OUTPUT_DIR}"

ENV_ARGS=(-e "NO_QT=${NO_QT}" -e "CLEAN=${CLEAN}")
if [ -n "${JOBS}" ]; then
    ENV_ARGS+=(-e "JOBS=${JOBS}")
fi

docker run --rm \
    -v "${SOURCE_DIR}:/src:ro" \
    -v "${OUTPUT_DIR}:/out" \
    -v "${CACHE_VOLUME}:/cache" \
    "${ENV_ARGS[@]}" \
    "${IMAGE_NAME}" "${TARGET}"
