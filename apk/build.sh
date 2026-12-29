#!/bin/bash
# Starlight Root 版打包：aapt2 + javac + d8 + zipalign + apksigner
# 原生二进制约定：assets/starlight（arm64-v8a ELF，父级放入），
# STORED 打入 APK，主页释放到 /data/local/tmp/starlight_bin 以 su 启动。
# 用法：把原生二进制放到 assets/starlight 后运行 ./build.sh
# 输出：~/workspace/your_files/Starlight-Root版.apk
set -euo pipefail
export LANG=C.UTF-8 LC_ALL=C.UTF-8
PROJ="$(cd "$(dirname "$0")" && pwd)"
TC="$HOME/workspace/android-toolchain"
JAVA="$TC/jdk17/bin"; BT="$TC/sdk/build-tools/35.0.0"
JAR="$TC/sdk/platforms/android-35/android.jar"
export JAVA_HOME="$TC/jdk17"
KEY="$PROJ/debug.keystore"
DEST="$HOME/workspace/your_files/Starlight-Root版.apk"
OUT="$PROJ/build"
BIN="$PROJ/assets/starlight"

if [ ! -s "$BIN" ]; then
  echo "错误：缺少原生二进制 $BIN" >&2
  echo "请先把 arm64-v8a 的 Starlight 原生面板 ELF 放到 assets/starlight 再打包，不要打空包。" >&2
  exit 1
fi
python3 - "$BIN" <<'PY'
import sys
with open(sys.argv[1], "rb") as f:
    head = f.read(20)
if head[:4] != b"\x7fELF":
    sys.exit("错误：assets/starlight 不是 ELF 文件")
machine = int.from_bytes(head[18:20], "little")
if machine != 183:  # EM_AARCH64
    sys.exit(f"错误：assets/starlight 不是 arm64 ELF（e_machine={machine}，应为 183）")
print("assets/starlight: arm64 ELF OK")
PY

mkdir -p "$HOME/workspace/your_files"
if [ ! -f "$KEY" ]; then
  "$JAVA/keytool" -genkeypair -keystore "$KEY" -storepass android -keypass android \
    -alias starlight -keyalg RSA -keysize 2048 -validity 10000 \
    -dname "CN=Starlight, O=Starlight, C=CN"
  echo "已生成 debug keystore: $KEY"
fi

rm -rf "$OUT"; mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/gen"
"$BT/aapt2" compile --dir "$PROJ/res" -o "$OUT/res.zip"
"$BT/aapt2" link -o "$OUT/base.apk" --manifest "$PROJ/AndroidManifest.xml" \
  -I "$JAR" --java "$OUT/gen" \
  --min-sdk-version 26 --target-sdk-version 34 "$OUT/res.zip"
find "$PROJ/src" "$OUT/gen" -name '*.java' > "$OUT/sources.txt"
"$JAVA/javac" -encoding UTF-8 -source 8 -target 8 -classpath "$JAR" \
  -d "$OUT/classes" @"$OUT/sources.txt"
find "$OUT/classes" -name '*.class' > "$OUT/class-list.txt"
"$JAVA/java" -cp "$BT/lib/d8.jar" com.android.tools.r8.D8 --min-api 26 \
  --lib "$JAR" --output "$OUT/dex" @"$OUT/class-list.txt"

python3 - "$OUT/base.apk" "$OUT/dex/classes.dex" "$OUT/unsigned.apk" "$BIN" <<'PY'
import sys, zipfile
base, dex, out, binpath = sys.argv[1:5]
with zipfile.ZipFile(base) as zin, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zout:
    for item in zin.infolist():
        if item.filename == "resources.arsc":
            info = zipfile.ZipInfo(item.filename, date_time=item.date_time)
            info.compress_type = zipfile.ZIP_STORED
            info.external_attr = item.external_attr
            zout.writestr(info, zin.read(item.filename))
        else:
            zout.writestr(item.filename, zin.read(item.filename))
    zout.write(dex, "classes.dex")
    # 原生面板 ELF 放 assets/starlight，STORED 不压缩（openFd 取长度/快速释放）
    info = zipfile.ZipInfo("assets/starlight")
    info.compress_type = zipfile.ZIP_STORED
    info.external_attr = 0o755 << 16
    with open(binpath, "rb") as f:
        zout.writestr(info, f.read())
PY

"$BT/zipalign" -f -p 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"
"$JAVA/java" -jar "$BT/lib/apksigner.jar" sign --ks "$KEY" --ks-pass pass:android \
  --key-pass pass:android --ks-key-alias starlight --out "$DEST" "$OUT/aligned.apk"
"$JAVA/java" -jar "$BT/lib/apksigner.jar" verify --verbose "$DEST"
"$BT/aapt2" dump badging "$DEST" | head -4
ls -lh "$DEST"
