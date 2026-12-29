#!/usr/bin/env bash
set -euo pipefail
umask 077

project=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
workspace=$(cd -- "$project/../.." && pwd -P)

die() { printf 'build: %s\n' "$*" >&2; exit 1; }
usage() {
    printf '%s\n' 'Usage: bash build.sh [output.apk]' \
        'Defaults to dist/starlight.apk. No device, Gradle or network required.' \
        'Environment overrides: ANDROID_NDK_HOME, ANDROID_TOOLS, JAVA_HOME,' \
        'AAPT2, ANDROID_JAR, APKSIGNER_JAR, STARLIGHT_KEYSTORE.' \
        'For a custom keystore set STARLIGHT_KEY_ALIAS and STARLIGHT_STORE_PASSWORD;' \
        'set STARLIGHT_KEY_PASSWORD if different from the store password.'
}

case ${1:-} in
    -h|--help) usage; exit 0 ;;
    -*) usage >&2; die "unknown argument: $1" ;;
esac
(( $# <= 1 )) || die 'expected at most one output path'
requested=${1:-"$project/dist/starlight.apk"}
[[ $requested == *.apk ]] || die 'output path must have .apk extension'
command -v python3 >/dev/null || die 'Python 3 is required'

ndk=${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-"$workspace/ndk/android-ndk-aide"}}
sdk=${ANDROID_TOOLS:-"$workspace/androidtools"}
java_home=${JAVA_HOME:-"$sdk/jdk-arm"}
java="$java_home/bin/java"
keytool="$java_home/bin/keytool"
signer=${APKSIGNER_JAR:-"$sdk/buildtools/android-14/lib/apksigner.jar"}
case $(uname -sm) in
    'Linux aarch64'|'Linux arm64') host=linux-arm64 ;;
    'Linux x86_64') host=linux-x86_64 ;;
    'Darwin '* ) host=darwin-x86_64 ;;
    *) die 'unsupported NDK host; use Linux arm64/x86_64 or macOS' ;;
esac
toolchain="$ndk/toolchains/llvm/prebuilt/$host/bin"
cc="$toolchain/aarch64-linux-android24-clang"
cxx="$toolchain/aarch64-linux-android24-clang++"
strip="$toolchain/llvm-strip"
for tool in "$cc" "$cxx" "$strip" "$java"; do
    [[ -x $tool ]] || die "missing or non-executable tool: $tool"
done
[[ -f $signer ]] || die "missing apksigner JAR: $signer"

