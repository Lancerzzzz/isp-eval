# Linux x86 发布包（中文使用指南）

本指南适用于 **GNU/Linux** 上的纯 C11 `isp-eval` 包。以下用 `0.8.1` 说明格式；
两个架构分别以公开标签构建且实际通过原生验收的包为准，不表示已有可交付工件。

* `isp-eval-v0.8.1-linux-x86_64.tar.gz`：ELF64，机器类型 `Advanced Micro
  Devices X86-64`，面向 x86_64/amd64。
* `isp-eval-v0.8.1-linux-i686.tar.gz`：ELF32，机器类型 `Intel 80386`，面向
  32 位 i686；它**不是** x86_64/amd64 包的别名。

若文件名含 `-acceptance-<commit12>`，其中必有 `ACCEPTANCE-ONLY.txt`，那是仅供
验收的测试包，不能当作正式发布版。包根目录还含 `SOURCE.txt`（准确源码
commit/tree、版本、架构和构建种类）、`RUNTIME.txt`（真实 ELF/动态依赖与
运行边界）和 `SHA256SUMS`；归档旁另有 `.tar.gz.sha256`。包不包含系统库、
媒体、实验数据、测试程序或本地构建路径。SHA-256 用于检查完整性，不能代替
可信发布渠道；先从该渠道核对包与 SHA-256，再解压。

## 最低环境与共享依赖

构建参考环境是 Ubuntu 22.04 用户态（glibc 2.35）和兼容的 Linux 内核。程序
不捆绑系统库；`RUNTIME.txt` 是针对本次 ELF 的实际核验结果。共享依赖仅允许
`libc.so.6`（glibc）和需要数学库的工具所用 `libm.so.6`，动态加载器必须是：

* x86_64：`/lib64/ld-linux-x86-64.so.2`；
* i686：`/lib/ld-linux.so.2`。

面向 Ubuntu 22.04 同级环境（glibc 2.35，内核参考线 Linux 5.15）或更新且
ABI 兼容的 GNU/Linux。`RUNTIME.txt` 逐个程序列出实际用到的最高 `GLIBC_*`；
参考线不是实测最低内核版本。i686 在 x86_64 主机上还需要内核 IA32 emulation
和 32 位 glibc，主机的整个 32 位用户态也须支持本机 CPU。musl/Alpine、
更老的内核或 libc 不在此环境承诺内。

32 位输入特别限制：当前公共 C11 文件源代码在 POSIX 下仍以 `fseek`/`ftell`
定位，因此 i686 的单个输入文件不能超过带符号 32 位 `long` 的范围
（`2,147,483,647` 字节）。这是**每个文件**的定位上限，不是任意尺寸、帧数、
总大小或可用内存的保证，两臂和参考文件各自还须满足原模块与文件格式约束。
打包流程要求以实际目标 ABI 跑稀疏文件测试：i686 的 NV12 测试接受
`2,147,483,646` 字节的整帧数据，拒绝上界后的 `2,147,483,652` 与
`4,294,967,298` 字节，并验证错尺寸与溢出。`_FILE_OFFSET_BITS=64` 不改变
这里 `fseek`/`ftell` 使用的 `long`；不能用 Windows 编译或模拟 ELF 文本代替
这项验证。解除限制需产品源修复，打包不能绕过。

## 空目录快速验收

只对正式包使用下方 Bash 命令。先核对发布者、批准的标签和架构，从官方发布渠道
取得归档及对应的 `.tar.gz.sha256`；维护者验收 Actions 工件时，必须核对官方仓库
中指定的成功运行、提交和尝试编号。不要用镜像、论坛或陌生人随归档提供的校验
文件，也不要用自己刚下载的归档生成“预期”哈希。无法确认校验文件来源就停止。

先设置 `tag` 为可信的发布标签，`arch` 为 `x86_64` 或 `i686`；`archive` 和
`checksum` 分别用已取得的两个文件的绝对路径。`extract_to` 是私有可写父目录下
一个**尚不存在**的绝对路径；命令会新建空目录并拒绝任何已存在的目标。运行期间
不要让其他进程替换文件或目录，且不要用 root。整段执行；任一步出错就停止，
不得手动跳过检查继续解包或运行。外置校验文件须原样保留发布方提供的单行
`sha256sum` 输出（摘要、两个空格、归档文件名）。若已解包一部分，用另一个新路径重新开始。

