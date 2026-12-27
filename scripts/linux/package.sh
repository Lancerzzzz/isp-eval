#!/usr/bin/env bash
# Run only on provisioned GNU/Linux. No installs, uploads, or repository writes.
set -euo pipefail
umask 022
export LC_ALL=C

die() { printf 'linux package: %s\n' "$*" >&2; exit 1; }
usage() {
    printf 'Usage: bash scripts/linux/package.sh {x86_64|i686} [--release vMAJOR.MINOR.PATCH]\n'
    printf 'Default: acceptance only. --release requires the exact version tag at HEAD.\n'
}
if [[ $# == 1 && $1 == --help ]]; then usage; exit 0; fi
[[ $# == 1 || $# == 3 ]] || { usage >&2; exit 2; }
arch=$1
case "$arch" in
    x86_64) abi=(-m64 -march=x86-64 -mtune=generic) ;;
    i686)   abi=(-m32 -march=i686 -mtune=generic) ;;
    *) die 'select x86_64 or i686 (they are different packages)' ;;
esac
kind=acceptance
if [[ $# == 3 ]]; then
    [[ $2 == --release && $3 =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || die 'expected --release vMAJOR.MINOR.PATCH'
    kind=release
fi
[[ $(uname -s) == Linux ]] || die 'requires GNU/Linux; Windows/MSYS is not Linux validation'
case "$arch:$(uname -m)" in
    x86_64:x86_64|i686:x86_64|i686:i[3456]86) ;;
    *) die 'requires a compatible x86 Linux host that can execute the target ELF' ;;
esac
(( EUID != 0 )) || die 'build and verify as an ordinary user, not root'
for tool in git gcc cmake ctest ninja readelf strip tar gzip sha256sum python3 getconf; do
    command -v "$tool" >/dev/null || die "missing Linux build tool: $tool"
done
[[ $(getconf GNU_LIBC_VERSION) == 'glibc 2.35' ]] || die 'use a glibc 2.35 build host (Ubuntu 22.04 reference baseline)'
tar_version=$(tar --version)
[[ $tar_version == 'tar (GNU tar)'* ]] || die 'GNU tar required'

# Do not import compiler flags, loader overrides or source-varying timestamps.
unset CC CFLAGS CPPFLAGS LDFLAGS LIBRARY_PATH LD_LIBRARY_PATH LD_PRELOAD LD_AUDIT \
    CPATH C_INCLUDE_PATH GCC_EXEC_PREFIX COMPILER_PATH CMAKE_PREFIX_PATH CMAKE_TOOLCHAIN_FILE \
    CMAKE_GENERATOR CMAKE_GENERATOR_PLATFORM CMAKE_GENERATOR_TOOLSET TAR_OPTIONS GZIP CDPATH
export GIT_NO_REPLACE_OBJECTS=1
repo=$(git -C "$(dirname -- "${BASH_SOURCE[0]}")" rev-parse --show-toplevel)
[[ -z $(git -C "$repo" status --porcelain=v1 --untracked-files=all) ]] || die 'commit changes or use a clean checkout'
commit=$(git -C "$repo" rev-parse HEAD)
tree=$(git -C "$repo" rev-parse 'HEAD^{tree}')
epoch=$(git -C "$repo" show -s --format=%ct "$commit")
version=$(git -C "$repo" show "$commit:CMakeLists.txt" |
    sed -nE 's/^project\(isp_eval VERSION ([0-9]+\.[0-9]+\.[0-9]+) LANGUAGES C\)$/\1/p')
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die 'could not identify the CMake version'
tag=none
name="isp-eval-v$version-linux-$arch"
if [[ $kind == release ]]; then
    tag=$3
    [[ $tag == "v$version" && $(git -C "$repo" rev-parse --verify "refs/tags/$tag^{commit}") == "$commit" ]] ||
        die 'the exact local release tag must point to HEAD and match the CMake version'
else
    name+="-acceptance-${commit:0:12}"
fi
export SOURCE_DATE_EPOCH=$epoch

out="$repo"
for component in build linux-release "$arch"; do
    out="$out/$component"
    [[ ! -L $out ]] || die 'build output must not follow symlinks'
    mkdir -p -- "$out"
done
scratch=$(mktemp -d "$out/.work.XXXXXXXX")
trap 'status=$?; if (( status == 0 )); then rm -rf -- "$scratch"; else printf "Failed; scratch retained: %s\n" "$scratch" >&2; fi' EXIT
src="$scratch/src"
bld="$scratch/cmake"
stage="$scratch/stage/$name"
bundle="$scratch/bundle"
mkdir -p -- "$stage/bin" "$bundle"

# Read the exact commit from the local object database without copying refs or
# touching any branch. A real .git lets the existing CLI embed the source SHA.
git init -q --template= "$src"
git -C "$repo" rev-parse --path-format=absolute --git-path objects > "$src/.git/objects/info/alternates"
git -C "$src" -c core.hooksPath=/dev/null -c core.autocrlf=false checkout -q --detach "$commit"
[[ $(git -C "$src" rev-parse 'HEAD^{tree}') == "$tree" ]] || die 'source tree mismatch'
[[ ! -e $src/src/chroma_nr_multiframe ]] || die 'experimental multi-frame chroma evaluator is outside release scope'
python3 -B "$src/tests/linux/test_verify_package.py"

cc=$(command -v gcc)
# The existing QA uses glibc's S_IF* declarations even with strict C11.
flags=("${abi[@]}" -D_DEFAULT_SOURCE -D_FILE_OFFSET_BITS=64)
# A command line consumed by CMake/Sh; quote the path including literal spaces.
[[ $scratch != *[\"\\\;\$\`]* ]] || die 'use an ordinary workspace path (spaces/UTF-8 are fine)'
cmake_flags="${flags[*]} \"-ffile-prefix-map=$scratch=.\""
# Check headers, startup objects, loader and actual execution before the full
# compilation. _FILE_OFFSET_BITS=64 helps fopen/stat; fseek/ftell still use long.
printf '#include <stdio.h>\nint main(void) { return puts("target compiler/loader OK") < 0; }\n' > "$scratch/probe.c"
"$cc" "${flags[@]}" "$scratch/probe.c" -o "$scratch/probe"
"$scratch/probe" || die 'target ELF did not execute; check kernel ABI and target glibc loader'

cmake -S "$src" -B "$bld" -G Ninja \
    "-DCMAKE_C_COMPILER=$cc" "-DCMAKE_C_FLAGS=$cmake_flags" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build "$bld" --parallel "${ISP_EVAL_JOBS:-2}"
(cd -- "$bld"; ctest --output-on-failure) | tee "$scratch/ctest.log"
grep -Eq '100% tests passed, 0 tests failed out of [1-9][0-9]*' "$scratch/ctest.log" ||
    die 'CTest did not report success with a nonempty suite'
if grep -Eiq 'Skipped|Not Run|Disabled' "$scratch/ctest.log"; then die 'CTest did not run every test'; fi

"$cc" "${flags[@]}" -std=c11 -Wall -Wextra -Wpedantic -I "$src/include" \
    "$src/tests/linux/large_file.c" "$bld/src/io/libisp_eval_io.a" "$bld/src/core/libisp_eval_core.a" \
    -lm -o "$scratch/large_file"
mkdir -- "$scratch/large-file-test"
(cd -- "$scratch/large-file-test"; "$scratch/large_file" "$arch")

install -m 0755 -- "$bld/src/cli/isp_eval" "$bld/tools/synth_p0/isp_eval_synth_p0" \
    "$bld/tools/synth_detail/isp_eval_synth_detail" "$stage/bin/"
strip --strip-all -- "$stage/bin/"*
for binary in "$stage/bin/"*; do
    for private_path in "$repo" "${HOME:-}"; do
        if [[ $private_path == /*/* ]] && LC_ALL=C grep -aFq -- "$private_path" "$binary"; then
            die 'an executable embeds a local build/home path'
        fi
    done
done
install -m 0644 -- "$src/docs/linux-package.md" "$stage/README.zh-CN.md"
printf 'kind=%s\nversion=%s\narch=%s\ncommit=%s\ntree=%s\ntag=%s\nsource_date_epoch=%s\n' \
    "$kind" "$version" "$arch" "$commit" "$tree" "$tag" "$epoch" > "$stage/SOURCE.txt"
if [[ $kind == acceptance ]]; then
    printf '仅供验收，不是正式发布版。\nACCEPTANCE ONLY — NOT A RELEASE.\n' > "$stage/ACCEPTANCE-ONLY.txt"
fi
python3 "$src/scripts/linux/verify-package.py" --runtime "$stage/bin" "$arch" > "$stage/RUNTIME.txt"
(cd -- "$stage"; sha256sum -- *.txt *.md bin/* > "$scratch/SHA256SUMS")
install -m 0644 -- "$scratch/SHA256SUMS" "$stage/SHA256SUMS"
tar --format=ustar --sort=name --mtime="@$epoch" --owner=0 --group=0 --numeric-owner \
    -C "$scratch/stage" -cf - "$name" | gzip -n -9 > "$bundle/$name.tar.gz"
(cd -- "$bundle"; sha256sum -- "$name.tar.gz" > "$name.tar.gz.sha256")
python3 "$src/scripts/linux/verify-package.py" "$bundle/$name.tar.gz" "$arch" "$commit" "$tree" "$kind"

# Keep old artifacts untouched. Running again on the same toolchain verifies
# byte-for-byte repeatability; a different output never silently replaces it.
dest="$out/$name"
if [[ -e $dest || -L $dest ]]; then
    [[ -d $dest && ! -L $dest ]] || die 'existing artifact location is not a real directory'
    for file in "$name.tar.gz" "$name.tar.gz.sha256"; do
        cmp -- "$bundle/$file" "$dest/$file" || die 'existing artifact differs; inspect retained scratch'
    done
else
    mv -T -- "$bundle" "$dest"
fi
printf 'Verified %s package: %s/%s.tar.gz\n' "$kind" "$dest" "$name"
