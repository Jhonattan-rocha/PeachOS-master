# syntax=docker/dockerfile:1
# =============================================================================
# PeachOS — ambiente de desenvolvimento reprodutível
# -----------------------------------------------------------------------------
# Toda a toolchain do projeto vive aqui dentro; nada é instalado no host.
#
#   Estágio 1 (toolchain): compila o cross-compiler i686-elf (binutils + gcc)
#                          a partir do código-fonte oficial do GNU, com os
#                          tarballs verificados por SHA-256.
#   Estágio 2 (dev):       imagem final enxuta com a toolchain + nasm, qemu,
#                          mtools, dosfstools, gdb e gcc multilib (testes).
#
# Uso normal: ./peach image   (veja o script `peach` na raiz do repositório)
# =============================================================================

ARG DEBIAN_VERSION=bookworm-slim

# -----------------------------------------------------------------------------
# Estágio 1 — cross-compiler i686-elf
# -----------------------------------------------------------------------------
FROM debian:${DEBIAN_VERSION} AS toolchain

ARG BINUTILS_VERSION=2.43
ARG BINUTILS_SHA256=b53606f443ac8f01d1d5fc9c39497f2af322d99e14cea5c0b4b124d630379365
ARG GCC_VERSION=14.2.0
ARG GCC_SHA256=a7b39bc69cbf9e25826c5a60ab26477001f7c08d85cec04bc0e29cabed6f3cc9
ARG TARGET=i686-elf
ARG PREFIX=/opt/cross

ENV PATH=${PREFIX}/bin:${PATH}

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        build-essential bison flex texinfo \
        libgmp-dev libmpc-dev libmpfr-dev \
        curl ca-certificates xz-utils \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /src

RUN curl -fsSLO "https://ftp.gnu.org/gnu/binutils/binutils-${BINUTILS_VERSION}.tar.xz" \
 && echo "${BINUTILS_SHA256}  binutils-${BINUTILS_VERSION}.tar.xz" | sha256sum -c - \
 && curl -fsSLO "https://ftp.gnu.org/gnu/gcc/gcc-${GCC_VERSION}/gcc-${GCC_VERSION}.tar.xz" \
 && echo "${GCC_SHA256}  gcc-${GCC_VERSION}.tar.xz" | sha256sum -c - \
 && tar xf "binutils-${BINUTILS_VERSION}.tar.xz" \
 && tar xf "gcc-${GCC_VERSION}.tar.xz" \
 && rm -f ./*.tar.xz

RUN mkdir build-binutils && cd build-binutils \
 && ../binutils-${BINUTILS_VERSION}/configure \
        --target=${TARGET} --prefix=${PREFIX} \
        --with-sysroot --disable-nls --disable-werror \
 && make -j"$(nproc)" \
 && make install-strip

RUN mkdir build-gcc && cd build-gcc \
 && ../gcc-${GCC_VERSION}/configure \
        --target=${TARGET} --prefix=${PREFIX} \
        --disable-nls --enable-languages=c --without-headers \
 && make -j"$(nproc)" all-gcc all-target-libgcc \
 && make install-strip-gcc install-strip-target-libgcc

# -----------------------------------------------------------------------------
# Estágio 2 — ambiente de desenvolvimento
# -----------------------------------------------------------------------------
FROM debian:${DEBIAN_VERSION} AS dev

# gcc-multilib: os testes unitários compilam código do kernel no host em
#               32 bits (-m32), igual ao alvo, com AddressSanitizer/UBSan.
# mtools/dosfstools: montam a imagem FAT16 sem `sudo mount`.
# qemu-system-x86: executa o sistema (headless nos testes, curses no uso).
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        make nasm \
        gcc gcc-multilib libc6-dev \
        qemu-system-x86 \
        mtools dosfstools \
        gdb python3 \
        ca-certificates \
 && rm -rf /var/lib/apt/lists/*

COPY --from=toolchain /opt/cross /opt/cross
ENV PATH=/opt/cross/bin:${PATH} \
    MTOOLS_SKIP_CHECK=1

WORKDIR /work
CMD ["bash"]
