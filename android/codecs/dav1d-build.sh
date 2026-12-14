# Independent recipe matching the shared services/dav1d build options: AV1 decoder (8 / 16 bit, arm64 NEON assembly), static, no tools.
# The direct-mode video decoder (graphics/nvn/gfx/nvn/nvn2_codec.c) reaches the shim services/dav1d/s2a_av1.c through weak symbols;
#   CMake forces the shim object in when libs2a_dav1d.a is a link input (core-link/CodecArchives.cmake). dav1d only builds with meson + ninja;
#   the NDK clang assembles its .S files directly (no nasm).
build_dav1d() (
    set -euo pipefail
    local target work key tool
    key=$(codec_recipe_key dav1d "$dav1d_sha" "$repo_dir/android/codecs/dav1d-build.sh")
    target=$cache_root/codecs/dav1d-$dav1d_ver-$key
    if ! codec_cached "$target"; then
        for tool in meson ninja; do
            command -v "$tool" > /dev/null || { echo "【红】dav1d 构建要 ${tool}（macOS：brew install meson ninja；Linux：apt install meson ninja-build）" >&2; exit 1; }
        done
        work=$(mktemp -d "$cache_root/codecs/dav1d-build.XXXXXX")
        trap 'rm -rf "$work"' EXIT
        codec_unpack "$dav1d_sha" "$work" wrapped "$(codec_source_path "$dav1d_sha" tar.xz)"
        mkdir "$work/result" "$work/result/include" "$work/result/include/dav1d"
        # Cross file: compiler and archiver are the pinned NDK tools build.sh put on PATH; __FILE__ maps out the random work directory.
        cat > "$work/cross.txt" << EOF
[binaries]
c = '$(command -v "$cc")'
ar = '$(command -v llvm-ar)'
strip = '$(command -v llvm-strip)'
[built-in options]
c_args = ['-ffile-prefix-map=$work=dav1d', '-fmacro-prefix-map=$work=dav1d']
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
EOF
        (cd "$work/src" && meson setup "$work/obj" --cross-file "$work/cross.txt" --buildtype=release --default-library=static \
            -Dbitdepths=8,16 -Denable_asm=true -Denable_tools=false -Denable_examples=false -Denable_tests=false -Denable_docs=false -Dlogging=false \
            > "$work/configure.log" 2>&1 && ninja -C "$work/obj" -j"$codec_jobs" > "$work/make.log" 2>&1) || { tail -20 "$work"/*.log >&2; exit 1; }
        cp "$work/obj/src/libdav1d.a" "$work/result/"
        cp "$work/src/include/dav1d/"*.h "$work/result/include/dav1d/"
        cp "$work/src/COPYING" "$work/result/"
        codec_publish "$work/result" "$target"
    fi
    codec_shim s2a_dav1d "$target/libdav1d.a" "$target/include" "$target" "$repo_dir/services/dav1d/s2a_av1.c"
    cp "$target/COPYING" "$licenses/dav1d-COPYING.txt"
)
