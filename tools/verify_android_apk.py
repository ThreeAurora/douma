#!/usr/bin/env python3
"""Verify structural, alignment, signing, and payload invariants of Douma Android APKs.

Supports two modes:
- module: standalone Xposed/LSPosed/NPatch module APK (Douma-android-arm64.apk)
- integrated: NPatch-embedded Doubao IME + Douma integrated APK
"""
from __future__ import annotations

import argparse
import io
import json
import os
import re
import shutil
import subprocess
from pathlib import Path
import struct
import sys
import zipfile


APK_SIG_BLOCK_MAGIC = b"APK Sig Block 42"
EOCD_MAGIC = b"PK\x05\x06"
LOCAL_HEADER_MAGIC = 0x04034B50
AXML_MAGIC = b"\x03\x00\x08\x00"
DEX_MAGIC = b"dex\n"
ELF_MAGIC = b"\x7fELF"
ELF_CLASS_64 = 2
ELF_DATA_LSB = 1
EM_AARCH64 = 183
PT_LOAD = 1
EXPECTED_XPOSED_ENTRY = "com.douma.android.DoumaXposedEntry"
EMBEDDED_MODULE_PATH = "assets/npatch/modules/com.douma.android.apk"
NPATCH_CONFIG_PATH = "assets/npatch/config.json"
NPATCH_LOADER_BIN = "assets/npatch/loader.bin"


class VerificationError(Exception):
    pass


def require(cond: bool, message: str) -> None:
    if not cond:
        raise VerificationError(message)


def get_entry_data_offset(raw_fh, info: zipfile.ZipInfo) -> int:
    raw_fh.seek(info.header_offset)
    hdr = raw_fh.read(30)
    require(len(hdr) == 30, f"truncated local header for {info.filename}")
    sig, _, _, _, _, _, _, _, _, fn_len, ex_len = struct.unpack("<IHHHHHIIIHH", hdr)
    require(sig == LOCAL_HEADER_MAGIC, f"invalid local header magic for {info.filename}")
    return info.header_offset + 30 + fn_len + ex_len


def has_apk_signing_block(raw_fh, file_size: int) -> bool:
    """Check outer framing only. This says nothing about signature validity."""
    tail_len = min(file_size, 65536 + 22)
    raw_fh.seek(file_size - tail_len)
    tail = raw_fh.read(tail_len)
    eocd_idx = tail.rfind(EOCD_MAGIC)
    if eocd_idx == -1 or eocd_idx + 22 > len(tail):
        return False
    cd_offset, = struct.unpack_from("<I", tail, eocd_idx + 16)
    if cd_offset < 32 or cd_offset > file_size:
        return False

    raw_fh.seek(cd_offset - 24)
    footer = raw_fh.read(24)
    if len(footer) != 24 or footer[8:24] != APK_SIG_BLOCK_MAGIC:
        return False
    block_size_footer, = struct.unpack_from("<Q", footer, 0)
    block_start = cd_offset - block_size_footer - 8
    if block_start < 0:
        return False
    raw_fh.seek(block_start)
    head = raw_fh.read(8)
    if len(head) != 8:
        return False
    block_size_header, = struct.unpack("<Q", head)
    return block_size_header == block_size_footer


def find_apksigner() -> str:
    for env in ("ANDROID_SDK_ROOT", "ANDROID_HOME"):
        if not os.environ.get(env):
            continue
        root = Path(os.environ[env]) / "build-tools"
        candidates = [p for p in root.glob("*/apksigner") if p.is_file() and os.access(p, os.X_OK)]
        if candidates:
            return str(max(candidates, key=lambda p: tuple(map(int, re.findall(r"\d+", p.parent.name)))))
    signer = shutil.which("apksigner")
    if not signer:
        raise VerificationError("apksigner not found in Android SDK or PATH")
    return signer


