"""Exercise the quick-start Bash block, with dummy bytes and a mock tar/CLI."""

import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
GUIDE = (ROOT / "docs/linux-package.md").read_text(encoding="utf-8")
QUICK_START = GUIDE.split("## 空目录快速验收\n", 1)[1].split("\n## ", 1)[0]
BLOCK, = re.findall(r"^```bash\n(.*?)^```$", QUICK_START, re.M | re.S)
BASH = os.environ.get("ISP_EVAL_TEST_BASH", "bash")
NAME = "isp-eval-v9.8.7-linux-x86_64"
FILE = NAME + ".tar.gz"
DUMMY = b"not a gzip or a tar; only a digest fixture\n"

TAR_MOCK = r"""
tar() {
  printf 'tar\n' >> "$events"
  [[ $# == 4 && $1 == -xzf && $2 == "$archive" && $3 == -C && $4 == "$extract_to" ]] || return 90
  # Production tar must be called only after a fresh private destination is created.
  [[ -d $4 && -z $(ls -A -- "$4") ]] || return 91
  [[ $fault != tar ]] || return 92
  mkdir -p -- "$4/$mock_name/bin" || return 93
  (
    cd -- "$4/$mock_name" || exit 94
    for tool in isp_eval isp_eval_synth_p0 isp_eval_synth_detail; do
      printf '%s\n' '#!/usr/bin/env bash' \
        'printf "%s %s\n" "${0##*/}" "$1" >> "$events"' \
        '[[ $fault != cli ]]' > "bin/$tool" || exit 95
      chmod +x "bin/$tool" || exit 96
    done
    sha256sum bin/* > SHA256SUMS || exit 97
    if [[ $fault == payload ]]; then printf '%s\n' '# tampered' >> bin/isp_eval; fi
  )
}
"""


def bash_path(path):
    # Git for Windows Bash uses /c/... (regular Linux paths are unchanged).
    return "/" + path.drive[0].lower() + path.as_posix()[2:] if path.drive else str(path)


class ConsumerGuideTest(unittest.TestCase):
    def setUp(self):
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        area = tempfile.TemporaryDirectory(dir=build)
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.archive = self.root / FILE
        self.archive.write_bytes(DUMMY)
        self.checksum = self.root / (FILE + ".sha256")
        self.line = f"{hashlib.sha256(DUMMY).hexdigest()}  {FILE}\n".encode("ascii")
        self.checksum.write_bytes(self.line)
        self.target = self.root / "new install 1"
        self.events = self.root / "events"

    def run_guide(self, *, fault="", archive=None, checksum=None, target=None, conditional=False):
        env = dict(os.environ, archive=bash_path(archive or self.archive),
                   checksum=bash_path(checksum or self.checksum), extract_to=bash_path(target or self.target),
                   tag="v9.8.7", arch="x86_64", mock_name=NAME, events=bash_path(self.events), fault=fault)
        # A caller's conditional turns off implicit errexit rules inside its test.
        commands = f"if {BLOCK}\nthen exit 0; else exit 1; fi\n" if conditional else BLOCK
        return subprocess.run(
            [BASH, "--noprofile", "--norc", "-c", "set +e\nset +o pipefail\n" + TAR_MOCK + "\n" + commands],
            env=env, cwd=self.root, capture_output=True, timeout=30, check=False)

    def calls(self):
        return self.events.read_text(encoding="ascii").splitlines() if self.events.exists() else []

    def test_correct_external_and_internal_checks_reach_cli(self):
        result = self.run_guide(conditional=True)
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
        self.assertEqual(self.calls(), ["tar", "isp_eval --version", "isp_eval --help",
                                       "isp_eval_synth_p0 --out", "isp_eval_synth_p0 --out",
                                       "isp_eval_synth_detail --out", "isp_eval run", "isp_eval report",
                                       "isp_eval run", "isp_eval report"])

    def test_wrong_hash_never_creates_directory_unpacks_or_executes(self):
        self.checksum.write_bytes(b"0" * 64 + self.line[64:])
        self.assertNotEqual(self.run_guide().returncode, 0)
        self.assertEqual(self.calls(), [])
        self.assertFalse(self.target.exists())

    def test_sidecar_must_name_exactly_one_selected_archive(self):
        for contents in (self.line.replace(FILE.encode(), b"other.tar.gz"), self.line * 2):
            with self.subTest(contents=contents):
                self.checksum.write_bytes(contents)
                self.assertNotEqual(self.run_guide().returncode, 0)
                self.assertEqual(self.calls(), [])
                self.assertFalse(self.target.exists())

    def test_archive_must_match_expected_tag_arch_and_suffix(self):
        wrong_name = self.root / "isp-eval-v9.8.7-linux-i686.tar.gz"
        wrong_name.write_bytes(DUMMY)
        self.assertNotEqual(self.run_guide(archive=wrong_name).returncode, 0)
        self.assertEqual(self.calls(), [])
        self.assertFalse(self.target.exists())

    def test_existing_destination_is_rejected_even_if_empty(self):
        self.target.mkdir()
        self.assertNotEqual(self.run_guide().returncode, 0)
        self.assertEqual(self.calls(), [])
        (self.target / "keep").touch()
        self.assertNotEqual(self.run_guide().returncode, 0)
        self.assertEqual(self.calls(), [])
        self.assertEqual([item.name for item in self.target.iterdir()], ["keep"])

    def test_missing_sidecar_and_relative_destination_never_unpack(self):
        self.assertNotEqual(self.run_guide(checksum=self.root / "missing" / (FILE + ".sha256")).returncode, 0)
        self.assertNotEqual(self.run_guide(target=Path("relative-destination")).returncode, 0)
        self.assertEqual(self.calls(), [])
        self.assertFalse(self.target.exists())
        self.assertFalse((self.root / "relative-destination").exists())

    def test_tar_or_internal_checksum_failure_does_not_execute(self):
        for fault in ("tar", "payload"):
            with self.subTest(fault=fault):
                if self.events.exists():
                    self.events.unlink()
                self.assertNotEqual(self.run_guide(fault=fault, target=self.root / fault).returncode, 0)
                self.assertEqual(self.calls(), ["tar"])

    def test_cli_failure_stops_remaining_commands(self):
        self.assertNotEqual(self.run_guide(fault="cli").returncode, 0)
        self.assertEqual(self.calls(), ["tar", "isp_eval --version"])


if __name__ == "__main__":
    unittest.main()
