import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import subprocess
import zipfile

from tools.verify_android_apk import (
    APK_SIG_BLOCK_MAGIC,
    AXML_MAGIC,
    DEX_MAGIC,
    ELF_CLASS_64,
    ELF_DATA_LSB,
    ELF_MAGIC,
    EM_AARCH64,
    EMBEDDED_MODULE_PATH,
    EXPECTED_XPOSED_ENTRY,
    NPATCH_CONFIG_PATH,
    NPATCH_LOADER_BIN,
    PT_LOAD,
    VerificationError,
    verify_integrated_apk,
    verify_module_apk,
    verify_signature,
)


def make_synthetic_arm64_elf(p_align: int = 16384) -> bytes:
    # Minimal 64-bit little-endian AArch64 ELF header + 1 PT_LOAD program header.
    e_ident = ELF_MAGIC + bytes([ELF_CLASS_64, ELF_DATA_LSB, 1]) + bytes(9)
    ehdr = e_ident + struct.pack(
        "<HHIQQQIHHHHHH",
        3,             # ET_DYN
        EM_AARCH64,    # e_machine
        1,             # e_version
        0,             # e_entry
        64,            # e_phoff
        0,             # e_shoff
        0,             # e_flags
        64,            # e_ehsize
        56,            # e_phentsize
        1,             # e_phnum
        0,             # e_shentsize
        0,             # e_shnum
        0,             # e_shstrndx
    )
    phdr = struct.pack(
        "<IIQQQQQQ",
        PT_LOAD,       # p_type
        5,             # p_flags (R|X)
        0,             # p_offset
        0,             # p_vaddr
        0,             # p_paddr
        120,           # p_filesz
        120,           # p_memsz
        p_align,       # p_align
    )
    return ehdr + phdr


def align_zip_entry(zf: zipfile.ZipFile, name: str, data: bytes, alignment: int, compress: int) -> None:
    # Compute header offset and pad via extra field so data starts on alignment boundary.
    zf.fp.flush()
    cur_off = zf.fp.tell()
    base = cur_off + 30 + len(name.encode("utf-8"))
    pad = (alignment - (base % alignment)) % alignment
    info = zipfile.ZipInfo(name)
    info.compress_type = compress
    if pad:
        info.extra = b"\x00" * pad
    zf.writestr(info, data)


def append_fake_v2_sig_block(apk_path: Path) -> None:
    raw = apk_path.read_bytes()
    eocd_pos = raw.rfind(b"PK\x05\x06")
    assert eocd_pos != -1
    cd_size, cd_offset = struct.unpack_from("<II", raw, eocd_pos + 12)
    payload = b"dummy-v2-signature-block"
    block_size = len(payload) + 8 + 16  # payload + size_footer(8) + magic(16)
    sig_block = struct.pack("<Q", block_size) + payload + struct.pack("<Q", block_size) + APK_SIG_BLOCK_MAGIC

    new_cd_offset = cd_offset + len(sig_block)
    new_eocd = bytearray(raw[eocd_pos:])
    struct.pack_into("<I", new_eocd, 16, new_cd_offset)
    apk_path.write_bytes(raw[:cd_offset] + sig_block + raw[cd_offset:eocd_pos] + bytes(new_eocd))


