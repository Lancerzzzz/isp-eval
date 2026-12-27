#!/usr/bin/env python3
"""Linux packaging/acceptance tool (not shipped; standard library + binutils)."""

import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from html.parser import HTMLParser


ABI = {
    "x86_64": ("ELF64", "Advanced Micro Devices X86-64", "/lib64/ld-linux-x86-64.so.2"),
    "i686": ("ELF32", "Intel 80386", "/lib/ld-linux.so.2"),
}
BIN = ("isp_eval", "isp_eval_synth_detail", "isp_eval_synth_p0")
HEX = re.compile(r"[0-9a-f]{40}")
VERSION = re.compile(r"[0-9]+\.[0-9]+\.[0-9]+")
SOURCE_FIELDS = {"kind", "version", "arch", "commit", "tree", "tag", "source_date_epoch"}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def command(args, **kwargs):
    result = subprocess.run(args, text=True, encoding="utf-8", errors="replace",
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120, **kwargs)
    require(result.returncode == 0,
            f"{args[0]} {args[1:2]} failed ({result.returncode}): {result.stderr}")
    return result.stdout


def runtime(bin_dir, arch):
    elf, machine, loader = ABI[arch]
    limit = (2, 35)
    cpu = "x86-64 baseline (-march=x86-64)" if arch == "x86_64" else "i686 (-march=i686), 32-bit Linux ABI"
    lines = [
        f"architecture={arch}", f"cpu={cpu}", f"elf_class={elf}", f"elf_machine={machine}",
        f"interpreter={loader}", "libc=glibc", "supported_glibc_floor=2.35",
        "reference_environment=Ubuntu 22.04 userland, Linux 5.15, or newer compatible GNU/Linux",
        "reference_environment_is_not_a_measured_minimum_kernel_version=yes",
    ]
    if arch == "i686":
        lines += ["x86_64_host_requires=kernel IA32 emulation and 32-bit glibc",
                  "raw_input_max_bytes=2147483647 (fseek/ftell use 32-bit long)"]
    for name in BIN:
        output = command(["readelf", "-W", "-h", "-l", "-d", "-V", "-n", bin_dir / name],
                         env={"PATH": os.defpath, "LC_ALL": "C"})
        for key, expected in (("Class", elf), ("Machine", machine), ("Data", "2's complement, little endian")):
            require(re.search(rf"^\s*{key}:\s*{re.escape(expected)}\s*$", output, re.M),
                    f"{name}: wrong {key} for {arch}; expected {expected}")
        require(re.findall(r"\[Requesting program interpreter: (.+?)\]", output) == [loader],
                f"{name}: unexpected program interpreter")
        needed = sorted(re.findall(r"\(NEEDED\).*?\[([^\]]+)\]", output))
        require("libc.so.6" in needed and set(needed) <= {"libc.so.6", "libm.so.6"},
                f"{name}: unexpected DT_NEEDED: {needed}")
        require(not re.search(r"\((RPATH|RUNPATH|AUDIT|DEPAUDIT|FILTER|AUXILIARY)\)", output),
                f"{name}: unexpected dynamic search/load settings")
        isa_levels = re.findall(r"x86 ISA needed:\s*([^\n]+)", output)
        require(not isa_levels or isa_levels == ["x86-64-baseline"],
                f"{name}: non-baseline ISA requirement: {isa_levels}")
        versions = re.findall(r"Name:\s+(GLIBC_[^\s]+)", output)
        require(versions and all(re.fullmatch(r"GLIBC_[0-9]+(?:\.[0-9]+)+", v) for v in versions),
                f"{name}: unrecognized glibc version requirements {versions}")
        highest = max(versions, key=lambda v: tuple(map(int, v[6:].split("."))))
        require(tuple(map(int, highest[6:].split("."))) <= limit, f"{name}: requires {highest} above floor")
        lines += [f"{name}: DT_NEEDED={','.join(needed)}; highest_glibc_symbol={highest}"]
    return "\n".join(lines) + "\n"


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as file:
        for block in iter(lambda: file.read(256 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def unpack(archive, dest, name, kind):
    """Exact allowlist; never apply archive links, metadata, owners or paths."""
    files = {"README.zh-CN.md", "SOURCE.txt", "RUNTIME.txt", "SHA256SUMS", *(f"bin/{b}" for b in BIN)}
    if kind == "acceptance":
        files.add("ACCEPTANCE-ONLY.txt")
    modes = {f"{name}/{p}": 0o755 if p.startswith("bin/") else 0o644 for p in files}
    dirs = {name, f"{name}/bin"}
    timestamps = set()
    with tarfile.open(archive, "r:gz") as tar:
        seen = set()
        for item in tar:
            path = item.name
            require(path in dirs or path in modes, f"archive: unexpected member {path!r}")
            require(path not in seen, f"archive: duplicate member {path!r}")
            seen.add(path)
            timestamps.add(item.mtime)
            require(item.uid == item.gid == 0 and not item.pax_headers and not item.linkname,
                    f"archive: unexpected metadata for {path!r}")
            if path in dirs:
                require(item.type == tarfile.DIRTYPE and item.mode == 0o755 and item.size == 0,
                        f"archive: unexpected directory type/mode for {path!r}")
                (dest / path).mkdir(mode=0o755)
            else:
                require(item.type == tarfile.REGTYPE and item.mode == modes[path] and 0 < item.size <= 32 * 1024**2,
                        f"archive: unexpected file type/mode/size for {path!r}")
                with tar.extractfile(item) as source, (dest / path).open("xb") as output:
                    shutil.copyfileobj(source, output)
                (dest / path).chmod(modes[path])
        require(seen == dirs | modes.keys(), f"archive: missing members {(dirs | modes.keys()) - seen}")
    return files - {"SHA256SUMS"}, timestamps


class OfflinePage(HTMLParser):
    def __init__(self):
        super().__init__()
        self.embedded_images = 0

    def handle_starttag(self, tag, attrs):
        require(tag not in {"script", "link", "iframe", "object", "embed", "base", "form"},
                f"offline HTML: unexpected element {tag!r}")
        for key, val in attrs:
            if key == "src" and tag == "img" and (val or "").startswith("data:image/png;base64,"):
                self.embedded_images += 1
            elif key == "href" and (val or "").startswith("#"):
                continue
            else:
                require(key not in {"src", "href", "srcset", "action"} and not key.startswith("on"),
                        f"offline HTML: external source or active attribute {key!r}")


def smoke(root, work, version, commit):
    work.mkdir()
    env = {"PATH": os.defpath, "LC_ALL": "C", "HOME": str(work)}
    bindir = root / "bin"

    def run(name, *args):
        return command([bindir / name, *args], env=env, cwd=work)

    cli = BIN[0]
    ver = run(cli, "--version").strip()
    match = re.fullmatch(rf"isp-eval {re.escape(version)}\+git\.([0-9a-f]{{12,40}}) \(contract [0-9]+\)", ver)
    require(match and commit.startswith(match.group(1)),
            f"unexpected CLI provenance/version: {ver!r}")
    print(ver)
    hints = run(cli, "--help")
    require(all(word in hints for word in ("Usage:", "run", "trace", "report")), "CLI help incomplete")
    require("Usage:" in run("isp_eval_synth_p0", "--help"), "P0 generator help missing")
    require("Usage:" in run("isp_eval_synth_detail", "--help"), "detail generator help missing")

    def check_case(manifest, module, verdict, effect, metric):
        report = work / f"{manifest.parent.name} 结果"
        page = report.with_suffix(".html")
        run(cli, "run", "--manifest", manifest, "--out", report)
        # Rendering must use the report bundle, not go back to the A/B inputs.
        manifest.parent.rename(manifest.parent.with_name("已移走-" + manifest.parent.name))
        run(cli, "report", "--input", report, "--out", page)
        summary = (report / "summary.txt").read_text(encoding="utf-8").splitlines()
        for line in (f"module: {module}", f"verdict: {verdict}", f"side_effect: {effect}",
                     "provenance: synthetic_selfcheck"):
            require(line in summary, f"{report.name}: missing {line!r}")
        csv = (report / "metrics.csv").read_text(encoding="utf-8").splitlines()
        require(any(line.startswith(f"{module},{metric},") for line in csv), f"{report.name}: metric missing")
        html = page.read_text(encoding="utf-8")
        parser = OfflinePage()
        parser.feed(html)
        parser.close()
        require("default-src 'none'" in html and parser.embedded_images and module in html,
                f"{page.name}: missing offline CSP, embedded images or module")
        print(f"{report.name}: {verdict}/{effect}; standalone HTML OK")

    variants = {"benefit": ("improved", "clean"), "cost": ("improved_with_cost", "cost"),
                "identity": ("no_significant_change", "clean")}
    for module, metric in (("false_color_chart", "neutral_false_chroma"),
                           ("luma_nr_multiframe", "luma_temporal_noise")):
        samples = work / f"{module} 生成样本"
        samples.mkdir()
        run("isp_eval_synth_p0", "--out", samples, "--module", module)
        require({p.name for p in (samples / "p0").iterdir()} == {f"{module}_{v}" for v in variants},
                f"{module}: expected exactly three selected examples")
        for variant, (verdict, effect) in variants.items():
            check_case(samples / "p0" / f"{module}_{variant}" / "case.ini", module, verdict, effect, metric)

    detail = work / "旧版 单帧样本"
    detail.mkdir()
    run("isp_eval_synth_detail", "--out", detail)
    for suffix, verdict, effect in (("", "improved", "clean"), ("_sidefx", "improved_with_cost", "cost"),
                                    ("_nochange", "no_significant_change", "clean")):
        check_case(detail / f"synthetic_chroma_nr{suffix}" / "manifest.ini", "chroma_nr", verdict, effect,
                   "primary_chroma_noise")


def verify(archive, arch, commit, tree, kind):
    require(sys.platform == "linux" and os.geteuid() != 0, "verify as a non-root Linux user")
    require(HEX.fullmatch(commit) and HEX.fullmatch(tree) and kind in {"acceptance", "release"},
            "pass full expected commit, tree and package kind")
    archive = Path(archive).resolve(strict=True)
    name_pattern = rf"isp-eval-v({VERSION.pattern})-linux-{arch}"
    if kind == "acceptance":
        name_pattern += f"-acceptance-{commit[:12]}"
    match = re.fullmatch(name_pattern + r"\.tar\.gz", archive.name)
    require(match, "archive filename does not match architecture, source and kind")
    version = match.group(1)
    name = archive.name[:-7]
    require(Path(str(archive) + ".sha256").read_text(encoding="ascii") == f"{digest(archive)}  {archive.name}\n",
            "archive SHA-256 mismatch")
    with tempfile.TemporaryDirectory(prefix="isp-linux-verify-") as temp:
        parent = Path(temp)
        files, timestamps = unpack(archive, parent, name, kind)
        root = parent / name
        expected_hashes = {f"{digest(root / path)}  {path}" for path in files}
        hashes = (root / "SHA256SUMS").read_text(encoding="ascii").splitlines()
        require(set(hashes) == expected_hashes and len(hashes) == len(files), "payload SHA-256 mismatch")
        rows = (root / "SOURCE.txt").read_text(encoding="ascii").splitlines()
        meta = dict(row.split("=", 1) for row in rows)
        require(len(rows) == len(SOURCE_FIELDS) and meta.keys() == SOURCE_FIELDS, "invalid source metadata")
        for key, expected in {
            "kind": kind, "version": version, "arch": arch, "commit": commit, "tree": tree,
            "tag": f"v{version}" if kind == "release" else "none",
        }.items():
            require(meta[key] == expected, f"SOURCE.txt: unexpected {key}")
        require(timestamps == {int(meta["source_date_epoch"])}, "invalid archive timestamps")
        if kind == "acceptance":
            require("仅供验收，不是正式发布版" in (root / "ACCEPTANCE-ONLY.txt").read_text(encoding="utf-8"),
                    "acceptance marker missing")
        actual = runtime(root / "bin", arch)
        require(actual == (root / "RUNTIME.txt").read_text(encoding="utf-8"), "runtime metadata mismatch")
        print(actual, end="")
        smoke(root, parent / "空目录 中文", version, commit)


def main(args):
    if len(args) == 3 and args[0] == "--runtime" and args[2] in ABI:
        print(runtime(Path(args[1]), args[2]), end="")
    elif len(args) == 5 and args[1] in ABI:
        verify(*args)
    else:
        raise ValueError("usage: verify-package.py ARCHIVE {x86_64|i686} FULL_COMMIT FULL_TREE {acceptance|release}")


if __name__ == "__main__":
    try:
        main(sys.argv[1:])
    except (OSError, ValueError, tarfile.TarError, subprocess.SubprocessError) as error:
        sys.exit(f"linux package verification: {error}")
