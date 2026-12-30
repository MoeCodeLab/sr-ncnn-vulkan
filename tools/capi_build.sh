# Sourced by build_capi_*.sh. Each profile owns its own CMake cache.
case "$(printf '%s' "${SR_CODEC_PROFILE:-BOTH}" | tr '[:lower:]' '[:upper:]')" in
    BOTH)            SR_PROFILES=(standard full) ;;
    STANDARD|MOBILE) SR_PROFILES=(standard) ;;
    FULL)            SR_PROFILES=(full) ;;
    *) echo "Invalid SR_CODEC_PROFILE. Use BOTH, STANDARD or FULL." >&2; exit 1 ;;
esac

# Keep an explicitly selected single profile's original install location.
sr_output_dir() {
    if [ "${#SR_PROFILES[@]}" -gt 1 ]; then
        printf '%s/%s\n' "$1" "$2"
    else
        printf '%s\n' "$1"
    fi
}

# A static sr_capi archive contains the ABI wrapper alone. Include the engine,
# Vulkan shader compiler and the codecs built in this profile's own tree.
sr_merge_apple_archive() {
    local dir="$1"
    shift
    local archives=("$dir/libsr_vulkan_c.a" "$dir/libsr_core.a" "$dir/ncnn/src/libncnn.a")
    local archive
    for archive in "$dir/ncnn/glslang/glslang/libglslang.a" "$dir/ncnn/glslang/SPIRV/libSPIRV.a" \
                   "$dir"/deps-install/lib/*.a; do
        # libwebp.a already contains the decoder objects. Merging both
        # duplicates the symbols in apps that force-load the static SDK.
        if [[ "$archive" = */libwebpdecoder.a && -f "$dir/deps-install/lib/libwebp.a" ]]; then
            continue
        fi
        if [ -f "$archive" ] && [ ! -L "$archive" ]; then
            archives+=("$archive")
        fi
    done
    libtool -static -o "$dir/libsr_vulkan_c_merged.a" "${archives[@]}" "$@"
}
