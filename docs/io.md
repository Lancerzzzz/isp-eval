# W2：`isp_eval_io` 文件适配与清单解析实现说明

本文说明 `src/io` 的实现边界、行为细节、错误映射与测试覆盖。公共契约仍以
[`docs/contract.md`](contract.md) 与 `include/isp_eval/*.h` 为准；本路未修改公共头、
顶层 `CMakeLists.txt`、冻结契约或其他独占目录。

## 1. 目标与文件

`src/io/CMakeLists.txt` 创建静态库 `isp_eval_io`，链接 `isp_eval_core` 并启用
`isp_eval_enable_warnings`（GCC/Clang `-Wall -Wextra -Wpedantic`），实现：

| 文件 | 内容 |
|---|---|
| `src/io/io_util.h` / `io_util.c` | 内部工具：严格十进制 u32 解析、uint64 溢出检查乘加、uint64 十进制格式化（错误信息用） |
| `src/io/manifest.c` | `isp_eval_manifest_load_file`：schema 1 INI 解析、行为/结构校验、行号定位、相对路径解析 |
| `src/io/file_source.c` | `isp_eval_file_source_open` 及 `isp_eval_source_ops`：NV12 双 stride 流式逐帧读取、PPM P6 RGB8 读取、源信息/重置/关闭 |
| `tests/io/` | C11 测试：`test_io_util.h`、`test_manifest.c`、`test_source.c`、`test_pair.c` |

实现与测试只依赖 C 标准库（MinGW 下用 CRT 的 `_fullpath`/`_fseeki64`/`_ftelli64`
做路径规范化和 64 位文件定位，无第三方库、无外部运行依赖、不联网、不写项目外）。

## 2. 清单解析（`isp_eval_manifest_load_file`）

### 2.1 词法与行处理

- UTF-8 文本；支持 `LF` 与 `CRLF`；文件末行可以没有换行符（最后一行仍会被解析）。
- 文件起始的 UTF-8 BOM（`EF BB BF`，仅文件开头）会被跳过；其余位置按 UTF-8 校验。
- 单行内容上限 2048 字节（不含 `\n` / `\r\n`）；超过报清单错误并带行号。
- 拒绝 NUL、除 `\t` 外的 ASCII 控制字符、孤立 `\r`、DEL、C1 控制字符与非法 UTF-8
  序列；`\r` 只允许作为 `\r\n` 的一部分。
- 两端去除空格/`\t`；空行与仅空白行忽略；首个非空白字符为 `#` 的整行是注释。
- `key = value` 按第一个 `=` 切分，两端去空白；值不做引号、转义或行内注释解析
  （值内的 `#`、`=` 与内部空白均按字面保留，尾部空白被去除）。
- 段头 `[name]`；空段名、未以 `]` 结尾、段名内含 `[`/`]` 均报错。
- 固定段名、键名、枚举值大小写敏感且必须为小写；`[roi.<name>]` 的 `<name>` 按
  §2.5 允许 `[A-Za-z0-9_-]` 且区分大小写（例如 `[roi.Wall]` 与 `[roi.wall]`
  是不同 ROI）。未知段、未知键、重复段、重复键均报错。
- 每行解析与跨键校验错误统一返回 `ISP_EVAL_ERR_MANIFEST`，消息格式为
  `line <N>: ...`；缺失必需键报该段段头行，缺失必需段报文件末行（空文件为第 1 行）。
- 成功时 `*out` 填入完整结构；任何失败都将 `*out` 清零（`memset` 为 0），不会把
  部分解析结果或默认成功值留给调用方。
- 参数 `out == NULL` / `path == NULL` / 空路径返回 `ISP_EVAL_ERR_INVALID_ARG`；
  清单文件打不开或读失败返回 `ISP_EVAL_ERR_IO`；内存不足返回
  `ISP_EVAL_ERR_NO_MEMORY`。

### 2.2 段与字段校验