def build_synthetic_module_apk(
    path: Path,
    *,
    arsc_compress: int = zipfile.ZIP_STORED,
    so_align: int = 16384,
    elf_align: int = 16384,
    include_data: bool = True,
    signed: bool = True,
) -> None:
    dex = DEX_MAGIC + b"035\x00Lcom/douma/android/DoumaXposedEntry;\x00Lcom/douma/android/DoumaCore;\x00"
    so = make_synthetic_arm64_elf(p_align=elf_align)
    with zipfile.ZipFile(path, "w") as zf:
        zf.writestr("AndroidManifest.xml", AXML_MAGIC + b"\x00" * 32, compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr("classes.dex", dex, compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr("assets/xposed_init", EXPECTED_XPOSED_ENTRY + "\n", compress_type=zipfile.ZIP_DEFLATED)
        if include_data:
            zf.writestr("assets/douma/code_table.txt", "aniw\t案\n", compress_type=zipfile.ZIP_DEFLATED)
            zf.writestr("assets/douma/aux1.tsv", "试\tc\n", compress_type=zipfile.ZIP_DEFLATED)
        align_zip_entry(zf, "resources.arsc", b"\x02\x00\x0c\x00" + b"\x00" * 16, 4, arsc_compress)
        align_zip_entry(zf, "lib/arm64-v8a/libdouma_android.so", so, so_align, zipfile.ZIP_STORED)
    if signed:
        append_fake_v2_sig_block(path)


class VerifyAndroidApkTest(unittest.TestCase):
    def test_module_16k_structure_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "Douma-android-arm64.apk"
            build_synthetic_module_apk(apk)
            report = verify_module_apk(apk, require_data=True, require_16k=True, require_signed=False)
            self.assertTrue(report["has_builtin_data"])
            self.assertTrue(report["has_signing_block"])
            self.assertFalse(report["signature_verified"])
            self.assertEqual(report["arsc_offset"] % 4, 0)
            self.assertEqual(report["so_offset"] % 16384, 0)

    def test_module_fake_block_is_not_a_signature(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "fake.apk"
            build_synthetic_module_apk(apk)
            with self.assertRaises(VerificationError):
                verify_module_apk(apk, require_signed=True)

    @patch("tools.verify_android_apk.find_apksigner", return_value="apksigner")
    @patch("tools.verify_android_apk.subprocess.run")
    def test_signature_requires_success_and_verified_scheme(self, run, signer):
        for code, version, verified in [(0, "2", True), (0, "3", True), (0, "1", False), (1, "2", False)]:
            output = f"Verified using v{version} scheme (APK Signature Scheme v{version}): true\n"
            run.return_value = subprocess.CompletedProcess([], code, output, "")
            if verified:
                verify_signature(Path("example.apk"))
            else:
                with self.assertRaises(VerificationError):
                    verify_signature(Path("example.apk"))

    def test_rejects_compressed_resources_arsc(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "bad-arsc.apk"
            build_synthetic_module_apk(apk, arsc_compress=zipfile.ZIP_DEFLATED)
            with self.assertRaisesRegex(VerificationError, "resources.arsc must be STORED"):
                verify_module_apk(apk)

    def test_rejects_4k_elf_when_16k_required(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "4k.apk"
            build_synthetic_module_apk(apk, so_align=4096, elf_align=4096)
            verify_module_apk(apk, require_16k=False)
            with self.assertRaisesRegex(VerificationError, "16384"):
                verify_module_apk(apk, require_16k=True)

    def test_rejects_unsigned_when_required(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "unsigned.apk"
            build_synthetic_module_apk(apk, signed=False)
            with self.assertRaisesRegex(VerificationError, "Signing Block"):
                verify_module_apk(apk, require_signed=True)

    def test_valid_integrated_apk(self):
        with tempfile.TemporaryDirectory() as tmp:
            mod = Path(tmp) / "Douma-android-arm64.apk"
            build_synthetic_module_apk(mod, signed=False)
            integ = Path(tmp) / "DoubaoIME_Douma_1.5.10_arm64.apk"
            config = {
                "useManager": False,
                "sigBypassLevel": 1,
                "originalSignature": "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8A",
                "outputLog": False,
            }
            with zipfile.ZipFile(integ, "w") as zf:
                zf.writestr("AndroidManifest.xml", AXML_MAGIC + b"\x00" * 32, compress_type=zipfile.ZIP_DEFLATED)
                align_zip_entry(zf, "resources.arsc", b"\x02\x00\x0c\x00" + b"\x00" * 16, 4, zipfile.ZIP_STORED)
                zf.writestr(NPATCH_LOADER_BIN, DEX_MAGIC + b"035\x00", compress_type=zipfile.ZIP_DEFLATED)
                zf.writestr(NPATCH_CONFIG_PATH, json.dumps(config), compress_type=zipfile.ZIP_DEFLATED)
                zf.writestr(EMBEDDED_MODULE_PATH, mod.read_bytes(), compress_type=zipfile.ZIP_STORED)
            append_fake_v2_sig_block(integ)

            report = verify_integrated_apk(integ, require_data=True, require_16k=True, require_signed=False)
            self.assertEqual(report["mode"], "integrated")
            self.assertEqual(report["sig_bypass_level"], 1)
            self.assertFalse(report["output_log"])
            self.assertTrue(report["has_signing_block"])
            self.assertFalse(report["signature_verified"])
            self.assertTrue(report["embedded_module"]["has_builtin_data"])
            with self.assertRaises(VerificationError):
                verify_integrated_apk(integ, require_signed=True)

    def test_rejects_integrated_manager_mode(self):
        with tempfile.TemporaryDirectory() as tmp:
            mod = Path(tmp) / "Douma-android-arm64.apk"
            build_synthetic_module_apk(mod, signed=False)
            integ = Path(tmp) / "bad-integ.apk"
            config = {"useManager": True, "sigBypassLevel": 1, "originalSignature": "abc"}
            with zipfile.ZipFile(integ, "w") as zf:
                zf.writestr("AndroidManifest.xml", AXML_MAGIC + b"\x00" * 32)
                align_zip_entry(zf, "resources.arsc", b"\x02\x00\x0c\x00", 4, zipfile.ZIP_STORED)
                zf.writestr(NPATCH_LOADER_BIN, DEX_MAGIC + b"035\x00")
                zf.writestr(NPATCH_CONFIG_PATH, json.dumps(config))
                zf.writestr(EMBEDDED_MODULE_PATH, mod.read_bytes())
            with self.assertRaisesRegex(VerificationError, "useManager=false"):
                verify_integrated_apk(integ)
