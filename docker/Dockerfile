# CongOS in a container. A container always shares the host's kernel, so CongOS (which is its own kernel) runs in a small VM inside it.
FROM alpine:3.20 AS build
RUN apk add --no-cache clang lld llvm make tar flock
WORKDIR /src
COPY . .
RUN make -j"$(nproc)"

FROM alpine:3.20
RUN apk add --no-cache qemu-system-x86_64 ovmf novnc busybox-extras
COPY --from=build /src/build/congos.efi /congos/EFI/BOOT/BOOTX64.EFI
COPY --from=build /src/build/root/bin/mkcongfs /src/build/root/bin/webrelay /usr/local/bin/
COPY docker/start.sh docker/index.html /
VOLUME /data
EXPOSE 6080 5700
ENTRYPOINT ["/start.sh"]