- `[manifest]`（必需，且唯一）：`schema` 必须为十进制 `1`；`provenance` 为
  `real_device|synthetic_selfcheck`；`case_id` 非空、≤63 字节、字符集
  `[A-Za-z0-9_-]`。
- `[case]`（必需，且唯一）：`module` 枚举；`scene` 非空 ≤63 字节；`source_id`、
  `source_frames`、`exposure_group` 非空 ≤127；`arm_a_config`、`arm_b_config`
  非空 ≤255；`switch_confirmed = yes|no`；`start_frame`、`frame_count`、
  `warmup_frames` 必填 u32，`frame_count >= 1`、`warmup_frames <= start_frame`
  （`frame_count=0` 在按键行报错，`warmup_frames` 越界在 `warmup_frames` 行报错）；
  `description` 可选 ≤255（允许空值）。
- 整数只接受纯十进制数字，允许前导零，范围 0..4294967295；负数、`+`、十六进制、
  空值、越界数字（含超长数字串）均按非法整数报错并带行号。
- `[arm_a]`、`[arm_b]`（必需，各唯一）与 `[ref.<kind>]` 的源字段：
  - 通用必填：`path` 非空 ≤1023、`format` 为 `nv12|ppm`、`width>=1`、
    `height>=1`、`frames>=1`。
  - `nv12`：必须出现 `stride_y`、`stride_uv`、`range`、`matrix`；
    `width`/`height` 必须为偶数且隐式 ≥2；`stride_y >= width`；
    `stride_uv >= width` 且为偶数；`range` 为 `limited|full`；`matrix` 只允许
    `bt601|bt709`（`rgb` 报错）。用 uint64 检查
    `frame_bytes = stride_y*height + stride_uv*(height/2)` 与
    `frame_bytes*frames` 不溢出，溢出按清单错误拒绝。
  - `ppm`：禁止出现 `stride_y`、`stride_uv`、`range`、`matrix`（出现即报该键所在
    行的清单错误）；`frames` 必须为 1；`width*3` 不得溢出 u32；载入后自动补全
    `stride_y=width*3`、`stride_uv=0`、`range=full`、`matrix=rgb`。
- `[ref.<kind>]`（可选、每 kind 至多一段）：`kind` 必须是
  `color_chart|full_color|dark|bright|motion|texture`。
  - `valid = no`：必须给非空 `reason`（≤255）；禁止出现任何源键与色卡键；
    载入后 `present=true, valid=false, invalid_reason=reason`，`source` 与
    `chart_*` 保持零值。
  - `valid = yes`：禁止出现 `reason`；必须给完整合法源描述（同臂规则），并补全
    `present=true, valid=true`。
    - `color_chart`：`format` 必须为 `ppm`、`frames=1`；必须给
      `chart_cols>=1`、`chart_rows>=1`、`chart_inset` u32；校验
      `width/chart_cols > 2*chart_inset` 且 `height/chart_rows > 2*chart_inset`
      （与契约一致的整数除法），否则报错。
    - `full_color`：必须 `ppm` 单帧。
    - `dark|bright|motion|texture`：`nv12` 或 `ppm` 按常规源规则，不出现色卡键。
  - 段不存在：`present=false, valid=false`，原因与源字段为 0。
- `[roi.<name>]`：至少一段；`<name>` 非空 ≤63、字符集 `[A-Za-z0-9_-]`、区分大小写
  且唯一；最多 16 段。必填 `x`、`y`、`width`、`height`（u32，宽高 ≥1）、
  `role`（`primary|guard`）。与契约 §2.2 一致，载入器不检查 ROI 是否落在帧内、
  不检查文件是否存在、不检查序列是否超出实际帧数；这些由文件源打开与
  `isp_eval_pair_reader_open` 检出（ROI 越界/缺 primary 等返回 `MISMATCH`，再由
  模块求值器转为 `UNVERIFIED`）。
- `roi_count > 16` 在第 17 个 ROI 段头处报错；缺 ROI 段在文件末尾报错；重复 ROI
  名（区分大小写比较）报重复段错误。

