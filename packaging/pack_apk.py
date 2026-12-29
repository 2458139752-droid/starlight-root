#!/usr/bin/env python3
"""Package this app without Gradle; compile its fixed manifest subset if AAPT2 is absent."""

import argparse
import stat
import struct
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile, ZipInfo


ANDROID = "http://schemas.android.com/apk/res/android"
NONE = 0xFFFFFFFF
PAGE = 16384
LIB = "lib/arm64-v8a/libstarlight.so"
STRING, REFERENCE, INT_DEC, INT_HEX, BOOL = 3, 1, 0x10, 0x11, 0x12
# Public Android 34 android.R.attr IDs and the required Res_value types.
ATTRS = {
    "theme": (16842752, REFERENCE), "label": (16842753, STRING),
    "name": (16842755, STRING), "hasCode": (16842764, BOOL),
    "exported": (16842768, BOOL), "screenOrientation": (16842782, INT_DEC),
    "configChanges": (16842783, INT_HEX), "value": (16842788, STRING),
    "minSdkVersion": (16843276, INT_DEC), "versionCode": (16843291, INT_DEC),
    "versionName": (16843292, STRING), "targetSdkVersion": (16843376, INT_DEC),
    "allowBackup": (16843392, BOOL), "glEsVersion": (16843393, INT_HEX),
    "required": (16843406, BOOL), "extractNativeLibs": (16844010, BOOL),
}
TAGS = frozenset(("manifest", "uses-sdk", "uses-feature", "application", "activity",
                  "meta-data", "intent-filter", "action", "category"))
CONFIG_FLAGS = {"keyboardHidden": 0x20, "orientation": 0x80, "screenLayout": 0x100,
                "screenSize": 0x400}


def length8(n):
    if n > 0x7FFF:
        raise ValueError("manifest string too long")
    return bytes((n,)) if n < 128 else bytes((0x80 | (n >> 8), n & 0xFF))


def chunk(kind, header_tail, body):
    header_size = 8 + len(header_tail)
    return struct.pack("<HHI", kind, header_size, header_size + len(body)) + header_tail + body


def split_name(key):
    if key.startswith("{"):
        ns, name = key[1:].split("}", 1)
        return ns, name
    return "", key