def verify_signature(apk: Path) -> None:
    """Require successful Android verification and a verified v2 or v3 signature."""
    try:
        result = subprocess.run(
            [find_apksigner(), "verify", "--verbose", str(apk.resolve())],
            capture_output=True, text=True, errors="replace", timeout=120,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise VerificationError(f"apksigner failed: {exc}") from exc
    require(result.returncode == 0, f"apksigner rejected {apk.name}: {result.stderr[:500]}")
    require(bool(re.search(r"^Verified using v(?:2|3(?:\.1)?) scheme[^\n]*: true\s*$",
                           result.stdout, re.MULTILINE)), "No verified v2/v3 APK signature")


def verify_elf_arm64(so_bytes: bytes, *, min_page_align: int) -> list[int]:
    require(len(so_bytes) >= 64 and so_bytes[:4] == ELF_MAGIC, "libdouma_android.so is not a valid ELF file")
    require(so_bytes[4] == ELF_CLASS_64 and so_bytes[5] == ELF_DATA_LSB,
            "libdouma_android.so must be 64-bit little-endian ELF")
    e_machine, = struct.unpack_from("<H", so_bytes, 18)
    require(e_machine == EM_AARCH64, f"expected AArch64 ELF (183), got e_machine={e_machine}")
    e_phoff, = struct.unpack_from("<Q", so_bytes, 32)
    e_phentsize, e_phnum = struct.unpack_from("<HH", so_bytes, 54)
    require(e_phentsize >= 56 and e_phnum > 0, "invalid ELF program header table")

    aligns: list[int] = []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        require(off + 56 <= len(so_bytes), "truncated ELF program header")
        p_type, = struct.unpack_from("<I", so_bytes, off)
        if p_type == PT_LOAD:
            p_align, = struct.unpack_from("<Q", so_bytes, off + 48)
            aligns.append(p_align)
            require(
                p_align >= min_page_align,
                f"ELF PT_LOAD segment alignment 0x{p_align:x} < required 0x{min_page_align:x}",
            )
    require(bool(aligns), "libdouma_android.so has no PT_LOAD segments")
    return aligns


def verify_module_stream(
    raw_fh,
    file_size: int,
    *,
    require_data: bool = False,
    require_16k: bool = False,
    require_signed: bool = False,
    label: str = "module APK",
) -> dict[str, object]:
    raw_fh.seek(0)
    with zipfile.ZipFile(raw_fh, "r") as zf:
        names = set(zf.namelist())

        require("AndroidManifest.xml" in names, f"{label}: missing AndroidManifest.xml")
        manifest_bytes = zf.read("AndroidManifest.xml")
        require(manifest_bytes.startswith(AXML_MAGIC), f"{label}: AndroidManifest.xml is not compiled binary AXML")

        require("resources.arsc" in names, f"{label}: missing resources.arsc")
        arsc_info = zf.getinfo("resources.arsc")
        require(
            arsc_info.compress_type == zipfile.ZIP_STORED,
            f"{label}: resources.arsc must be STORED (uncompressed) for Android 11+ (targetSdk >= 30)",
        )
        arsc_offset = get_entry_data_offset(raw_fh, arsc_info)
        require(
            arsc_offset % 4 == 0,
            f"{label}: resources.arsc data offset {arsc_offset} is not 4-byte aligned",
        )

        require("classes.dex" in names, f"{label}: missing classes.dex")
        dex_bytes = zf.read("classes.dex")
        require(dex_bytes.startswith(DEX_MAGIC), f"{label}: invalid classes.dex header")
        require(
            b"Lde/robv/android/xposed/XposedBridge;" not in dex_bytes
            or b"Lcom/douma/android/DoumaXposedEntry;" in dex_bytes,
            f"{label}: unexpected classes.dex contents",
        )
        require(
            b"Lcom/douma/android/DoumaXposedEntry;" in dex_bytes,
            f"{label}: classes.dex missing DoumaXposedEntry",
        )
        require(
            b"Lcom/douma/android/DoumaCore;" in dex_bytes,
            f"{label}: classes.dex missing DoumaCore",
        )

        require("assets/xposed_init" in names, f"{label}: missing assets/xposed_init")
        xposed_init = zf.read("assets/xposed_init").decode("utf-8").strip()
        require(
            xposed_init == EXPECTED_XPOSED_ENTRY,
            f"{label}: assets/xposed_init={xposed_init!r}, expected {EXPECTED_XPOSED_ENTRY!r}",
        )

        so_entry = "lib/arm64-v8a/libdouma_android.so"
        require(so_entry in names, f"{label}: missing {so_entry}")
        so_info = zf.getinfo(so_entry)
        require(
            so_info.compress_type == zipfile.ZIP_STORED,
            f"{label}: {so_entry} must be STORED (uncompressed) for direct mmap loading",
        )
        so_offset = get_entry_data_offset(raw_fh, so_info)
        zip_align = 16384 if require_16k else 4096
        require(
            so_offset % zip_align == 0,
            f"{label}: {so_entry} data offset {so_offset} is not {zip_align}-byte aligned",
        )
        so_bytes = zf.read(so_entry)
        elf_aligns = verify_elf_arm64(so_bytes, min_page_align=zip_align)

        has_table = "assets/douma/code_table.txt" in names and zf.getinfo("assets/douma/code_table.txt").file_size > 0
        has_aux = "assets/douma/aux1.tsv" in names and zf.getinfo("assets/douma/aux1.tsv").file_size > 0
        if require_data:
            require(has_table, f"{label}: missing or empty assets/douma/code_table.txt")
            require(has_aux, f"{label}: missing or empty assets/douma/aux1.tsv")

    has_block = has_apk_signing_block(raw_fh, file_size)
    if require_signed:
        require(has_block, f"{label}: missing APK Signing Block")
        path = getattr(raw_fh, "name", None)
        require(isinstance(path, (str, Path)), "Signature verification requires an APK file path")
        verify_signature(Path(path))

    return {
        "mode": "module",
        "arsc_offset": arsc_offset,
        "so_offset": so_offset,
        "so_size": len(so_bytes),
        "elf_load_aligns": elf_aligns,
        "has_builtin_data": has_table and has_aux,
        "has_signing_block": has_block,
        "signature_verified": require_signed,
    }


def verify_integrated_apk(
    apk_path: Path,
    *,
    require_data: bool = False,
    require_16k: bool = False,
    require_signed: bool = False,
) -> dict[str, object]:
    file_size = apk_path.stat().st_size
    with apk_path.open("rb") as raw_fh:
        with zipfile.ZipFile(raw_fh, "r") as zf:
            names = set(zf.namelist())
            require("AndroidManifest.xml" in names, "integrated APK: missing AndroidManifest.xml")
            require(zf.read("AndroidManifest.xml").startswith(AXML_MAGIC),
                    "integrated APK: AndroidManifest.xml is not compiled binary AXML")

            require("resources.arsc" in names, "integrated APK: missing resources.arsc")
            arsc_info = zf.getinfo("resources.arsc")
            require(
                arsc_info.compress_type == zipfile.ZIP_STORED,
                "integrated APK: resources.arsc must be STORED (uncompressed)",
            )
            arsc_offset = get_entry_data_offset(raw_fh, arsc_info)
            require(arsc_offset % 4 == 0, f"integrated APK: resources.arsc offset {arsc_offset} not 4-byte aligned")

            require(NPATCH_LOADER_BIN in names and zf.getinfo(NPATCH_LOADER_BIN).file_size > 0,
                    f"integrated APK: missing or empty {NPATCH_LOADER_BIN}")

            require(NPATCH_CONFIG_PATH in names, f"integrated APK: missing {NPATCH_CONFIG_PATH}")
            config = json.loads(zf.read(NPATCH_CONFIG_PATH).decode("utf-8"))
            require(config.get("useManager") is False, "integrated APK: NPatch config must set useManager=false")
            sig_lv = int(config.get("sigBypassLevel", 0))
            if sig_lv >= 1:
                require(
                    bool(config.get("originalSignature")),
                    "integrated APK: NPatch config missing originalSignature while sigBypassLevel >= 1",
                )

            require(EMBEDDED_MODULE_PATH in names, f"integrated APK: missing embedded module {EMBEDDED_MODULE_PATH}")
            embedded_bytes = zf.read(EMBEDDED_MODULE_PATH)

        embedded_report = verify_module_stream(
            io.BytesIO(embedded_bytes),
            len(embedded_bytes),
            require_data=require_data,
            require_16k=require_16k,
            require_signed=False,
            label="embedded Douma module APK",
        )

        has_block = has_apk_signing_block(raw_fh, file_size)
        if require_signed:
            require(has_block, "missing APK Signing Block")
            verify_signature(apk_path)

    return {
        "mode": "integrated",
        "size": file_size,
        "arsc_offset": arsc_offset,
        "sig_bypass_level": sig_lv,
        "output_log": config.get("outputLog"),
        "has_signing_block": has_block,
        "signature_verified": require_signed,
        "embedded_module": embedded_report,
    }


def verify_module_apk(
    apk_path: Path,
    *,
    require_data: bool = False,
    require_16k: bool = False,
    require_signed: bool = False,
) -> dict[str, object]:
    file_size = apk_path.stat().st_size
    with apk_path.open("rb") as raw_fh:
        return verify_module_stream(
            raw_fh,
            file_size,
            require_data=require_data,
            require_16k=require_16k,
            require_signed=require_signed,
            label=apk_path.name,
        )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Verify Douma Android module or integrated APK")
    parser.add_argument("apk", type=Path, help="Path to the APK file to inspect")
    parser.add_argument("--mode", choices=("module", "integrated"), default="module")
    parser.add_argument("--require-data", action="store_true", help="Require built-in code_table.txt & aux1.tsv")
    parser.add_argument("--require-16k", action="store_true", help="Require 16 KiB ELF and APK alignment for .so")
    parser.add_argument("--require-signed", action="store_true", help="Verify v2/v3 signature using apksigner")
    args = parser.parse_args(argv)

    if not args.apk.is_file():
        print(f"Error: APK not found: {args.apk}", file=sys.stderr)
        return 1

    try:
        if args.mode == "module":
            report = verify_module_apk(
                args.apk,
                require_data=args.require_data,
                require_16k=args.require_16k,
                require_signed=args.require_signed,
            )
        else:
            report = verify_integrated_apk(
                args.apk,
                require_data=args.require_data,
                require_16k=args.require_16k,
                require_signed=args.require_signed,
            )
    except (VerificationError, zipfile.BadZipFile, json.JSONDecodeError) as exc:
        print(f"Verification failed: {exc}", file=sys.stderr)
        return 1

    print(f"OK {args.apk.name}: {json.dumps(report, ensure_ascii=False)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
