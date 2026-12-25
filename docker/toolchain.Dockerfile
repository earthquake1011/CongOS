# Build tools only. Nothing from this image ends up in CongOS itself.
FROM alpine:3.20
RUN apk add --no-cache clang lld llvm gcc musl-dev make mtools dosfstools tar linux-headers
WORKDIR /src