def compile_manifest(path):
    root = ET.parse(path).getroot()
    if root.tag != "manifest" or not root.get("package"):
        raise ValueError("expected a manifest with a package name")
    used_attrs = set()
    for elem in root.iter():
        if elem.tag not in TAGS or (elem.text or "").strip() or (elem.tail or "").strip():
            raise ValueError(f"unsupported manifest element or text: {elem.tag}")
        for key in elem.attrib:
            ns, name = split_name(key)
            if ns == ANDROID and name in ATTRS:
                used_attrs.add(name)
            elif not (not ns and name == "package" and elem is root):
                raise ValueError(f"unsupported manifest attribute: {elem.tag}.{key}")

    # Resource map slots correspond directly to the first string pool indices.
    strings = sorted(used_attrs, key=lambda name: ATTRS[name][0])
    attr_indices = dict(zip(strings, range(len(strings))))
    ids = [ATTRS[name][0] for name in strings]
    text_indices = {}

    def put(s):
        if s not in text_indices:
            text_indices[s] = len(strings)
            strings.append(s)
        return text_indices[s]

    def typed(name, text):
        kind = ATTRS[name][1]
        if kind == STRING:
            if text.startswith(("@", "?")):
                raise ValueError(f"unsupported resource reference for {name}: {text}")
            return STRING, put(text), put(text)
        if kind == BOOL and text in ("true", "false"):
            data = NONE if text == "true" else 0
        elif name == "theme" and text == "@android:style/Theme.Material.NoActionBar.Fullscreen":
            data = 16974383  # android.R.style.Theme_Material_NoActionBar_Fullscreen
        elif name == "screenOrientation" and text == "landscape":
            data = 0
        elif name == "configChanges":
            data = 0
            for flag in text.split("|"):
                if flag not in CONFIG_FLAGS:
                    raise ValueError(f"unsupported configChanges flag: {flag}")
                data |= CONFIG_FLAGS[flag]
        elif name in ("minSdkVersion", "versionCode", "targetSdkVersion", "glEsVersion"):
            data = int(text, 16 if kind == INT_HEX else 10)
            if not 0 <= data <= NONE:
                raise ValueError(f"integer out of range: {name}={text}")
        else:
            raise ValueError(f"unsupported typed manifest value: {name}={text}")
        return kind, data, NONE

    ns_id = put(ANDROID)
    nodes = []
    line = struct.pack("<II", 1, NONE)
    namespace = struct.pack("<II", put("android"), ns_id)
    nodes.append(chunk(0x0100, line, namespace))

    def emit(elem):
        name_id = put(elem.tag)
        attrs = []
        for key, value in elem.attrib.items():
            ns, name = split_name(key)
            if ns == ANDROID:
                key_id = attr_indices[name]
                kind, data, raw = typed(name, value)
                attrs.append((ATTRS[name][0], ns_id, key_id, raw, kind, data))
            else:
                attrs.append((0, NONE, put(name), put(value), STRING, put(value)))
        ext = struct.pack("<II6H", NONE, name_id, 20, 20, len(attrs), 0, 0, 0)
        values = b"".join(struct.pack("<IIIHBBI", ns, key, raw, 8, 0, kind, data)
                          for _, ns, key, raw, kind, data in sorted(attrs))
        nodes.append(chunk(0x0102, line, ext + values))
        for child in elem:
            emit(child)
        nodes.append(chunk(0x0103, line, struct.pack("<II", NONE, name_id)))

    emit(root)
    nodes.append(chunk(0x0101, line, namespace))
    offsets, text = [], bytearray()
    for string in strings:
        utf8 = string.encode("utf-8")
        offsets.append(len(text))
        text += length8(len(string.encode("utf-16le")) // 2) + length8(len(utf8)) + utf8 + b"\0"
    text += b"\0" * (-len(text) % 4)
    index = struct.pack(f"<{len(offsets)}I", *offsets)
    pool = chunk(0x0001, struct.pack("<5I", len(offsets), 0, 0x100, 28 + len(index), 0),
                 index + text)
    resource_map = chunk(0x0180, b"", struct.pack(f"<{len(ids)}I", *ids))
    return chunk(0x0003, b"", pool + resource_map + b"".join(nodes))


def info(name, compression):
    entry = ZipInfo(name)
    entry.compress_type = compression
    entry.external_attr = (stat.S_IFREG | 0o644) << 16
    return entry


def pack(args):
    native = args.library.read_bytes()
    if (len(native) < 64 or native[:6] != b"\x7fELF\x02\x01"
            or struct.unpack_from("<HH", native, 16) != (3, 183)):
        raise ValueError("libstarlight.so is not a little-endian ARM64 ELF shared library")
    with ZipFile(args.output, "x", allowZip64=False) as output:
        if args.base_apk:
            with ZipFile(args.base_apk) as base:
                names = base.namelist()
                if "AndroidManifest.xml" not in names or set(names) - {"AndroidManifest.xml", "resources.arsc"}:
                    raise ValueError("unexpected entries in the AAPT2 manifest-only APK")
                for name in names:
                    entry = info(name, base.getinfo(name).compress_type)
                    if entry.compress_type == ZIP_STORED:
                        align(output, entry, 4)
                    output.writestr(entry, base.read(name))
        else:
            output.writestr(info("AndroidManifest.xml", ZIP_DEFLATED), compile_manifest(args.manifest))

        if args.assets:
            if not args.assets.is_dir():
                raise ValueError(f"assets path is not a directory: {args.assets}")
            for asset in sorted(args.assets.rglob("*")):
                if asset.is_symlink():
                    raise ValueError(f"symlink not permitted in assets: {asset}")
                if asset.is_file():
                    name = "assets/" + asset.relative_to(args.assets).as_posix()
                    output.writestr(info(name, ZIP_DEFLATED), asset.read_bytes())

        entry = info(LIB, ZIP_STORED)
        align(output, entry, PAGE)
        output.writestr(entry, native)


def align(output, entry, alignment):
    position = output.fp.tell() + 30 + len(entry.filename.encode("utf-8"))
    if position % alignment:
        # A valid Android alignment extra field: tag 0xd935, length, alignment, padding.
        pad = (-(position + 6)) % alignment
        entry.extra = struct.pack("<HHH", 0xD935, pad + 2, alignment) + b"\0" * pad


def check(path):
    with ZipFile(path) as apk, path.open("rb") as raw:
        names = apk.namelist()
        if (len(names) != len(set(names)) or "AndroidManifest.xml" not in names
                or any(n.endswith(".dex") for n in names)
                or [n for n in names if n.startswith("lib/")] != [LIB]):
            raise ValueError("unexpected APK manifest, DEX or ABI entries")
        if apk.read("AndroidManifest.xml")[:4] != b"\x03\x00\x08\x00":
            raise ValueError("not an Android binary XML manifest")
        for entry in apk.infolist():
            if entry.compress_type != ZIP_STORED:
                if entry.filename == LIB:
                    raise ValueError("native library must be uncompressed")
                continue
            raw.seek(entry.header_offset + 26)
            name_len, extra_len = struct.unpack("<HH", raw.read(4))
            data_offset = entry.header_offset + 30 + name_len + extra_len
            alignment = PAGE if entry.filename == LIB else 4
            if data_offset % alignment:
                raise ValueError(f"{entry.filename} data offset {data_offset} is not aligned to {alignment}")
            if entry.filename == LIB:
                print(f"APK layout OK: no DEX, arm64-v8a uncompressed at offset {data_offset}")
        if apk.testzip() is not None:
            raise ValueError("ZIP entry CRC check failed")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest="command", required=True)
    build = commands.add_parser("pack")
    manifest = build.add_mutually_exclusive_group(required=True)
    manifest.add_argument("--manifest", type=Path)
    manifest.add_argument("--base-apk", type=Path)
    build.add_argument("--library", type=Path, required=True)
    build.add_argument("--output", type=Path, required=True)
    build.add_argument("--assets", type=Path)
    commands.add_parser("check").add_argument("apk", type=Path)
    args = cli.parse_args()
    try:
        if args.command == "pack":
            pack(args)
        else:
            check(args.apk)
    except (OSError, ValueError, ET.ParseError) as error:
        print(f"pack_apk: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