imgui="$project/third_party/imgui"
glue="$ndk/sources/android/native_app_glue"
sources=(
    "$project/native/main.cpp" "$project/native/panel.cpp"
    "$imgui/imgui.cpp" "$imgui/imgui_draw.cpp" "$imgui/imgui_tables.cpp" "$imgui/imgui_widgets.cpp"
    "$imgui/backends/imgui_impl_android.cpp" "$imgui/backends/imgui_impl_opengl3.cpp"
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
for source in "${sources[@]}" "$glue/android_native_app_glue.c"; do
    [[ -f $source ]] || die "missing source file: $source"
done

mkdir -p -- "$(dirname -- "$requested")"
output_dir=$(cd -- "$(dirname -- "$requested")" && pwd -P)
output="$output_dir/$(basename -- "$requested")"
tmp=$(mktemp -d "$output_dir/.starlight-build.XXXXXX")
cleanup() {
    # Remove only the private directory created by mktemp under the resolved output directory.
    if [[ -n $tmp && ${tmp%/*} == "$output_dir" && ${tmp##*/} == .starlight-build.* && ! -L $tmp ]]; then
        rm -rf -- "$tmp"
    fi
}
trap cleanup EXIT

common=(-O2 -DNDEBUG -fPIC -ffunction-sections -fdata-sections -I "$glue")
includes=(-I "$project/native" -I "$imgui" -I "$imgui/backends")
objects=("$tmp/native_app_glue.o")
printf 'Compiling arm64-v8a (API 24)\n'
"$cc" -std=c11 "${common[@]}" -c "$glue/android_native_app_glue.c" -o "${objects[0]}"
for source in "${sources[@]}"; do
    object="$tmp/${source##*/}.o"
    "$cxx" -std=c++17 "${common[@]}" "${includes[@]}" -fvisibility=hidden \
        -DIMGUI_IMPL_OPENGL_ES3 -c "$source" -o "$object"
    objects+=("$object")
done
library="$tmp/libstarlight.so"
"$cxx" -shared -static-libstdc++ \
    -Wl,--gc-sections,--no-undefined,--exclude-libs,ALL,-soname,libstarlight.so \
    "-Wl,--version-script=$project/packaging/starlight.exports" \
    -Wl,-z,max-page-size=16384,-z,common-page-size=16384 \
    "${objects[@]}" -landroid -llog -lEGL -lGLESv3 -ldl -o "$library"
"$strip" --strip-unneeded "$library"

manifest="$project/AndroidManifest.xml"
packaging=(--manifest "$manifest")
aapt2=${AAPT2:-}
if [[ -z $aapt2 ]]; then
    aapt2=$(command -v aapt2 || :)
    if [[ -z $aapt2 && -x $sdk/buildtools/android-14/aapt2 ]] &&
        "$sdk/buildtools/android-14/aapt2" version >/dev/null 2>&1; then
        aapt2="$sdk/buildtools/android-14/aapt2"
    fi
fi
if [[ -n $aapt2 ]]; then
    android_jar=${ANDROID_JAR:-"$sdk/platform/android-34/android.jar"}
    [[ -f $android_jar ]] || die "missing Android platform JAR: $android_jar"
    "$aapt2" link --manifest "$manifest" -I "$android_jar" -o "$tmp/manifest.apk"
    packaging=(--base-apk "$tmp/manifest.apk")
else
    printf 'AAPT2 unavailable; using the local NativeActivity manifest compiler\n'
fi
if [[ -d $project/assets ]]; then
    packaging+=(--assets "$project/assets")
fi
python3 "$project/packaging/pack_apk.py" pack "${packaging[@]}" --library "$library" \
    --output "$tmp/unsigned.apk"

if [[ -n ${STARLIGHT_KEYSTORE:-} ]]; then
    keystore=$STARLIGHT_KEYSTORE
    alias=${STARLIGHT_KEY_ALIAS:?set STARLIGHT_KEY_ALIAS for a custom keystore}
    : "${STARLIGHT_STORE_PASSWORD:?set STARLIGHT_STORE_PASSWORD for a custom keystore}"
else
    # This public password protects a development-only key, not a release identity.
    keystore="$project/.build/starlight-debug.p12"
    alias=starlight-debug
    export STARLIGHT_STORE_PASSWORD=android
    if [[ ! -f $keystore ]]; then
        [[ -x $keytool ]] || die "missing keytool: $keytool"
        mkdir -p -- "$project/.build"
        gen=$(mktemp -d "$project/.build/.starlight-key.XXXXXX")
        if ! "$keytool" -genkeypair -noprompt -storetype PKCS12 -keystore "$gen/key.p12" \
            -storepass:env STARLIGHT_STORE_PASSWORD -alias "$alias" -keyalg RSA -keysize 2048 \
            -validity 10000 -dname 'CN=Starlight Local Debug'; then
            rmdir -- "$gen" || :
            die 'could not generate a development keystore'
        fi
        # The hard link is exclusive so simultaneous builds never overwrite this key.
        ln -- "$gen/key.p12" "$keystore" 2>/dev/null || [[ -f $keystore ]] || die 'could not save keystore'
        rm -- "$gen/key.p12"
        rmdir -- "$gen"
    fi
    STARLIGHT_KEY_PASSWORD=$STARLIGHT_STORE_PASSWORD
fi
[[ -f $keystore ]] || die "missing keystore: $keystore"
export STARLIGHT_STORE_PASSWORD
export STARLIGHT_KEY_PASSWORD=${STARLIGHT_KEY_PASSWORD:-$STARLIGHT_STORE_PASSWORD}

"$java" -jar "$signer" sign --min-sdk-version 24 --ks "$keystore" --ks-key-alias "$alias" \
    --ks-pass env:STARLIGHT_STORE_PASSWORD --key-pass env:STARLIGHT_KEY_PASSWORD \
    --v1-signing-enabled false --v2-signing-enabled true --v3-signing-enabled true \
    --v4-signing-enabled false --out "$tmp/signed.apk" "$tmp/unsigned.apk"
"$java" -jar "$signer" verify --verbose "$tmp/signed.apk"
python3 "$project/packaging/pack_apk.py" check "$tmp/signed.apk"
mv -fT -- "$tmp/signed.apk" "$output"
printf 'Signed APK: %s\n' "$output"