### 2.3 相对路径解析

- 清单路径可以相对当前工作目录。Windows 使用 `_fullpath` 求绝对路径并统一
  分隔符；POSIX 按文件系统逐分量解析清单父目录（包括目录链接后的 `..`），在
  同一父目录打开清单并锚定相对字段。若清单最后一项是符号链接，相对字段仍
  以该链接所在目录为基准，而非链接目标所在目录。本机目录名中的字面反斜杠
  不作为分隔符。
- 每个 `path`（臂与有效参考）若为绝对路径则规范化；否则锚定在清单目录。
  Windows 沿用 `_fullpath`；POSIX 接受清单媒体字段中的反斜杠分隔符，并按
  文件系统语义解析媒体父目录，而不解引用最终媒体文件本身。若媒体父目录
  无法解析，保留原绝对路径的各分量，交由文件源检查；不会消去 `missing/..`
  让本应失败的读取变为成功。载入清单不要求媒体存在。`source.path` 为
  绝对路径，分隔符使用 `/`，且长度必须 `< ISP_EVAL_PATH_MAX`（1024，含 NUL）。
- 因此从任意工作目录打开清单或相对清单路径时，媒体相对路径始终相对清单所在目录。
- `../media/...` 等跨目录相对路径可用；路径过长（原始或解析后）按清单错误报路径
  所在行。

## 3. 文件源（`isp_eval_file_source_open` / ops）

### 3.1 公共行为

- `out_source` 必须非空；成功时 `*out_source` 指向堆分配的 `isp_eval_source` 与
  内部实现，调用方必须用 `isp_eval_source_close()` 释放（释放顺序：关闭
  `FILE*`、释放帧缓冲、释放实现、释放 source 句柄）。
- 失败时 `*out_source` 一律置为 `NULL`，不泄漏已打开的文件/缓冲/句柄。
- `info` 返回的来源信息与源结构一致；`next()` 只有一个帧缓冲（每源峰值约 1 帧
  数据），返回的 `isp_eval_frame_view` 借用该缓冲，下一次 `next()/reset()/close()`
  后失效；帧耗尽返回 `ISP_EVAL_EOF`，之后重复调用仍为 `ISP_EVAL_EOF`。
- `reset()` 把读取位置回到帧 0（对 PPM 是回到光栅起点）并清空帧游标；可重复调用，
  也可在 EOF 后调用。`close(NULL)` 安全；每个成功打开的源只能关闭一次。
- 参数为 NULL/空路径/路径未以 NUL 结尾返回 `INVALID_ARG`；文件打不开、定位或读取
  失败返回 `IO`；规格不合法、文件大小不符、PPM 头/尺寸/分隔符/文件大小不合法、
  读取中途截断返回 `FORMAT`；内存不足返回 `NO_MEMORY`。

### 3.2 NV12 8-bit 双 stride 逐帧读取

- 打开时校验：`width,height` 为偶数且 ≥2、`frames>=1`、`stride_y>=width`、
  `stride_uv>=width` 且为偶数、`range=limited|full`、`matrix=bt601|bt709`；
  用溢出检查计算 `frame_bytes = stride_y*height + stride_uv*(height/2)` 与
  `total = frame_bytes*frames`，任何溢出拒绝。
- 文件无头；打开时检查文件实际大小恰好等于 `total`（少/多一字节都拒绝），且
  帧缓冲只分配 `frame_bytes` 字节；打开成功或 `reset()` 后位于帧 0 偏移 0。
- 每次 `next()` 顺序读取恰好 `frame_bytes` 字节到同一缓冲：
  - `data[0]` 指向 Y 平面，`stride[0]=stride_y`，`height` 行，每行前 `width`
    字节有效，剩余为行填充（保留但不参与像素坐标换算）；
  - `data[1] = data[0] + stride_y*height` 指向 UV 平面，`stride[1]=stride_uv`，
    `height/2` 行，行内 `2*c` 为 U、`2*c+1` 为 V（`c < width/2`），其余为填充；
  - 视图的 `format/width/height/range/matrix` 取自源规格；core 的
    `isp_eval_frame_to_rgb8` / `isp_eval_frame_get_rgb8` 直接按 `stride[0]`/
    `stride[1]` 取样，无需额外拷贝。