六个受支持的 P0 示例是 `false_color_chart`、`luma_nr_multiframe` 各自的
`benefit`、`cost`、`identity`。快速验收下方只跑一个 P0 标板例与一个旧单帧例；
全量解包验证器逐一运行六个 P0 例和三个单帧色度兼容例。两个增强模式用
`isp_eval_synth_p0` 的显式 `--module` 写各自的空目录。不要用 `all` 或省略
选择器来当作可测清单：生成器默认可写九套输入，但多帧色度
`chroma_nr_multiframe` 仅供输入准备，未链接求值器，试运行应退出 `3`、无报告。
原 `chroma_nr` 仍可用，由 `isp_eval_synth_detail` 提供兼容例；既有 CLI 功能
不裁剪。样例都是合成自检，不是实机 ISP 证据。

```bash
(
  stop() { printf '停止：%s\n' "$*" >&2; exit 1; }
  [[ ${tag:-} =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || stop '请指定批准的正式标签'
  case ${arch:-} in x86_64|i686) ;; *) stop '架构必须为 x86_64 或 i686' ;; esac
  name="isp-eval-$tag-linux-$arch"
  file="$name.tar.gz"
  [[ ${archive:-} == /* && ${archive##*/} == "$file" && -f $archive ]] ||
    stop '归档路径或文件名与所选标签、架构不符'
  [[ ${checksum:-} == /* && ${checksum##*/} == "$file.sha256" && -f $checksum ]] ||
    stop '缺少对应的可信外置 SHA-256 文件'
  [[ ${extract_to:-} == /* ]] || stop '请为解包指定绝对路径'

  actual=$(sha256sum < "$archive") || stop '无法计算归档 SHA-256'
  # 只比较选定归档的一行，不让校验文件指定要读取的其他路径。
  printf '%s  %s\n' "${actual%% *}" "$file" | cmp -s -- "$checksum" - ||
    stop '归档 SHA-256 或校验条目的文件名不匹配，未解包'
  umask 077 || stop '无法设置私有目录权限'
  mkdir -- "$extract_to" || stop '目标必须是新目录；不会在旧目录解包'
  tar -xzf "$archive" -C "$extract_to" || stop '解包失败'
  cd -- "$extract_to/$name" || stop '未找到预期的包根目录'
  sha256sum --strict -c SHA256SUMS || stop '包内校验失败，未执行程序'

  ./bin/isp_eval --version || stop 'CLI 版本查询失败'
  ./bin/isp_eval --help || stop 'CLI 帮助查询失败'
  mkdir "伪彩样本" "亮度样本" "单帧样本" || stop '无法创建样本目录'
  ./bin/isp_eval_synth_p0 --out "伪彩样本" --module false_color_chart || stop '伪彩生成失败'
  ./bin/isp_eval_synth_p0 --out "亮度样本" --module luma_nr_multiframe || stop '亮度生成失败'
  ./bin/isp_eval_synth_detail --out "单帧样本" || stop '单帧生成失败'
  ./bin/isp_eval run --manifest "伪彩样本/p0/false_color_chart_benefit/case.ini" --out "伪彩结果" ||
    stop '伪彩运行失败'
  ./bin/isp_eval report --input "伪彩结果" --out "伪彩报告.html" || stop '伪彩报告失败'
  ./bin/isp_eval run --manifest "单帧样本/synthetic_chroma_nr/manifest.ini" --out "单帧结果" ||
    stop '单帧运行失败'
  ./bin/isp_eval report --input "单帧结果" --out "单帧报告.html" || stop '单帧报告失败'
)
```

`report` 是离线 HTML：资源只使用内嵌 `data:image/*`，不需要网络、外部媒体或
脚本。直接在浏览器中打开本地 HTML。运行和报告输出不要覆盖已有目录/文件。

## 公开后在 GitHub Actions 从准确标签构建

源码验收通过并公开以后才执行。公开仓库的默认分支及拟发布标签都必须已包含
经批准的 `.github/workflows/linux-package-acceptance.yml` 和 Linux 打包代码。
选择一个已公开的 `vMAJOR.MINOR.PATCH` 标签，使用源码验收记录给出的 **完整
40 位提交 SHA**，不要临时从未知的检出结果替代它。`v0.8.0` 的 Linux 构建
未通过 CTest、没有工件；不要改动旧标签或用它代替 `v0.8.1`。若 GitHub 尚未识别此工作流，
先检查默认分支中的工作流注册及标签中的文件，不要改用分支生成正式包。

由有权手动调度的发布维护者执行（`repo`、`tag`、`expected_commit` 先按验收
记录赋值；`tag` 写标签名，不写分支）：

```bash
gh workflow run linux-package-acceptance.yml --repo "$repo" --ref "$tag" \
  -f "expected_commit=$expected_commit"
gh run list --repo "$repo" --workflow linux-package-acceptance.yml \
  --event workflow_dispatch --commit "$expected_commit"
```

