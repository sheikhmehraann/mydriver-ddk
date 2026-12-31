ARG DDK_IMAGE=ghcr.io/feicong/droid-ddk:android16-6.12
FROM ${DDK_IMAGE}

WORKDIR /build
COPY driver/ /build/

RUN make -C "${KDIR}" M=/build modules -j"$(nproc)"