- `next()` 在读取未满 `frame_bytes` 时：`ferror` 返回 `IO`，否则返回 `FORMAT`
  （文件在打开后被截断）。
- `reset()` 用 64 位定位回到偏移 0，帧号归零。

### 3.3 PPM P6 RGB8 单帧读取

- 规格校验：`format=ppm`、`width>=1`、`height>=1`、`frames=1`、`width*3` 不溢出
  u32；`stride_y=width*3`、`stride_uv=0`、`range=full`、`matrix=rgb` 由实现补全
  （与清单载入后的值一致；直接手构的最小 PPM spec 也可打开）。
- 文件打开后先在 `0` 偏移解析 P6 头：
  - 首字节必须是 `P6`，其后必须是空白或 `#`（拒绝 `P3`/`P5`/`P60` 等）；
  - `P6` 之后到 `maxval` 之间允许标准空白（空格、`\t`、`\r`、`\n`、`\v`、`\f`）
    与 `#` 到行尾的注释（包括数字后紧跟 `#` 注释）；
  - 三个整数 token 只能是十进制数字，按 u32 检查溢出；文件宽度/高度必须与清单
    一致；`maxval` 必须恰为 `255`；
  - `maxval` 后必须紧跟**恰好一个**空白字节作为分隔符并计入文件头长度；之后不再
    跳过任何字节，直接把下一个字节当作光栅首字节。因此光栅首字节为 `\n` 或空格
    （或 `#`）时原样保留，不会被当成分隔空白吞掉；
  - 文件实际大小必须等于 `header_len + width*height*3`（截断、多出字节、多一个
    空白/换行分隔均拒绝）。
- `next()` 在首次读取时从当前光栅起点读入 `width*height*3` 字节到单帧缓冲，返回
  `format=RGB24`、`data[0]=缓冲`、`data[1]=NULL`、`stride[0]=width*3`、
  `stride[1]=0`、`range=full`、`matrix=rgb` 的视图；再次调用返回 EOF；`reset()`
  定位回 `header_len` 后可重读。
- 参考图（如 `ref.color_chart`、`ref.full_color` 的 PPM，或 `ref.motion` 的 NV12）
  通过同一 `isp_eval_file_source_open(manifest.refs[kind].source, ...)` 打开和
  读取；无效参考（`valid=no`）在清单中 `source` 为空，CLI 不应打开；本路测试
  覆盖了有效参考打开/读取/关闭循环与无效参考的 `isp_eval_ref_available` 原因。

## 4. 测试与构建

`tests/io/CMakeLists.txt` 挂载 4 个 CTest：

