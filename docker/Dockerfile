FROM ubuntu:18.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    libtool \
    autotools-dev \
    automake \
    pkg-config \
    bsdmainutils \
    python3 \
    curl \
    ca-certificates \
    git \
    rsync \
    patch \
    cmake \
    bison \
    binutils-gold \
    g++-mingw-w64-x86-64 \
    g++-aarch64-linux-gnu \
    binutils-aarch64-linux-gnu \
    g++-arm-linux-gnueabihf \
    binutils-arm-linux-gnueabihf \
    nsis \
    zip \
    unzip \
    && rm -rf /var/lib/apt/lists/*

RUN update-alternatives --set x86_64-w64-mingw32-gcc /usr/bin/x86_64-w64-mingw32-gcc-posix \
    && update-alternatives --set x86_64-w64-mingw32-g++ /usr/bin/x86_64-w64-mingw32-g++-posix

COPY build-entrypoint.sh /usr/local/bin/build-pudimcoin
RUN sed -i 's/\r$//' /usr/local/bin/build-pudimcoin && chmod +x /usr/local/bin/build-pudimcoin

ENTRYPOINT ["/usr/local/bin/build-pudimcoin"]
