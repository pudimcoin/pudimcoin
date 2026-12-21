#!/usr/bin/env bash
set -euo pipefail

TARGET="${1:-windows}"
JOBS="${JOBS:-$(nproc)}"
NO_QT="${NO_QT:-0}"
CLEAN="${CLEAN:-0}"

SRC_DIR="/src"
OUT_DIR="/out"
CACHE_DIR="/cache"
SOURCES_DIR="${CACHE_DIR}/sources"
DEPENDS_CACHE_DIR="${CACHE_DIR}/depends-built"

mkdir -p "${SOURCES_DIR}" "${DEPENDS_CACHE_DIR}" "${OUT_DIR}"

sync_source() {
    local work_dir="$1"
    mkdir -p "${work_dir}"
    echo "==> Sincronizando codigo-fonte para ${work_dir}..."
    rsync -a --delete \
        --exclude '.git/' \
        --exclude '/build-output/' \
        --exclude '/docker/' \
        --exclude 'depends/built/' \
        --exclude 'depends/sources/' \
        --exclude 'depends/work/' \
        --exclude 'depends/x86_64-w64-mingw32/' \
        --exclude 'depends/x86_64-pc-linux-gnu/' \
        --exclude 'autom4te.cache/' \
        --exclude 'release/' \
        --exclude '*.o' \
        --exclude '*.a' \
        --exclude '*.la' \
        --exclude '*.lo' \
        --exclude '*.Po' \
        --exclude '*.Plo' \
        --exclude '/Makefile' \
        --exclude '/Makefile.in' \
        --exclude '/src/Makefile' \
        --exclude '/src/Makefile.in' \
        --exclude '/configure' \
        --exclude '/config.status' \
        --exclude '/config.log' \
        --exclude '/libtool' \
        --exclude 'src/config/bitcoin-config.h' \
        --exclude 'src/obj/' \
        --exclude 'src/pudimcoind' \
        --exclude 'src/pudimcoind.exe' \
        --exclude 'src/pudimcoin-cli' \
        --exclude 'src/pudimcoin-cli.exe' \
        --exclude 'src/pudimcoin-tx' \
        --exclude 'src/pudimcoin-tx.exe' \
        --exclude 'src/pudimcoin-wallet' \
        --exclude 'src/pudimcoin-wallet.exe' \
        --exclude 'src/qt/pudimcoin-qt' \
        --exclude 'src/qt/pudimcoin-qt.exe' \
        "${SRC_DIR}/" "${work_dir}/"
}

build_target() {
    local name="$1"
    local host="$2"
    local work_dir="${CACHE_DIR}/work/${name}"
    local target_out="${OUT_DIR}/${name}"

    if [ "${CLEAN}" = "1" ]; then
        echo "==> Limpando cache de build (${name})..."
        rm -rf "${work_dir}"
    fi

    sync_source "${work_dir}"
    cd "${work_dir}"

    local depends_args=(
        "HOST=${host}"
        "SOURCES_PATH=${SOURCES_DIR}"
        "BASE_CACHE=${DEPENDS_CACHE_DIR}"
        "-j${JOBS}"
    )
    if [ "${NO_QT}" = "1" ]; then
        depends_args+=("NO_QT=1")
    fi

    echo "==> [${name}] Compilando dependencias (${host})..."
    make -C depends "${depends_args[@]}"

    if [ ! -f ./configure ]; then
        echo "==> [${name}] Executando autogen.sh..."
        ./autogen.sh
    fi

    local configure_args=("--prefix=/")
    if [ "${NO_QT}" = "1" ]; then
        configure_args+=("--without-gui")
    fi

    echo "==> [${name}] Executando configure..."
    CONFIG_SITE="${work_dir}/depends/${host}/share/config.site" ./configure "${configure_args[@]}"

    echo "==> [${name}] Compilando Pudimcoin (-j${JOBS})..."
    make -j"${JOBS}"

    mkdir -p "${target_out}"
    if [ "${name}" = "windows" ]; then
        if [ "${NO_QT}" != "1" ]; then
            echo "==> [windows] Gerando instalador NSIS (make deploy)..."
            make deploy
            cp -f pudimcoin-*-win64-setup.exe "${target_out}/" 2>/dev/null || true
        fi
        for bin in src/pudimcoind.exe src/pudimcoin-cli.exe src/pudimcoin-tx.exe src/pudimcoin-wallet.exe src/qt/pudimcoin-qt.exe; do
            if [ -f "${bin}" ]; then
                x86_64-w64-mingw32-strip "${bin}" || true
                cp -f "${bin}" "${target_out}/"
            fi
        done
    else
        for bin in src/pudimcoind src/pudimcoin-cli src/pudimcoin-tx src/pudimcoin-wallet src/qt/pudimcoin-qt; do
            if [ -f "${bin}" ]; then
                strip "${bin}" || true
                cp -f "${bin}" "${target_out}/"
            fi
        done
    fi

    echo "==> [${name}] Concluido! Artefatos em ${target_out}:"
    ls -lh "${target_out}"
}

case "${TARGET}" in
    windows|win)
        build_target "windows" "x86_64-w64-mingw32"
        ;;
    linux)
        build_target "linux" "x86_64-pc-linux-gnu"
        ;;
    all|both|windows+linux)
        build_target "windows" "x86_64-w64-mingw32"
        build_target "linux" "x86_64-pc-linux-gnu"
        ;;
    *)
        echo "Alvo invalido: ${TARGET}. Use: windows, linux ou all" >&2
        exit 1
        ;;
esac