| CTest 名 | 可执行 | 覆盖重点 |
|---|---|---|
| `io.manifest` | `isp_eval_io_manifest_test` | 正常 NV12/PPM/全部参考段；无尾换行、CRLF、空白/注释/制表符/内联 `#`；BOM/UTF-8；最大长度与超长字段；缺失/未知/重复段与键；非法整数与 u32 溢出；schema/枚举大小写；NV12 奇偶/stride/溢出；PPM 禁用键/frames/宽度溢出；参考 valid=yes/no 互斥规则、色卡网格边界、reason 规则；ROI 字符集/大小写/上限/越界由载入器放行；路径相对解析、`../`、原始/解析超长；控制字符/NUL/孤立 CR/DEL/非法 UTF-8/行超 2048；清单文件缺失/参数错误与失败清零 |
| `io.source` | `isp_eval_io_source_test` | NV12 双 stride 填充字节、逐帧内容、帧缓冲复用、EOF/reset；PPM 注释头/CRLF/制表符；首像素为 `\n` 与空格；P3/P5/P2、`P60`、maxval≠255、尺寸不符、截断头/光栅、多字节、多个分隔符、非法 token/溢出；NV12/PPM 规格非法与尺寸/帧数/溢出；缺失/截断/多出文件与错帧数；参考 PPM 打开、读取、关闭循环与 `isp_eval_ref_available`；重复开关与失败清理路径 |
| `io.pair` | `isp_eval_io_pair_test` | 清单→文件源→`isp_eval_pair_reader` 全链路：NV12 start=1/frame_count=4/warmup=1 预热与计分帧、绝对帧号与 A/B 像素/UV；PPM 单帧配对；配对重复打开/reset；重复开关循环；越界 ROI、缺 primary ROI、序列越界、A/B range 不一致、switch=no、臂文件缺失的集成错误 |
| `io.pair_from_other_cwd` | `isp_eval_io_pair_test --from-other-cwd`，CTest 工作目录设为 `build/.../tests/io/pair_tmp/elsewhere` | 从不同 cwd 以相对路径 `../cwd_manifest.ini` 打开清单，验证相对媒体路径按清单目录解析为绝对路径并能成功打开/读取文件（不修改进程 cwd，纯 C11 断言） |

临时测试文件写在 `${CMAKE_CURRENT_BINARY_DIR}` 下的各 `*_tmp` 目录（由
`tests/io/CMakeLists.txt` 在配置时创建，全部位于项目 `build/` 内）。

构建/测试命令（本机工具链，未安装/未改全局设置）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
# 等价：scripts\build.ps1 在 build/dev 配置 VS bundled CMake/Ninja +
# CodeBlocks MinGW GCC，执行 cmake --build 与 ctest --output-on-failure
```

历史交付验证（v0.1 基线干净构建）：GNU 8.1.0 / C11 无扩展 / `-Wall -Wextra -Wpedantic`
零告警；`contract_core` 与 `io.manifest`、`io.source`、`io.pair`、
`io.pair_from_other_cwd` 全部通过（`ctest` 5/5；直接运行检查数分别为
`io.manifest` 802、`io.source` 799、`io.pair` 138、`io.pair_from_other_cwd` 15）。

## 5. 联调与已知限制

- 未改动冻结契约/公共头/顶层 CMake；`isp_eval_io` 目标名与目录挂载符合契约 §7。
  CLI 已按契约调用本模块 `isp_eval_manifest_load_file`、`isp_eval_file_source_open`
  打开 A/B 及 `present && valid` 参考并在结束后统一关闭；`isp_eval_report` 用本模块文件源按同帧重开臂文件。
  源打开/配对失败到 `UNVERIFIED` 的文本转换由 CLI/模块求值器按契约完成（本模块只返回
  `IO/FORMAT/...` 与带前缀的配对错误信息）。
- 与契约一致，清单载入器不检查媒体文件是否存在、ROI 是否越界、序列是否越界；
  这些在 `isp_eval_file_source_open` / `isp_eval_pair_reader_open` 检出。
- 解析器不硬编码任何演示样本或内置清单；所有媒体数据均由调用方/测试运行时生成。
- PPM 首版只支持二进制 P6、maxval=255、单帧、无填充光栅；不支持 P3/P5/16-bit。
- 路径解析遵循 §2.3 的各平台规则，不展开环境变量或 `~`。清单父目录无法解析
  或超长时报 I/O 错误；若媒体路径原始值或解析结果超过 `ISP_EVAL_PATH_MAX`，
  按清单错误报所在行号。
- 清单文本按字节比较/截断，不做 Unicode 规范化；`scene`/`source_id` 等允许合法
  UTF-8 与非 ASCII 字符（长度按字节计），`case_id` 与 ROI 名仍限制 ASCII 字符集。
- NV12/PPM 每源只缓存一帧，不会将整个序列读入内存；PPM 在打开时校验大小并分配
  单帧光栅缓冲，首次 `next()` 读取光栅。若打开后外部截断文件，`next()` 返回错误
  而非默认成功。
