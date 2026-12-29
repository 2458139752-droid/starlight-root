#!/usr/bin/env bash
# Build the standalone root executable (no APK, no Gradle).
set -euo pipefail
project=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
workspace=$(cd -- "$project/../.." && pwd -P)
ndk=${ANDROID_NDK_HOME:-"$workspace/ndk/android-ndk-aide"}
if [[ ! -d $ndk && -d "$workspace/android-toolchain/android-ndk-r26d" ]]; then
    ndk="$workspace/android-toolchain/android-ndk-r26d"
fi
case $(uname -sm) in
    'Linux aarch64'|'Linux arm64') host=linux-arm64 ;;
    'Linux x86_64') host=linux-x86_64 ;;
    *) echo "unsupported host: $(uname -sm)" >&2; exit 1 ;;
esac
toolchain="$ndk/toolchains/llvm/prebuilt/$host/bin"
cxx="$toolchain/aarch64-linux-android24-clang++"
strip="$toolchain/llvm-strip"
for tool in "$cxx" "$strip"; do
    [[ -x $tool ]] || { echo "missing tool: $tool" >&2; exit 1; }
done
out=${1:-"$project/dist/starlight"}
mkdir -p -- "$(dirname -- "$out")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

assets="$project/assets"
for f in panel.rgba flowfield.rgba SansSC.ttf; do
    [[ -s "$assets/$f" ]] || { echo "missing asset: $assets/$f" >&2; exit 1; }
done
cat > "$tmp/assets.S" <<EOF
.section .rodata
.p2align 4
.global assets_panel_start
assets_panel_start:
.incbin "$assets/panel.rgba"
.global assets_panel_end
assets_panel_end:
.global assets_flow_start
assets_flow_start:
.incbin "$assets/flowfield.rgba"
.global assets_flow_end
assets_flow_end:
.global assets_font_start
assets_font_start:
.incbin "$assets/SansSC.ttf"
.global assets_font_end
assets_font_end:
.global assets_cjk_start
assets_cjk_start:
.incbin "$assets/SansSC.ttf"
.global assets_cjk_end
assets_cjk_end:
.section .note.GNU-stack,"",@progbits
EOF

imgui="$project/third_party/imgui"
sources=(
    "$project/native/root_main.cpp"
    "$project/native/touch_input.cpp"
    "$project/native/panel.cpp"
    "$project/native/recorder.cpp"
    "$imgui/imgui.cpp" "$imgui/imgui_draw.cpp" "$imgui/imgui_tables.cpp" "$imgui/imgui_widgets.cpp"
    "$imgui/backends/imgui_impl_opengl3.cpp"
    "$project/native/Android_draw/GlassBackend.cpp"
    "$project/native/Android_draw/glasmio_glass.cpp"
    "$project/native/ytbl/BezierPath.cpp" "$project/native/ytbl/ColorAdapter.cpp"
    "$project/native/ytbl/Context.cpp" "$project/native/ytbl/Dialog.cpp"
    "$project/native/ytbl/GlassPanel.cpp" "$project/native/ytbl/Icons.cpp"
    "$project/native/ytbl/PillButton.cpp" "$project/native/ytbl/PopupMenu.cpp"
    "$project/native/ytbl/Runtime.cpp" "$project/native/ytbl/Shaders.cpp"
    "$project/native/ytbl/Slider.cpp" "$project/native/ytbl/SpineSolver.cpp"
    "$project/native/ytbl/SpringSim.cpp" "$project/native/ytbl/TabBar.cpp"
    "$project/native/ytbl/Toggle.cpp"
)
objects=("$tmp/assets.o")
"$cxx" -c "$tmp/assets.S" -o "$tmp/assets.o"
for src in "${sources[@]}"; do
    obj="$tmp/$(basename "$src").o"
    "$cxx" -O2 -DNDEBUG -std=c++17 -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections \
        -DIMGUI_IMPL_OPENGL_ES3 \
        -I "$project/native" -I "$imgui" -I "$imgui/backends" \
        -c "$src" -o "$obj"
    objects+=("$obj")
done
# Pengpai libhwui symbol fix: link the libcrypto stub (restore it if /tmp was cleared).
crypto_stub=/tmp/libcrypto-stub.so
if [[ ! -s $crypto_stub ]]; then
    cp -- "$workspace/audit/LiquidIsland/jni/prebuilt/arm64-v8a/libcrypto.so" "$crypto_stub"
fi
"$cxx" -O2 -pie -static-libstdc++ -Wl,--gc-sections -Wl,-z,max-page-size=16384 \
    -Wl,-soname,starlight "$crypto_stub" \
    "${objects[@]}" -landroid -llog -lEGL -lGLESv3 -lmediandk -ldl -lm -o "$tmp/starlight"
"$strip" --strip-unneeded "$tmp/starlight"
mv -fT -- "$tmp/starlight" "$out"
chmod 755 "$out"
echo "Built standalone: $out"
