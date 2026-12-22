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
        --exclude 'depends/aarch64-linux-gnu/' \
        --exclude 'depends/arm-linux-gnueabihf/' \
        --exclude 'autom4te.cache/' \
        --exclude 'release/' \
        --exclude '.deps/' \
        --exclude '.libs/' \
        --exclude '/aclocal.m4' \
        --exclude '/build-aux/config.guess' \
        --exclude '/build-aux/config.sub' \
        --exclude '/build-aux/depcomp' \
        --exclude '/build-aux/install-sh' \
        --exclude '/build-aux/ltmain.sh' \
        --exclude '/build-aux/missing' \
        --exclude '/build-aux/compile' \
        --exclude '/build-aux/test-driver' \
        --exclude '/build-aux/m4/libtool.m4' \
        --exclude '/build-aux/m4/lt*.m4' \
        --exclude 'src/config/bitcoin-config.h.in' \
        --exclude 'src/config/stamp-h1' \
        --exclude 'src/qt/moc_*.cpp' \
        --exclude 'src/qt/*.moc' \
        --exclude 'src/qt/qrc_*.cpp' \
        --exclude 'src/qt/forms/ui_*.h' \
        --exclude 'src/qt/locale/*.qm' \
        --exclude 'src/univalue/gen' \
        --exclude 'src/leveldb/*.a' \
        --exclude 'src/leveldb/out-static/' \
        --exclude 'src/leveldb/out-shared/' \
        --exclude 'src/leveldb/build_config.mk' \
        --exclude '*.o' \
        --exclude '*.a' \
        --exclude '*.la' \
        --exclude '*.lo' \
        --exclude '*.Po' \
        --exclude '*.Plo' \
        --exclude '*.dirstamp' \
        --exclude '*.qm' \
        --exclude '/Makefile' \
        --exclude '/Makefile.in' \
        --exclude '/src/Makefile' \
        --exclude '/src/Makefile.in' \
        --exclude '/doc/man/Makefile' \
        --exclude '/doc/man/Makefile.in' \
        --exclude '/configure' \
        --exclude '/config.status' \
        --exclude '/config.log' \
        --exclude '/libtool' \
        --exclude 'src/config/bitcoin-config.h' \
        --exclude 'src/obj/' \
        --exclude 'src/secp256k1-zkp/Makefile' \
        --exclude 'src/secp256k1-zkp/Makefile.in' \
        --exclude 'src/secp256k1-zkp/configure' \
        --exclude 'src/secp256k1-zkp/config.status' \
        --exclude 'src/secp256k1-zkp/config.log' \
        --exclude 'src/secp256k1-zkp/libtool' \
        --exclude 'src/secp256k1-zkp/aclocal.m4' \
        --exclude 'src/secp256k1-zkp/autom4te.cache/' \
        --exclude 'src/secp256k1-zkp/build-aux/config.guess' \
        --exclude 'src/secp256k1-zkp/build-aux/config.sub' \
        --exclude 'src/secp256k1-zkp/build-aux/depcomp' \
        --exclude 'src/secp256k1-zkp/build-aux/install-sh' \
        --exclude 'src/secp256k1-zkp/build-aux/ltmain.sh' \
        --exclude 'src/secp256k1-zkp/build-aux/missing' \
        --exclude 'src/secp256k1-zkp/build-aux/compile' \
        --exclude 'src/secp256k1-zkp/build-aux/test-driver' \
        --exclude 'src/secp256k1-zkp/build-aux/m4/libtool.m4' \
        --exclude 'src/secp256k1-zkp/build-aux/m4/lt*.m4' \
        --exclude 'src/secp256k1-zkp/src/libsecp256k1-config.h' \
        --exclude 'src/secp256k1-zkp/src/libsecp256k1-config.h.in' \
        --exclude 'src/univalue/Makefile' \
        --exclude 'src/univalue/Makefile.in' \
        --exclude 'src/univalue/configure' \
        --exclude 'src/univalue/config.status' \
        --exclude 'src/univalue/config.log' \
        --exclude 'src/univalue/libtool' \
        --exclude 'src/univalue/aclocal.m4' \
        --exclude 'src/univalue/autom4te.cache/' \
        --exclude 'src/univalue/build-aux/config.guess' \
        --exclude 'src/univalue/build-aux/config.sub' \
        --exclude 'src/univalue/build-aux/depcomp' \
        --exclude 'src/univalue/build-aux/install-sh' \
        --exclude 'src/univalue/build-aux/ltmain.sh' \
        --exclude 'src/univalue/build-aux/missing' \
        --exclude 'src/univalue/build-aux/compile' \
        --exclude 'src/univalue/build-aux/test-driver' \
        --exclude 'src/univalue/build-aux/m4/libtool.m4' \
        --exclude 'src/univalue/build-aux/m4/lt*.m4' \
        --exclude 'src/univalue/univalue-config.h' \
        --exclude 'src/univalue/univalue-config.h.in' \
        --exclude 'share/setup.nsi' \
        --exclude 'share/qt/Info.plist' \
        --exclude 'pudimcoin-*-setup.exe' \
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

    local ran_autogen=0
    if [ ! -f ./configure ] || [ ! -f ./build-aux/install-sh ] || [ ! -f ./doc/man/Makefile.in ] || [ ! -f ./src/univalue/univalue-config.h.in ] || [ ! -f ./src/secp256k1-zkp/src/libsecp256k1-config.h.in ] || [ ./configure.ac -nt ./configure ] || [ ./build-aux/m4/bitcoin_qt.m4 -nt ./configure ]; then
        echo "==> [${name}] Executando autogen.sh..."
        ./autogen.sh
        ran_autogen=1
    fi

    local configure_args=("--prefix=/")
    if [ "${NO_QT}" = "1" ]; then
        configure_args+=("--without-gui")
    fi

    if [ "${ran_autogen}" = "1" ] || [ ! -f ./config.status ] || [ ./configure.ac -nt ./config.status ] || [ ./configure -nt ./config.status ] || [ ! -f ./share/setup.nsi ] || [ ./share/setup.nsi.in -nt ./share/setup.nsi ]; then
        echo "==> [${name}] Executando configure..."
        CONFIG_SITE="${work_dir}/depends/${host}/share/config.site" ./configure "${configure_args[@]}"
    fi

    echo "==> [${name}] Compilando Pudimcoin (-j${JOBS})..."
    make -j"${JOBS}"

    mkdir -p "${target_out}"
    local strip_bin="strip"
    if [ "${name}" = "windows" ]; then
        strip_bin="x86_64-w64-mingw32-strip"
        if [ "${NO_QT}" != "1" ]; then
            echo "==> [windows] Gerando instalador NSIS (make deploy)..."
            make deploy
            cp -f pudimcoin-*-win64-setup.exe "${target_out}/" 2>/dev/null || true
        fi
        for bin in src/pudimcoind.exe src/pudimcoin-cli.exe src/pudimcoin-tx.exe src/pudimcoin-wallet.exe src/qt/pudimcoin-qt.exe; do
            if [ -f "${bin}" ]; then
                "${strip_bin}" "${bin}" || true
                cp -f "${bin}" "${target_out}/"
            fi
        done
    else
        case "${host}" in
            aarch64-linux-gnu) strip_bin="aarch64-linux-gnu-strip" ;;
            arm-linux-gnueabihf) strip_bin="arm-linux-gnueabihf-strip" ;;
        esac
        for bin in src/pudimcoind src/pudimcoin-cli src/pudimcoin-tx src/pudimcoin-wallet src/qt/pudimcoin-qt; do
            if [ -f "${bin}" ]; then
                "${strip_bin}" "${bin}" || true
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
    linux|linux-x64|linux-amd64)
        build_target "linux" "x86_64-pc-linux-gnu"
        ;;
    linux-arm64|arm64|aarch64)
        build_target "linux-arm64" "aarch64-linux-gnu"
        ;;
    linux-armhf|armhf|arm32)
        build_target "linux-armhf" "arm-linux-gnueabihf"
        ;;
    all|both|windows+linux)
        build_target "windows" "x86_64-w64-mingw32"
        build_target "linux" "x86_64-pc-linux-gnu"
        ;;
    all-arch|all-with-arm)
        build_target "windows" "x86_64-w64-mingw32"
        build_target "linux" "x86_64-pc-linux-gnu"
        build_target "linux-arm64" "aarch64-linux-gnu"
        build_target "linux-armhf" "arm-linux-gnueabihf"
        ;;
    *)
        echo "Alvo invalido: ${TARGET}. Use: windows, linux, linux-arm64, linux-armhf, all ou all-arch" >&2
        exit 1
        ;;
esac
