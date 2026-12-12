#!/usr/bin/env bash
set -euo pipefail

CONFIG="${1:-All}"
if [[ "$CONFIG" != "Debug" && "$CONFIG" != "Release" && "$CONFIG" != "All" ]]; then
    echo "Usage: $0 [Debug|Release|All]" >&2
    exit 1
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SKIA_ROOT="$REPO_ROOT/third_party/skia"

if [[ ! -f "$SKIA_ROOT/BUILD.gn" ]]; then
    echo "Missing third_party/skia submodule. Run: git submodule update --init third_party/skia" >&2
    exit 1
fi

pushd "$SKIA_ROOT" >/dev/null
trap 'popd >/dev/null' EXIT

if [[ ! -x "$SKIA_ROOT/bin/gn" ]]; then
    echo "Fetching GN binary..."
    python3 bin/fetch-gn
fi

echo "Syncing required Skia external dependencies..."
python3 "$REPO_ROOT/scripts/sync-skia-deps.py" "$SKIA_ROOT" \
    third_party/externals/spirv-cross \
    third_party/externals/spirv-headers \
    third_party/externals/spirv-tools \
    third_party/externals/zlib \
    third_party/externals/libpng \
    third_party/externals/wuffs \
    third_party/externals/expat \
    third_party/externals/partition_alloc

if [[ "$CONFIG" == "All" ]]; then
    CONFIGS=("Debug" "Release")
else
    CONFIGS=("$CONFIG")
fi

for BUILD_CFG in "${CONFIGS[@]}"; do
    OUT_DIR="out/$BUILD_CFG"
    if [[ "$BUILD_CFG" == "Debug" ]]; then
        IS_DEBUG="true"
    else
        IS_DEBUG="false"
    fi

    mkdir -p "$OUT_DIR"
    cat >"$OUT_DIR/args.gn" <<EOF
is_debug=$IS_DEBUG
is_official_build=false
is_component_build=false
cc="clang"
cxx="clang++"
skia_use_gl=true
skia_use_direct3d=false
skia_use_vulkan=false
skia_use_dawn=false
skia_use_angle=false
skia_enable_pdf=false
skia_enable_tools=false
skia_enable_skottie=false
skia_enable_svg=false
skia_use_icu=false
skia_use_harfbuzz=false
skia_use_libjpeg_turbo_decode=false
skia_use_libjpeg_turbo_encode=false
skia_use_libwebp_decode=false
skia_use_libwebp_encode=false
skia_enable_fontmgr_fontconfig=true
skia_use_system_freetype2=true
extra_cflags=["-fPIC"]
EOF

    echo "Generating GN build files in $OUT_DIR..."
    "$SKIA_ROOT/bin/gn" gen "$OUT_DIR"

    echo "Building Skia ($BUILD_CFG)..."
    ninja -C "$OUT_DIR" skia
done