此工作流只有手动入口和 `contents: read`，不保存检出凭据，不写仓库、不改
标签、不创建 GitHub Release。手动调度操作者需要 GitHub 允许的仓库写权限，
这与工作流本身的只读令牌不同。工作流仅在公开仓运行，使用标准
`ubuntu-22.04` 托管 x64 runner；其中 i686 作业在临时 runner 安装 32 位
编译与运行环境，用内核 IA32 兼容模式实际执行 ELF32，不是只交叉编译。
截至 2026-12-27，GitHub 公告的该 runner 退役日期为 2027-04-17；若平台
不再提供此 runner，应停止交付，不能用其他 glibc 基线冒充 2.35。退役前
也可能因公告中的临时停跑窗口而不可用。

两个架构独立验收：标签事件 SHA、实际检出和本地标签剥离后的提交都必须等于
批准 SHA；脚本还要求对应 CMake 版本和包内 CLI 版本一致。每个作业执行两次
全新构建；两次都跑完整 CTest、稀疏文件和解包测试，并比较归档及外置校验文件。
某个架构任一步失败，该架构不会上传可交付工件；另一个架构仍可独立完成。

在 Actions 运行页确认 `headSha`、两项作业结果以及本次运行尝试编号。两个架构
都应成功；使用同一次完整成功尝试的产物，不和旧尝试或其他 SHA 混用。
每个工件含真实 `.tar.gz` 和 `.tar.gz.sha256`，是短期可下载工件（保留 3 天），
不是 GitHub Release 资产。可先查询 `run_id` 对应的运行：

```bash
gh run view "$run_id" --repo "$repo" --json headSha,attempt,status,conclusion,jobs,url
```

只在人工核对通过后下载（`attempt` 为该运行的成功尝试编号；`download_dir`
设为新的下载目录），
下载后分别按「空目录快速验收」检查和使用：

```bash
gh run download "$run_id" --repo "$repo" \
  --name "isp-eval-$tag-linux-x86_64-attempt-$attempt" \
  --name "isp-eval-$tag-linux-i686-attempt-$attempt" --dir "$download_dir"
```

请勿将校验失败、工件缺失、作业跳过或标签不匹配计为通过。只有两架构各自通过
校验与后续发布验收后，才可交由有权限的发布者处理。

## 打包命令与工件复核

Linux 发布包采用上述公开 Actions 验收流程；以下是供维护者核对
工作流实现和工件的脚本接口。需要 Ubuntu 22.04 x86 Linux 构建环境：
GCC、CMake/CTest ≥ 3.16、
Ninja、Git ≥ 2.31、GNU tar/coreutils、gzip、binutils、Python ≥ 3.8 和
可创建稀疏文件的工作目录。x86_64 本机编译使用原生开发工具；在 x86_64 编译
i686 时还需要 `gcc-multilib`、32 位 glibc 开发文件/加载器和可运行 ELF32 的
内核。普通账号执行脚本，脚本不会安装软件或接入远端。

```sh
# tag 是授权发布方给定的准确版本标签。以下是标签构建接口：
git switch --detach "$tag"
git rev-parse "$tag^{commit}" "$tag^{tree}"
bash scripts/linux/package.sh x86_64 --release "$tag"
bash scripts/linux/package.sh i686 --release "$tag"
```

仅供候选验收时使用 `bash scripts/linux/package.sh x86_64` 或
`bash scripts/linux/package.sh i686`。在 `build/linux-release/<arch>/`
分架构生成；每次从提交的 Git 对象使用全新构建目录，运行完整 CTest、稀疏
输入检查和归档解包后的端到端测试。再执行相同命令，同工具链结果必须逐字节
匹配才算重复打包通过；失败保留本轮构建和诊断目录，不替换既有包。不承诺
不同 GCC、binutils、glibc 修订版本间逐字节一致。

发布前确认标签的内容包括已批准的 Linux 打包代码，且版本与 CLI 一致。不改
既有标签、不把验收包重命名成正式版。Actions 使用准确标签中的验证器对每个
归档解包实跑；发布交验时还应独立核对每包的外置 SHA-256 与源码 commit/tree。
验证器接口如下，供核对 Actions 实际执行的检查：

```bash
python3 scripts/linux/verify-package.py "$archive" "$arch" \
    "$(git rev-parse "$tag^{commit}")" "$(git rev-parse "$tag^{tree}")" release
```

候选独立验收时，把 `release` 换成 `acceptance`，用已知候选提交与树代替标签。
保留每架构的 Linux 环境、工具链、完整 CTest 结果、ELF/动态依赖与 SHA-256
证据。i686 尤其需要在目标用户态实跑；x86_64 上的 IA32 兼容实跑是 ELF32
证据，不等于在实机 i686 CPU 上确认。Windows 编译也不能替代 Linux 验收。
