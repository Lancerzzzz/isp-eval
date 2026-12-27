"""Host-independent negative tests; not substitutes for native ELF execution."""

import importlib.util
import io
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import patch


spec = importlib.util.spec_from_file_location(
    "linux_verify", Path(__file__).resolve().parents[2] / "scripts/linux/verify-package.py")
verify = importlib.util.module_from_spec(spec)
spec.loader.exec_module(verify)


class TarTests(unittest.TestCase):
    NAME = "isp-eval-v0.7.0-linux-i686-acceptance-aca2f6d080a7"

    def make_tar(self, path, extra=None, first_binary=None):
        with tarfile.open(path, "w:gz", format=tarfile.USTAR_FORMAT) as tar:
            for name in (self.NAME, f"{self.NAME}/bin"):
                entry = tarfile.TarInfo(name)
                entry.type = tarfile.DIRTYPE
                entry.mode = 0o755
                tar.addfile(entry)
            for name in ("README.zh-CN.md", "SOURCE.txt", "RUNTIME.txt", "SHA256SUMS", "ACCEPTANCE-ONLY.txt",
                         *(f"bin/{b}" for b in verify.BIN)):
                entry = tarfile.TarInfo(f"{self.NAME}/{name}")
                entry.mode = 0o755 if name.startswith("bin/") else 0o644
                entry.size = 1
                if first_binary is not None and name == "bin/isp_eval":
                    first_binary(entry)
                tar.addfile(entry, io.BytesIO(b"x"))
            if extra is not None:
                tar.addfile(tarfile.TarInfo(extra))

    def test_tar_allowlist_and_default_modes(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            archive = tmp / "input.tar.gz"
            self.make_tar(archive)
            files, timestamps = verify.unpack(archive, tmp, self.NAME, "acceptance")
            self.assertIn("bin/isp_eval", files)
            self.assertIn("ACCEPTANCE-ONLY.txt", files)
            self.assertEqual(timestamps, {0})

    def test_reject_archive_variants(self):
        def link(entry):
            entry.type, entry.linkname, entry.size = tarfile.SYMTYPE, "../../outside", 0

        def hardlink(entry):
            entry.type, entry.linkname, entry.size = tarfile.LNKTYPE, "/tmp/other", 0

        for extra, change, kind in (
            ("../outside", None, "acceptance"),
            ("/absolute", None, "acceptance"),
            (f"{self.NAME}/README.zh-CN.md", None, "acceptance"),
            (None, link, "acceptance"),
            (None, hardlink, "acceptance"),
            (None, lambda entry: setattr(entry, "mode", 0o4755), "acceptance"),
            (None, lambda entry: setattr(entry, "mode", 0o644), "acceptance"),
            (None, None, "release"),
        ):
            with self.subTest(extra=extra, change=change, kind=kind), tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                archive = tmp / "input.tar.gz"
                self.make_tar(archive, extra, change)
                with self.assertRaises(ValueError):
                    verify.unpack(archive, tmp, self.NAME, kind)
                self.assertFalse((tmp / "outside").exists())


class RuntimeTests(unittest.TestCase):
    # Simulates only readelf text; real header and loader checks need Linux.
    def elf_text(self, arch):
        elf, machine, loader = verify.ABI[arch]
        return (f"Class: {elf}\nMachine: {machine}\nData: 2's complement, little endian\n"
                f"[Requesting program interpreter: {loader}]\n"
                "(NEEDED) Shared library: [libc.so.6]\nName: GLIBC_2.34\n")

    def test_correct_and_mislabelled(self):
        for arch in verify.ABI:
            with self.subTest(arch=arch), patch.object(verify, "command", return_value=self.elf_text(arch)):
                self.assertIn(f"architecture={arch}", verify.runtime(Path("."), arch))
                other = next(k for k in verify.ABI if k != arch)
                with self.assertRaisesRegex(ValueError, "wrong Class"):
                    verify.runtime(Path("."), other)

    def test_machine_loader_libc_and_dep_mismatch(self):
        elf = self.elf_text("i686")
        for old, new in (
            ("Intel 80386", "ARM"),
            ("/lib/ld-linux.so.2", "/lib/ld-musl-i386.so.1"),
            ("GLIBC_2.34", "GLIBC_2.36"),
            ("GLIBC_2.34", "GLIBC_PRIVATE"),
            ("[libc.so.6]", "[libc.so.6]\n(NEEDED) Shared library: [libvendor.so]"),
            ("Name:", "(RUNPATH) Library runpath: [/home/private]\nName:"),
        ):
            with self.subTest(old=old, new=new), patch.object(verify, "command", return_value=elf.replace(old, new)):
                with self.assertRaises(ValueError):
                    verify.runtime(Path("."), "i686")


class OfflineTests(unittest.TestCase):
    def test_accept_inline_crop_reject_external_or_active(self):
        page = verify.OfflinePage()
        page.feed('<style>body { color: black; }</style><img src="data:image/png;base64,YWJj">')
        self.assertEqual(page.embedded_images, 1)
        for tag in ('<script src="https://example.invalid/x.js"></script>',
                    '<img src="https://example.invalid/crop.png">', '<img onload="alert(1)">',
                    '<link rel="stylesheet" href="https://example.invalid/style.css">'):
            with self.subTest(tag=tag), self.assertRaises(ValueError):
                verify.OfflinePage().feed(tag)


if __name__ == "__main__":
    unittest.main()
