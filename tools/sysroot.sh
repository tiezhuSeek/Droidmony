#!/bin/sh
# sysroot.sh: puts the headers for HarmonyOS' side into build/sysroot, out of Alpine Linux' packages for aarch64: musl, the kernel, libstdc++, clang's own, Vulkan, and zlib and zstd, of which Mesa wants the declarations only. Needs Docker. Once is enough.
set -e; cd "$(dirname "$0")/.."; . tools/env.sh; [ ! -e "$SYSROOT/include" ] || { echo "$SYSROOT is there already"; exit 0; }; mkdir -p "$SYSROOT"
docker run --rm -v "$(cd "$SYSROOT" && pwd):/out" alpine:3.25 sh -c '
  apk add --no-cache clang vulkan-headers > /dev/null; mkdir -p /r/etc/apk; cp /etc/apk/repositories /r/etc/apk/; cp -r /etc/apk/keys /r/etc/apk/
  apk add --root /r --initdb --arch aarch64 --no-scripts --no-cache --allow-untrusted musl-dev linux-headers libstdc++-dev zlib-dev zstd-dev musl > /dev/null
  mkdir -p /out/lib /out/vulkan; cp -r /r/usr/include /out/include; cp -r "$(clang -print-resource-dir)/include" /out/cl; cp /r/lib/ld-musl-aarch64.so.1 /out/lib/libc.so; cp -r /usr/include/vulkan /usr/include/vk_video /out/vulkan/; [ ! -d /usr/share/vulkan/registry ] || cp -r /usr/share/vulkan/registry /out/vulkan/; chown -R '"$(id -u):$(id -g)"' /out'
# clang's own headers have to be those of the clang that compiles; Apple's takes Alpine's
[ "$(uname)" = Darwin ] || { rm -rf "$SYSROOT/cl"; cp -r "$(clang -print-resource-dir)/include" "$SYSROOT/cl"; }
ls "$SYSROOT"
