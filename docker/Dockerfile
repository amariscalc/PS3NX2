FROM rust:bookworm AS compiler
ARG JOBS=4
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential git ca-certificates pkg-config ninja-build python3-venv \
    python3-mako python3-yaml python3-packaging python3-ply clang libclang-dev \
    flex bison spirv-tools spirv-headers zlib1g-dev libzstd-dev libdrm-dev \
    libexpat1-dev libelf-dev libunwind-dev libxml2-dev liblzma-dev patch \
    && rm -rf /var/lib/apt/lists/*
ENV PATH="/opt/meson/bin:${PATH}"
RUN python3 -m venv --system-site-packages /opt/meson && pip install --no-cache-dir 'meson>=1.7,<2'
RUN cargo install --locked -j "$JOBS" bindgen-cli && cargo install --locked -j "$JOBS" cbindgen
WORKDIR /src
RUN git init . && git remote add origin https://github.com/ouncebrew/uam2.git && \
    git fetch --depth=1 origin 52555241e19093ba013bf54f9392ac90f6be7849 && \
    git checkout --detach FETCH_HEAD && meson setup build && ninja -C build -j "$JOBS" source/uam2
RUN set -eu; mkdir -p /out/lib; cp build/source/uam2 /out/; \
    ldd /out/uam2 > /tmp/libs; \
    awk '$2=="=>" && $3 ~ /^\// {print $3}' /tmp/libs | while read -r lib; do \
      case "${lib##*/}" in libc.so.*|libm.so.*|libdl.so.*|libpthread.so.*|librt.so.*) continue;; esac; \
      cp -L "$lib" /out/lib/; done

FROM ounce-devkit-ps3nx2:latest
COPY --from=compiler /out/ /opt/ps3nx2-uam2/
COPY uam2 /usr/local/bin/uam2
RUN chmod +x /usr/local/bin/uam2 && /usr/local/bin/uam2 -v
