# isp-eval 公共契约（contract = 1 / manifest schema = 1）

本文件与 `include/isp_eval/*.h` 共同冻结首批并行开发的接口、数据格式、输入清单、报告输出、目录与目标边界。由 W1 维护；任何一路若发现必须改动公共头/清单字段/输出格式，先向 W1 提出，由 W1 统一更新并升版本号，不得各自修改。当前产品版本为 **0.8.0**（双模块范围见 [P0 接入契约](p0-evaluators.md)；`ISP_EVAL_CONTRACT_VERSION = 1`、图像 schema `1`、trace schema `1` 不变）。§14、§15 保留 v0.6/v0.7 的历史说明。

定位：**评估器，不是 ISP**。文件版比较同源 RAW 经外部 ISP 得到的 OFF（A 臂）/ON（B 臂）两组输出；首版不读取 RAW、不模拟 ISP、不调用设备 SDK、不联网。

---

## 1. 数据格式、平面布局与数值域

首版必须支持两种输入格式，均由 W2 的 `isp_eval_file_source_open` 打开并流式读取。

### 1.1 NV12 8-bit（`format = nv12`）

清单必须显式给出：`path`、`format`、`width`、`height`、`frames`、`stride_y`、`stride_uv`、`range`、`matrix`；**没有任何默认值**，缺任何一个都是清单错误。

- 尺寸/跨度约束：`width >= 2`、`height >= 2` 且都为偶数（4:2:0）；`frames >= 1`；`stride_y >= width`；`stride_uv >= width` 且 `stride_uv % 2 == 0`。
- 量程 `range`：`limited`（Y 16..235、C 16..240，标称）或 `full`（0..255）。
- 矩阵 `matrix`：`bt601` 或 `bt709`（NV12 不允许 `rgb`）。
- 文件布局：无文件头，紧接二进制帧序列；第 k 帧（0-based）从偏移 `k * frame_bytes` 开始，
  `frame_bytes = stride_y * height + stride_uv * (height / 2)`。
  文件必须存在，且大小恰好等于 `frames * frame_bytes`（不能少、不能多；uint64 计算防止溢出）。
- 单帧内平面顺序：
  1. **Y 平面**：`height` 行，每行 `stride_y` 字节；行首 `width` 字节是有效亮度，其余为行填充（内容忽略）。
  2. **UV 平面**：紧接 Y 平面之后，`height/2` 行，每行 `stride_uv` 字节；U、V 交错
     （行内偏移 `2*c` 为 U，`2*c+1` 为 V，`c = 0..width/2-1`），其余为行填充（内容忽略）。
- 坐标：左上角原点，x 向右、y 向下；有效像素 `(x,y)` 的 Y 在 `Y[y*stride_y + x]`，色度取样点
  `(x/2, y/2)`（最近邻，色度位置取偶数亮度样点，不做插值/滤波）。
- 数值域：Y/U/V 为 8-bit 码值；比较指标默认在原始码值域计算（除非模块文档明确写出别的定义）。
- 帧视图所有权：`isp_eval_frame_view` 借用源内部缓冲区；下一次 `next()/reset()/close()` 后失效；
  模块不得释放或修改像素内存；流式读取峰值内存约为每源 1 帧。

### 1.2 PPM P6 RGB8（`format = ppm`）

清单必须显式给出：`path`、`format`、`width`、`height`、`frames`；其中 `frames` 必须为 `1`。
清单中**禁止**出现 `stride_y`、`stride_uv`、`range`、`matrix` 键（出现即清单错误）；W2 载入后把
`source` 结构补全为 `stride_y = width*3`、`stride_uv = 0`、`range = full`、`matrix = rgb`。

- 文件格式：二进制 PPM `P6`。`P6` 之后到 `maxval` 之间允许标准空白/`#` 注释；`width`、`height` 必须与清单一致；`maxval` 必须为 `255`；`maxval` 后恰好一个空白字节作为分隔，随后是 `width*height*3` 字节光栅（R,G,B 顺序，逐行，左上角原点，无填充）。文件大小必须恰好为 `文件头长度 + width*height*3`；拒绝 P3/P5、maxval≠255、尺寸不符、截断或多出字节。
- 数值域：R/G/B 均为 0..255 全范围 8-bit，按 sRGB 编码 RGB 处理（用于显示对照图和颜色类指标）；报告与颜色换算都使用同一假设。`isp_eval_frame_view` 中 `data[1] = NULL`、`stride[1] = 0`、`range = full`、`matrix = rgb`。

### 1.3 色彩换算（core 提供，所有路统一调用）

`isp_eval_frame_to_rgb8` / `isp_eval_frame_get_rgb8` 为唯一冻结换算：

- RGB24 原样复制。
- NV12 按帧自带 range/matrix：限幅 `Y'=(Y-16)*255/219, Cb/Cr=(C-128)*255/224`；全幅 `Y'=Y, Cb/Cr=C-128`；
  `R'=Y'+2(1-Kr)Cr`、`B'=Y'+2(1-Kb)Cb`、`G'=Y'-(2Kb(1-Kb)/Kg)Cb-(2Kr(1-Kr)/Kg)Cr`；
  BT.601：`Kr=0.299, Kb=0.114`；BT.709：`Kr=0.2126, Kb=0.0722`；夹到 0..255 后四舍五入（`+0.5` 截断）。
- 色度最近邻取样 `(px/2, py/2)`，不做色度插值。

### 1.4 序列边界与所有权

- 清单 `[case]` 中 `start_frame`（绝对 0-based，首个比较帧）、`frame_count`（比较帧数，≥1）、
  `warmup_frames`（比较开始前的预热帧数，`<= start_frame`）全部必填、无默认。
- 源文件总帧数必须满足 `start_frame + frame_count <= source.frame_count`；A/B 的格式、宽高、总帧数、`range`、`matrix` 必须完全一致，否则不可比。
- `isp_eval_pair_reader` 迭代绝对帧区间 `[start_frame - warmup_frames, start_frame + frame_count)`：
  前 `warmup_frames` 对标记 `is_warmup = true`（预热状态，不用于计分），随后 `frame_count` 对标记 `is_warmup = false`（计分）。每对视图只在下一次 `isp_eval_pair_reader_next()` 前有效。
- 内存所有权：
  - `isp_eval_manifest`：调用方持有普通结构体（固定数组、无堆），无需释放；由 W2 的 `isp_eval_manifest_load_file` 填充。
  - `isp_eval_source`：W2 在 `isp_eval_file_source_open` 内分配，调用方用 `isp_eval_source_close` 释放；CLI 负责打开/关闭，模块不打开也不关闭源。
  - `isp_eval_frame_view`：借用视图，不拥有内存。
  - `isp_eval_module_result`：调用方栈/堆上分配，固定数组，无堆成员。
  - 报告文件由 W8 写到 `options->output_dir`。

### 1.5 错误处理与“不得默认通过”

- 错误码见 `error.h`：`ISP_EVAL_OK=0`、`INVALID_ARG=1`、`IO=2`、`FORMAT=3`、`MANIFEST=4`、`UNSUPPORTED=5`、`MISSING_INPUT=6`、`MISMATCH=7`、`NO_MEMORY=8`、`NOT_FOUND=9`、`INTERNAL=10`、`EOF=100`（非错误）。
- 函数失败时尽量写 `isp_eval_error`（状态+可读信息）；调用方在调用前 `isp_eval_error_clear`。
- 清单缺失字段、未知键/段、重复键/段、非法枚举、非法尺寸/跨度、超长值、格式相关键用错 → `isp_eval_manifest_load_file` 返回 `ERR_MANIFEST`（信息带行号），`*out` 清零；不默认填空。
- 文件缺失/大小不符/PPM 头非法 → 文件源打开返回 `ERR_IO`/`ERR_FORMAT`。
- 比较不可成立（`switch_confirmed=no`、A/B 不对齐、序列越界、ROI 越界、缺主 ROI）或模块缺必需参考/ROI/格式不适用 → 模块求值器返回 `ISP_EVAL_OK` 且结果为 `UNVERIFIED`+原因；不得丢弃原因，不得当作通过。仅 API 误用、内存/内部故障等硬错误才返回非 OK 错误码。
- 最终判定由 core 的 `isp_eval_module_result_finalize` 按第 4 节规则生成；模块不得自己写“全面改善”。

---

## 2. 输入清单（manifest）—— schema 1

UTF-8 文本，行结束 LF 或 CRLF；单行不超过 2048 字节。空行/仅空白行忽略；首个非空白字符为 `#` 的行为注释。
段头 `[name]`、键值 `key = value`（按第一个 `=` 切分，两端去空白；值不做引号/转义/行内注释解析）。
段名、键名、枚举值**区分大小写且必须为小写**；未知段、未知键、重复段、重复键、缺必需键、非法整数（只允许十进制数字，0..4294967295）、非法枚举、超长字段（超过结构体缓冲区含 NUL）、控制字符 → 清单错误并报行号。相对路径按**清单文件所在目录**解析，载入后 `source.path` 存解析后的绝对路径（使用 `/` 或 `\` 均可，W2 统一规范化；长度须在 `ISP_EVAL_PATH_MAX` 内）。

### 2.1 `[manifest]`（必需）

| 键 | 必填 | 取值 |
|---|---|---|
| `schema` | 是 | `1` |
| `provenance` | 是 | `real_device` \| `synthetic_selfcheck` |
| `case_id` | 是 | 非空，≤63，字符集 `[A-Za-z0-9_-]`，用于报告标识 |

### 2.2 `[case]`（必需）

| 键 | 必填 | 取值与含义 |
|---|---|---|
| `module` | 是 | `3dnr` \| `hdr` \| `wdr` \| `alsc` \| `ccm` \| `demosaic` \| `luma_nr` \| `chroma_nr` \| `sharpness` \| `dpc` \| `despike` \| `obc` \| `lsc` \| `crosstalk` \| `false_color` \| `pfc` \| `color_to_gray` \| `hsv` \| `saturation` \| `contrast_brightness` \| `gamma` \| `adaptive_gamma` \| `color_transform` \| `dehaze` \| `temperature_compensation` |
| `scene` | 是 | 非空 ≤63，场景名（可读字符串） |
| `source_id` | 是 | 非空 ≤127，输入来源标识（数据集/样本/生成器及版本） |
| `source_frames` | 是 | 非空 ≤127，源帧范围/索引引用（可追踪） |
| `exposure_group` | 是 | 非空 ≤127，曝光组描述（如 `single`、`short+long+normal`） |
| `arm_a_config` | 是 | 非空 ≤255，A 臂（OFF/基线）配置差异记录 |
| `arm_b_config` | 是 | 非空 ≤255，B 臂（ON/候选）配置差异记录 |
| `switch_confirmed` | 是 | `yes` \| `no`；`no` 时结果为未验证（`switch_not_confirmed`） |
| `start_frame` | 是 | u32，绝对 0-based 首个比较帧 |
| `frame_count` | 是 | u32 ≥1，比较帧数 |
| `warmup_frames` | 是 | u32，`<= start_frame`，预热帧数 |
| `description` | 否 | ≤255，补充说明 |

新增的可选 P0 `module` 值及其范围见 [P0 接入契约](p0-evaluators.md)：`false_color_chart`、`luma_nr_multiframe`、`chroma_nr_multiframe`。`static_scene_confirmed = yes|no` 仅适用于两个多帧降噪模式，不改变其他清单的字段或判定。

载入器校验 `frame_count >= 1`、`warmup_frames <= start_frame`；不检查源文件是否存在、ROI 是否越界、序列是否超过实际帧数（这些在打开源/`pair_reader_open` 时检出并转为 UNVERIFIED）。

### 2.3 源描述段 `[arm_a]`、`[arm_b]`（必需）及 `[ref.<kind>]` 内嵌源

通用键：

| 键 | 必填 | 说明 |
|---|---|---|
| `path` | 是 | 非空 ≤1023，文件路径 |
| `format` | 是 | `nv12` \| `ppm` |
| `width` | 是 | u32 ≥1 |
| `height` | 是 | u32 ≥1 |
| `frames` | 是 | u32 ≥1；`ppm` 必须为 `1` |
| `stride_y` | nv12 必填 | u32，`>= width` |
| `stride_uv` | nv12 必填 | u32，`>= width` 且偶数 |
| `range` | nv12 必填 | `limited` \| `full` |
| `matrix` | nv12 必填 | `bt601` \| `bt709` |

`ppm` 时后四个键**必须不出现**（清单错误）。nv12 时 `width`、`height` 必须为偶数。

### 2.4 可选参考 `[ref.<kind>]`

`<kind>` ∈ `color_chart`、`full_color`、`dark`、`bright`、`motion`、`texture`（其他为错误）。每段可选存在：

- `valid = no`：必须给 `reason`（非空 ≤255），**禁止**出现源键和色卡键；载入后 `present=true, valid=false, invalid_reason=reason`，CLI 不打开该参考。
- `valid = yes`：必须给完整源描述键，**禁止**给 `reason`；载入后 `present=true, valid=true`。
  - `color_chart`：`format` 必须为 `ppm`、`frames=1`；还必须给 `chart_cols`（≥1）、`chart_rows`（≥1）、`chart_inset`（u32，≥0）；必须满足 `width/chart_cols > 2*chart_inset` 且 `height/chart_rows > 2*chart_inset`（整数除法），保证每个色块采样框非空。
  - `full_color`：`format` 必须为 `ppm`、`frames=1`。
  - `dark`、`bright`、`motion`、`texture`：`nv12` 或 `ppm`，`frames` 相应规则同上（`motion` 用 nv12 可多帧）。
- 段不存在：`present=false, valid=false`，表示未提供。
- 语义约定：`color_chart`=色卡 RGB 参考（W6）；`full_color`=全色参考（W7）；`dark`=暗/短曝参考帧；`bright`=亮/长曝参考帧；`motion`=运动段参考（残影/拖尾检查）；`texture`=纹理/细节参考。缺某参考只阻止依赖它的结论，不阻止别的指标；参考有效性必须由清单显式记录，不能靠猜。
- v0.4 目标参考复用以上原有 kind（不新增字段/枚举/段名）：全帧目标模块复用 `ref.full_color`（PPM 单帧、与臂帧同宽高、作为目标输出参考图），色卡目标模块复用 `ref.color_chart`（PPM 单帧 + `chart_cols/rows/inset` 网格），`adaptive_gamma` 复用 `ref.dark` 与 `ref.bright`（均为 PPM 单帧目标参考），`temperature_compensation` 复用 `ref.full_color`（PPM 单帧目标参考）。v0.4 模块缺少任一必需参考/参考 `valid=no`/未打开/尺寸不符/目标退化时直接 `UNVERIFIED`，不得用 A/B 自身或空数据替代；旧模块对 refs 的语义与旧清单解析行为保持不变。

### 2.5 ROI 段 `[roi.<name>]`（至少一个）

`<name>` 非空 ≤63，字符集 `[A-Za-z0-9_-]`，大小写敏感且在清单内唯一（文件名安全）。必需键：

| 键 | 取值 |
|---|---|
| `x`,`y`,`width`,`height` | u32；`width>=1`、`height>=1`；半开区间 `[x,x+width) × [y,y+height)`，左上角原点 |
| `role` | `primary`（目标指标区域）或 `guard`（副作用/反例检查区域） |

ROI 数量上限 `ISP_EVAL_MAX_ROIS = 16`。ROI 坐标越界、缺 `primary` ROI → `pair_reader_open` 报 `MISMATCH`，模块结果转 `UNVERIFIED`。至少一个 `[roi.*]` 段是清单结构要求（缺省为清单错误）。

### 2.6 完整示例：3DNR（NV12 序列）

```ini
[manifest]
schema = 1
provenance = synthetic_selfcheck
case_id = synthetic_3dnr

[case]
module = 3dnr
scene = dark_shelf
source_id = isp-eval-synth/synthetic_3dnr
source_frames = frames 0-5
exposure_group = single
arm_a_config = 3dnr=off
arm_b_config = 3dnr=on;strength=medium
switch_confirmed = yes
start_frame = 1
frame_count = 4
warmup_frames = 1
description = static wall target and moving text guard

[arm_a]
path = media/off.nv12
format = nv12
width = 64
height = 48
frames = 6
stride_y = 64
stride_uv = 64
range = limited
matrix = bt709

[arm_b]
path = media/on.nv12
format = nv12
width = 64
height = 48
frames = 6
stride_y = 64
stride_uv = 64
range = limited
matrix = bt709

[roi.wall]
x = 0
y = 0
width = 40
height = 48
role = primary

[roi.moving]
x = 40
y = 0
width = 24
height = 48
role = guard
```

### 2.7 完整示例：CCM（PPM 单帧 + 色卡参考 + 无效可选参考）

```ini
[manifest]
schema = 1
provenance = real_device
case_id = ccm_chart_daylight_01

[case]
module = ccm
scene = color_chart
source_id = rawset/chart_daylight_v1
source_frames = raw frame 0
exposure_group = single
arm_a_config = ccm=identity
arm_b_config = ccm=candidate_2026
switch_confirmed = yes
start_frame = 0
frame_count = 1
warmup_frames = 0

[arm_a]
path = data/off.ppm
format = ppm
width = 48
height = 32
frames = 1

[arm_b]
path = data/on.ppm
format = ppm
width = 48
height = 32
frames = 1

[ref.color_chart]
valid = yes
path = data/chart_ref.ppm
format = ppm
width = 48
height = 32
frames = 1
chart_cols = 6
chart_rows = 4
chart_inset = 1

[ref.dark]
valid = no
reason = no short exposure captured for this run

[roi.chart]
x = 0
y = 0
width = 48
height = 32
role = primary
```

---

## 3. 模块最低输入约定与副作用要求

所有模块必须通过 `isp_eval_pair_reader` 流式读取 A/B，并按以下最低约定实现（可支持更多，但缺输入不得通过）。`primary` ROIs 用于目标指标，`guard` ROIs 用于副作用检查；未列出的额外 ROI 可忽略。缺必需 ROI/参考/格式 → `UNVERIFIED`（原因写清缺什么，如 `missing_reference:color_chart`、`missing_roi:center`、`unsupported_format`）。

| 模块（实现者/目标） | A/B 输入最低支持 | 必需 ROI | 必需参考 | 副作用检查（用于判定） |
|---|---|---|---|---|
| 3DNR（W3 / `isp_eval_3dnr`） | NV12 序列，`frame_count >= 2` | ≥1 个 `primary`（静止区域，如 `wall`） | 无 | ≥1 个 `guard`（运动/文字区域，如 `moving`）测拖尾/残影；缺 `guard` 则副作用 `UNMEASURED` |
| HDR（W4 / `isp_eval_hdrwdr`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；可选 `ref.dark`/`ref.bright` 短/长曝参考 | 必须有名为 `bright` 与 `dark` 的 `primary` ROI | 无（`ref.dark`/`ref.bright`/`ref.motion` 可选辅助） | 必须实际测一项（如重影/高光溢出/暗区噪声）；缺信息无法测 → `UNMEASURED` |
| WDR（W4 / `isp_eval_hdrwdr`） | NV12 单帧 | 必须有名为 `dark` 与 `bright` 的 `primary` ROI；可选 `guard`（如 `halo`） | 无 | 必须实际测一项（如光晕/高光损失/噪声）；否则 `UNMEASURED` |
| ALSC（W5 / `isp_eval_alsc`） | NV12 或 PPM 单帧 | 必须同时有名为 `center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br` 的 `primary` ROI | 无 | 从角/中心 ROI 测偏色/噪声；缺 ROI 或无法测 → `UNMEASURED` |
| CCM（W6 / `isp_eval_ccm`） | NV12 或 PPM 单帧 | 必须有名为 `chart` 的 `primary` ROI（臂帧上的色卡外接框） | 必须有 `valid=yes` 的 `ref.color_chart`（PPM 单帧 + 网格/内缩） | 从中性块/裁切等测灰偏或截断；缺参考直接 `UNVERIFIED` |
| Demosaic（W7 / `isp_eval_demosaic`） | PPM 单帧 | ≥1 个 `primary`（目标假色区域，如 `edges`） | 必须有 `valid=yes` 的 `ref.full_color`（PPM 单帧） | ≥1 个 `guard`（细线/清晰度区域，如 `fine_lines`）测清晰度损失；缺 `guard` 则副作用 `UNMEASURED` |
| luma_nr（下一批 / `isp_eval_luma_nr`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；未实现多帧时收到多帧返回 `UNVERIFIED` | ≥1 个 `primary`（亮度平坦/暗部目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（纹理/文字保留区）测细节损失；缺 `guard` 则副作用 `UNMEASURED` |
| chroma_nr（下一批 / `isp_eval_chroma_nr`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；未实现多帧时收到多帧返回 `UNVERIFIED` | ≥1 个 `primary`（色度平坦/灰墙目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（彩色边缘/细节区）测串色/彩边；缺 `guard` 则副作用 `UNMEASURED` |
| sharpness（下一批 / `isp_eval_sharpness`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；未实现多帧时收到多帧返回 `UNVERIFIED` | ≥1 个 `primary`（文字/斜边目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（平坦/噪声或易产生白边区域）测白边/噪声放大；缺 `guard` 则副作用 `UNMEASURED` |
| dpc（下一批 / `isp_eval_dpc`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；未实现多帧时收到多帧返回 `UNVERIFIED` | ≥1 个 `primary`（坏点/坏点簇目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（真实小亮点/细线保留区）测误伤；缺 `guard` 则副作用 `UNMEASURED` |
| despike（下一批 / `isp_eval_despike`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；未实现多帧时收到多帧返回 `UNVERIFIED` | ≥1 个 `primary`（脉冲噪点目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（真实小亮点/纹理保留区）测误伤；缺 `guard` 则副作用 `UNMEASURED` |
| obc（v0.3 接口 / `isp_eval_obc`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域，不能认证 RAW 内部 OBC/P1 | ≥1 个 `primary`（暗部/黑位目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（亮部/纹理保留区）测压暗、裁切与偏色；缺 `guard` 则副作用 `UNMEASURED` |
| lsc（v0.3 接口 / `isp_eval_lsc`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域，不能认证 RAW 内部 LSC 网格/通道标定 | 必须同时有名为 `center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br` 的 5 个 `primary` ROI（沿用 ALSC）；缺任一 → `missing_roi:<name>` | 无（不要求 `ref.*`） | **复用上述 5 个 `primary` ROI** 测中心压暗、高光截断、过补偿、角部色偏与角部空间噪声；额外 `guard`/其它 ROI 只由 pair reader 做越界校验、不参与 LSC 计分，且不要求提供 `guard` |
| crosstalk（v0.3 接口 / `isp_eval_crosstalk`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域，不能认证 RAW 内部串扰校正 | ≥1 个 `primary`（高频格纹/串扰伪影目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（真实纹理/细线保留区）测纹理抹除；缺 `guard` 则副作用 `UNMEASURED` |
| false_color（v0.3 接口 / `isp_eval_false_color`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域，不能认证 RAW 内部去伪彩模块 | ≥1 个 `primary`（假彩/彩边目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（真彩/细纹保留区）测真彩丢失；缺 `guard` 则副作用 `UNMEASURED` |
| pfc（v0.3 接口 / `isp_eval_pfc`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域，不能认证 RAW 内部 PFC 阈值/相位 | ≥1 个 `primary`（紫边/高反差边缘目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（真实紫色物体/边缘保留区）测褪色与细节损失；缺 `guard` 则副作用 `UNMEASURED` |
| color_to_gray（v0.4 / `isp_eval_color_to_gray`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域 | 必须有名为 `color_bars` 的 `primary` 与名为 `gray_steps` 的 `guard` | 必须有 `valid=yes` 的 `ref.full_color`（PPM 单帧目标中性灰输出参考，同宽高） | 以目标参考衡量去色后中性/灰阶误差，禁止把盲目去色/压暗当改善；guard 查灰阶保留/裁切/偏色；缺 target 直接 `UNVERIFIED` |
| hsv（v0.4 / `isp_eval_hsv`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域 | 必须有名为 `color_chart` 的 `primary` 与名为 `neutral_guard` 的 `guard` | 必须有 `valid=yes` 的 `ref.color_chart`（PPM 单帧目标色卡 + 网格/内缩） | 在各色块上按目标色卡比较 H/S/V 距离（色相环形），盲调色相/饱和度不算改善；guard 查中性块/裁切/串色 |
| saturation（v0.4 / `isp_eval_saturation`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域 | 必须有名为 `color_patches` 的 `primary` 与名为 `neutral_guard` 的 `guard` | 必须有 `valid=yes` 的 `ref.color_chart`（PPM 单帧目标色卡 + 网格/内缩，定义各色块目标饱和度） | 目标彩度距离下降才算改善，单纯提高饱和度/过饱和不算；guard 查中性灰/肤色/增益裁切 |
| contrast_brightness（v0.4 / `isp_eval_contrast_brightness`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域 | 必须有名为 `tone_steps` 的 `primary` 与名为 `detail_guard` 的 `guard` | 必须有 `valid=yes` 的 `ref.full_color`（PPM 单帧目标对比度/亮度/明度映射参考，同宽高） | 按目标灰阶映射比较亮度/对比度/明度误差，盲目提亮/拉对比不算改善；guard 查裁切/细节/色偏 |
| gamma（v0.4 / `isp_eval_gamma`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域 | 必须有名为 `gray_ramp` 的 `primary` 与名为 `color_guard` 的 `guard` | 必须有 `valid=yes` 的 `ref.full_color`（PPM 单帧目标 Gamma 映射参考，同宽高） | 以目标曲线/码值误差衡量 Gamma 符合度；guard 查断层/色偏/黑白裁切；缺有效斜坡目标 `UNVERIFIED` |
| adaptive_gamma（v0.4 / `isp_eval_adaptive_gamma`） | NV12 时序 `frame_count>=2`（`warmup_frames` 允许），场景明暗状态变化；仅输出域离线时序 | 必须有名为 `scene_target` 的 `primary` 与名为 `flicker_guard` 的 `guard` | 必须同时有 `valid=yes` 的 `ref.dark` 与 `ref.bright`（均 PPM 单帧目标参考，同宽高，非退化且可区分） | 按像素亮度状态匹配暗/亮目标参考，B 更接近目标且不产生额外抽动/闪烁；单帧、缺任一目标或场景未触发→`UNVERIFIED`；不做设备闭环 |
| color_transform（v0.4 / `isp_eval_color_transform`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域 | 必须有名为 `color_bars` 的 `primary` 与名为 `range_guard` 的 `guard` | 必须有 `valid=yes` 的 `ref.full_color`（PPM 单帧目标 RGB8 输出参考，同宽高） | 对照目标输出检查 R2Y/COLORTRANS 矩阵、UV 顺序、范围、黑白位码值误差；guard 查 range/黑白位/中性偏色 |
| dehaze（v0.4 / `isp_eval_dehaze`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域 | 必须有名为 `haze_region` 的 `primary` 与名为 `detail_guard` 的 `guard` | 必须有 `valid=yes` 的 `ref.full_color`（PPM 单帧无雾目标参考，同宽高） | 对照无雾目标参考衡量对比/层次/颜色误差下降；盲目提对比/饱和/提亮不算改善；guard 查光晕/过增强/裁切/噪声 |
| temperature_compensation（v0.4 / `isp_eval_temperature_compensation`） | NV12 时序 `frame_count>=2`（冷→热顺序，`warmup_frames` 允许），源帧序/曝光组仅作追溯文本；仅输出域离线时序 | 必须有名为 `scene_target` 的 `primary` 与名为 `color_guard` 的 `guard` | 必须有 `valid=yes` 的 `ref.full_color`（PPM 单帧稳定目标参考，同宽高） | 比较冷/热帧间漂移与对目标参考误差是否缩小；不得把温度码当摄氏度或声称设备闭环；缺可测漂移/目标→`UNVERIFIED` |

公共约束：

- 唯一最终结论规则见第 4 节：**目标有改善但副作用未测 → `UNVERIFIED`（原因 `side_effect_not_measured`），绝不允许写 `improved`/全面改善**。
- 每个模块至少 1 个 `TARGET` 指标；可添加 `SIDE_EFFECT` 指标（数值也要写 A/B、单位、方向、有效性及原因）。每项结果必须有**一项明显副作用**：`side_effect_status`（`unmeasured`/`clean`/`cost`）与 `side_effect_note`（说明检查了什么/为何未测）。
- 指标数值必须有限；无效指标必须写 `invalid_reason`（如 `missing_reference:color_chart`、`missing_roi:center`、`ab_mismatch:...`、`scene_not_triggered` 等）；不得用占位常数、复制帧或硬编码“改善”。
- 相同输入 A/B（A 与自身对照）必须得到 `no_significant_change`（或目标无变化且无副作用代价），不得判为改善。
- 阈值/显著性规则由各模块在自己的 `docs/<stream>.md` 中写清（不使用未说明的调参）；不得按结果挑帧；关侧为 0 时只报绝对差，不报百分比（CSV 只输出绝对差 `b-a`）。
- 首版单帧模块（HDR/WDR/ALSC/CCM/Demosaic）最低支持 `frame_count=1, warmup_frames=0`；若收到多帧且未实现可返回 `UNVERIFIED`（原因说明）。“场景未触发”由模块在原因文本中说明（如 `scene_not_triggered`），结论类别仍只使用五类。
- 下一批五模块（`luma_nr`/`chroma_nr`/`sharpness`/`dpc`/`despike`）只使用既有 `primary`/`guard` 两类 ROI，不新增清单字段、参考类型或报告字段；最低支持单帧 NV12，缺 `guard` 时副作用为 `UNMEASURED`（不得写 `clean`，目标改善最终由 `finalize` 判 `UNVERIFIED`）。非 NV12、不支持的多帧、缺有效 ROI/开关未确认/A-B 不匹配或无法得到有限有效指标时必须明确 `UNVERIFIED`+原因；不得使用空实现、占位常数、复制帧或硬编码成功。
- v0.3 五模块（`obc`/`lsc`/`crosstalk`/`false_color`/`pfc`）同样只使用 schema 1 单帧 NV12 的 `primary`/`guard` 两类 ROI，不新增清单字段、参考类型或报告字段；其中 **LSC 沿用 ALSC 的 5 个具名 `primary` ROI**（`center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br`），保护检查复用这 5 个区域，额外 `guard` 非必需且不参与计分；**功能仅限输出域（输出帧可观测现象），不能认证 RAW 内部处理/寄存器/标定**。未提供的模块库必须在构建/CLI 中保持缺失与明确的不可用错误（退出 3、不写报告），不得把未提供模块当成功，不得使用空实现或占位结果；收到多帧/非 NV12/缺有效 ROI/开关未确认/A-B 不匹配时明确 `UNVERIFIED`+原因。
- v0.4 九模块（`color_to_gray`/`hsv`/`saturation`/`contrast_brightness`/`gamma`/`adaptive_gamma`/`color_transform`/`dehaze`/`temperature_compensation`）保持 `ISP_EVAL_CONTRACT_VERSION = 1` 与清单 schema `1` 不变，不新增清单键、参考 kind、ROI role 或报告字段；必需目标参考复用既有 `ref.full_color`/`ref.color_chart`/`ref.dark`/`ref.bright` 字段，缺失/无效/退化目标及缺 ROI/格式不符/证据不足一律 `UNVERIFIED`+原因，不得默认通过、伪造成功或盲调增强算改善；旧清单与旧模块行为不变。九模块实现均已合入各自独占目录（若局部裁剪缺少可选库，CLI 仍明确报不可用并退出 3、不写报告）。

CCM 色卡采样冻结约定（W6 实现）：把 `ref.color_chart` 整图与臂帧的 `chart` ROI 各自按 `chart_cols × chart_rows` 网格划分，格子边界 `x0 = col*W/cols`、`x1 = (col+1)*W/cols`（`y` 同理）；每格采样框为 `[x0+inset, x1-inset) × [y0+inset, y1-inset)`；块值取采样框内 RGB 均值；参考与输出对应格子比较（ΔE00 等定义由 W6 文档冻结，缺可靠色卡参考时不得宣称绝对色准）。

---

## 4. 结果模型、五类结论与指标域

### 4.1 结构

- 指标 `isp_eval_metric_result`：`id`、`label`、`role`（`target`/`side_effect`）、`direction`（`higher_is_better`/`lower_is_better`/`none`）、`unit`、`valid`、`a_value`、`b_value`、`invalid_reason`。绝对变化 `delta = b - a`（`isp_eval_metric_delta`；无效指标返回 0，调用方须判 `valid`）。
- 模块结果 `isp_eval_module_result`：`module`、最多 16 个指标、`target_outcome`（`inconclusive`/`improved`/`no_significant_change`/`worse`）、`side_effect_status`（`unmeasured`/`clean`/`cost`）、`side_effect_note`、`verdict`、`verdict_reason`。
- `isp_eval_module_result_add_metric` 追加一个零初始化的指标项；`isp_eval_metric_set_valid/invalid`；`isp_eval_module_result_set_side_effect`；`isp_eval_module_result_set_unverified`；模块返回前必须调用 `isp_eval_module_result_finalize`。

### 4.2 `finalize` 冻结判定规则

1. 输入校验（API 误用返回 `ISP_EVAL_ERR_INVALID_ARG`）：模块已知、指标数量不超限、每个指标 id/label/unit 非空、role/direction 合法；有效指标 A/B 必须有限；无效指标必须有 `invalid_reason`；`side_effect_status=clean|cost` 时 `side_effect_note` 必须非空（`unmeasured` 且空时补 `not_measured`）。
2. 若没有 `TARGET` 指标 → `unverified`（原因 `no_target_metric`，若已有显式原因则保留）。
3. 若任一 `TARGET` 指标无效 → `unverified`（保留显式原因；否则 `target_metric_invalid: <id>: <reason>`），`target_outcome` 置 `inconclusive`。
4. 若 `target_outcome = inconclusive` → `unverified`（保留显式原因，否则 `target_outcome_inconclusive`）。
5. 其余按表判定（`verdict_reason` 为冻结的机器可读原因）：

| target_outcome | side_effect | verdict | verdict_reason |
|---|---|---|---|
| `worse` | 任意 | `worse` | `target_outcome_worse` |
| `no_significant_change` | `clean` / `unmeasured` | `no_significant_change` | `target_no_significant_change` |
| `no_significant_change` | `cost` | `worse` | `side_effect_cost_without_target_improvement` |
| `improved` | `clean` | `improved` | `target_improved` |
| `improved` | `cost` | `improved_with_cost` | `target_improved_with_side_effect_cost` |
| `improved` | `unmeasured` | `unverified` | `side_effect_not_measured` |

五类结论与中文含义：`improved`=有改善；`no_significant_change`=无明显变化；`improved_with_cost`=改善但有代价；`worse`=变差；`unverified`=未验证（必须带原因）。对比失效或副作用未测不得输出“全面改善”（上表已保证）。

---

## 5. 公共 API 冻结摘要（以 `include/isp_eval/*.h` 为准）

头文件（W1 独占，所有路只读 include，不改签名/结构体/枚举）：

- `isp_eval.h`：总入口；`ISP_EVAL_CONTRACT_VERSION 1`、`ISP_EVAL_VERSION_STRING "0.8.0"`。
- `types.h`：所有枚举/常量/`isp_eval_roi`/`isp_eval_frame_view`/`isp_eval_source_info`/`isp_eval_source_spec`/`isp_eval_ref_spec`/`isp_eval_manifest`；枚举 token 与 `from_name` 解析函数（W2/报告共用，保证 token 唯一来源）。
- `error.h`：`isp_eval_status`、`isp_eval_error`、`isp_eval_status_name`、`isp_eval_error_clear/set`。
- `frame.h`：`isp_eval_frame_validate`、`isp_eval_frame_to_rgb8`、`isp_eval_frame_get_rgb8`。
- `roi.h`：`isp_eval_roi_validate`、`isp_eval_manifest_find_roi`、`isp_eval_manifest_count_rois`。
- `manifest.h`：`isp_eval_manifest_load_file(const char *path, isp_eval_manifest *out, isp_eval_error *err)`（W2 实现）。
- `source.h`：`isp_eval_source` + ops 虚表、`isp_eval_source_get_info/reset/next/close`（core 实现包装）、`isp_eval_file_source_open(spec, &source, err)`（W2 实现）。
- `metric.h`：结果结构与 `init/add_metric/metric_set_valid/metric_set_invalid/set_unverified/set_side_effect/finalize/metric_delta` 及各名称函数。
- `analysis.h`：`isp_eval_eval_input`（manifest + arm_a/arm_b + refs[6]）、`isp_eval_pair_frame`、`isp_eval_pair_reader`、`isp_eval_pair_reader_open/next`、`isp_eval_ref_available`；六个求值器入口：
  - `isp_eval_eval_3dnr`（W3）
  - `isp_eval_eval_hdr`、`isp_eval_eval_wdr`（W4）
  - `isp_eval_eval_alsc`（W5）
  - `isp_eval_eval_ccm`（W6）
  - `isp_eval_eval_demosaic`（W7）
  - v0.2 兼容追加（接口已冻结，库由各自目录提供）：`isp_eval_eval_luma_nr`、`isp_eval_eval_chroma_nr`、`isp_eval_eval_sharpness`、`isp_eval_eval_dpc`、`isp_eval_eval_despike`（签名与上面完全相同，分别对应 `ISP_EVAL_MODULE_LUMA_NR` 等枚举值）
  - v0.3 兼容追加（接口已冻结并已合入各目录实现；若可选目录缺失时 CLI 仍诚实报不可用）：`isp_eval_eval_obc`、`isp_eval_eval_lsc`、`isp_eval_eval_crosstalk`、`isp_eval_eval_false_color`、`isp_eval_eval_pfc`（签名与上面完全相同，分别对应 `ISP_EVAL_MODULE_OBC` 等枚举值 12–16）
- v0.4 兼容追加（接口已冻结，九模块实现、27 例目标参考生成器与独立 QA 均已合入；若局部裁剪/缺少可选库，CLI 仍明确报不可用并退出 3、不写报告）：`isp_eval_eval_color_to_gray`、`isp_eval_eval_hsv`、`isp_eval_eval_saturation`、`isp_eval_eval_contrast_brightness`、`isp_eval_eval_gamma`、`isp_eval_eval_adaptive_gamma`、`isp_eval_eval_color_transform`、`isp_eval_eval_dehaze`、`isp_eval_eval_temperature_compensation`（签名与上面完全相同，对应 `ISP_EVAL_MODULE_COLOR_TO_GRAY` 等枚举值 17–25）
- `report.h`：`isp_eval_report_options`（`output_dir`、`crop_frame_offset`）、`isp_eval_report_write(manifest, result, options, evaluator_version, err)`（W8 实现）。
- `html_report.h`（v0.6 兼容追加，已包含进 `isp_eval.h`）：离线视觉报告模型/资源上限/模型辅助函数、呈现层 `isp_eval_html_render/free/write_file`、解析流 `isp_eval_html_parse_directory`、图像嵌入流 `isp_eval_html_load_crop_images`（见 §14 与 `docs/html_report.md`）。

`pair_reader_open` 统一校验并拒绝：缺 manifest/arm 源、`switch_confirmed=no`、源信息不合法、A/B 格式/宽高/帧数/range/matrix 不一致、`frame_count=0`、`warmup_frames>start_frame`、序列越界、无 ROI、ROI 越界、无 `primary` ROI；错误信息用 `ab_mismatch:`、`sequence_out_of_range:`、`invalid_roi:`、`switch_not_confirmed`、`missing_primary_roi` 等前缀。求值器把这些失败转成 `UNVERIFIED`（把 `err.message` 写入原因），不返回通过。

`isp_eval_ref_available(input, kind, reason, size)` 返回不可用原因：`missing_reference:<kind>` / `invalid_reference:<kind>:<reason>` / `reference_not_opened:<kind>`。参考源由 CLI 打开（PPM 单帧先 `reset` 再 `next`）；模块读参考用 source 包装函数，不拥有/不关闭。

`isp_eval_report_write` 由 W8 实现，内部通过 W2 的文件源重新打开臂文件取同帧；`evaluator_version` 必填非空。

---

## 6. 报告输出契约（W8）

`output_dir` 必填、非空；W8 创建 `output_dir` 与 `crops/`（父目录须已存在）。`crop_frame_offset` 必须 `< manifest->frame_count`，否则 `INVALID_ARG`。`evaluator_version` 必填非空。

### 6.1 `summary.txt`（UTF-8、`\n` 换行、无时间戳，保证可复现）

前 18 行为冻结键值行（顺序固定；值直接取 manifest/result/options）：

```
case_id: <case_id>
module: <module token>
scene: <scene>
provenance: <real_device|synthetic_selfcheck>
data_note: <见下>
source_id: <source_id>
source_frames: <source_frames>
exposure_group: <exposure_group>
arm_a_config: <arm_a_config>
arm_b_config: <arm_b_config>
switch_confirmed: <yes|no>
evaluator_version: <evaluator_version>
contract_version: 1
verdict: <unverified|improved|no_significant_change|improved_with_cost|worse>
verdict_reason: <verdict_reason>
side_effect: <unmeasured|clean|cost>
side_effect_note: <side_effect_note>
crop_frame_offset: <n>
```

`data_note` 冻结文本：
- `real_device`：`real device ISP output comparison`
- `synthetic_selfcheck`：`synthetic self-check only; does not validate a real ISP or real-device image quality`

之后依次：

```
metrics:
metric: <id> | <label> | role=<target|side_effect> | direction=<higher_is_better|lower_is_better|none> | unit=<unit> | a=<%.6g 或 n/a> | b=<%.6g 或 n/a> | delta=<%.6g 或 n/a> | valid=<true|false> | reason=<invalid_reason 或 ->
crops:
```

`crops:` 后：若成功生成局部图，每个 ROI 一行：

```
crop: <roi_name> off=crops/<roi_name>_off.ppm on=crops/<roi_name>_on.ppm ab=crops/<roi_name>_ab.ppm diff=crops/<roi_name>_diff.ppm
```

若局部图不可生成（源打不开/读取失败/图不对齐等），写一行 `crop_error: <reason>`；**`summary.txt` 与 `metrics.csv` 仍必须写出并返回 `ISP_EVAL_OK`**。可在末尾追加以 `note:` 开头的补充行，但不得改变上述冻结行含义。

### 6.2 `metrics.csv`（UTF-8、无 BOM、`\n` 换行、小数点为 `.`）

表头固定：

```
module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason
```

每个指标一行（顺序同 `result->metrics`）；`module` 为模块 token；数值用 `%.6g`；`delta = b - a`；有效指标 `a_value/b_value/delta` 填数值、`valid=true`、`invalid_reason` 为空；无效指标三个数值列为空、`valid=false`、`invalid_reason` 填原因。文本字段按 RFC4180 规则：含逗号/双引号/CR/LF 时加双引号并把内部双引号写成两个；其余原样。**不输出百分比列**（关侧为 0 时不得报百分比）。

### 6.3 同帧局部图（PPM P6）

取绝对帧 `manifest->start_frame + options->crop_frame_offset`（A/B 同帧），对 manifest 中每个 ROI（含 primary 与 guard）用 core 的 `isp_eval_frame_to_rgb8` 转成 RGB8 后输出：

- `crops/<roi>_off.ppm`：A 臂 ROI 的 `width × height` RGB。
- `crops/<roi>_on.ppm`：B 臂同 ROI RGB。
- `crops/<roi>_ab.ppm`：并排图，宽 `2*width + 4`、高 `height`；左 OFF、右 ON，中间 4 像素宽竖条填 `(128,128,128)`。
- `crops/<roi>_diff.ppm`：差异图，同 ROI 尺寸，每通道 `|A - B|`（0..255，不放大）。
- PPM 头固定 `P6\n<w> <h>\n255\n` 后接二进制 RGB；两臂使用同一显示换算（NV12 各自按自身 range/matrix，A/B 必须已在清单层一致）。

---

## 7. 构建、目标名、独立测试挂载与独占路径

### 7.1 构建约定

- C11（`CMAKE_C_STANDARD 11`、`C_STANDARD_REQUIRED ON`、`C_EXTENSIONS OFF`），零额外运行时依赖（仅标准 C 库；core 不调用 libm；MinGW 下 `-static` 链接；不使用第三方库、不联网、不下载）。
- CMake ≥3.16 + CTest；C11 编译器（如 MinGW-w64 GCC）与 Ninja 或 MinGW Makefiles；当前基线实测工具链见 README，构建脚本不要求工具预先在系统 PATH 中安装，也不修改全局配置。
- 顶层 `CMakeLists.txt` 归 W1 独占。它按固定列表自动 `add_subdirectory` 仅当目录内已有 `CMakeLists.txt`（所以各路可独立落盘并合入构建，无需改顶层）：

```
src/core  src/io
src/3dnr  src/hdrwdr  src/alsc  src/ccm  src/demosaic  src/luma_nr  src/chroma_nr  src/sharpness  src/dpc  src/despike
src/obc  src/lsc  src/crosstalk  src/false_color  src/pfc
src/color_to_gray  src/hsv  src/saturation  src/contrast_brightness  src/gamma  src/adaptive_gamma  src/color_transform  src/dehaze  src/temperature_compensation
src/trace_<token>（15 族，见 §13.6）  src/trace_io
src/report  src/html_report  src/html_parse  src/html_image  src/cli
tools/synth
tools/synth_detail
tools/synth_optics
tools/synth_render
tools/synth_trace
tests/contract  tests/cli  tests/io
tests/3dnr  tests/hdrwdr  tests/alsc  tests/ccm  tests/demosaic  tests/luma_nr  tests/chroma_nr  tests/sharpness  tests/dpc  tests/despike
tests/obc  tests/lsc  tests/crosstalk  tests/false_color  tests/pfc
tests/color_to_gray  tests/hsv  tests/saturation  tests/contrast_brightness  tests/gamma  tests/adaptive_gamma  tests/color_transform  tests/dehaze  tests/temperature_compensation
tests/trace_<token>（15 族）  tests/trace_io
tests/report  tests/html_report  tests/html_parse  tests/html_image  tests/synth  tests/synth_detail  tests/synth_optics  tests/synth_render  tests/synth_trace
tests/qa  tests/qa_optics  tests/qa_render  tests/qa_trace  tests/html_qa
```

模块目录列表由顶层单一 `ISP_EVAL_MODULE_STREAMS` 表驱动；`tools/synth_detail`、`tests/synth_detail` 是 v0.2 新样本工具的独立可选目录；`tools/synth_optics`、`tests/synth_optics`、`tests/qa_optics` 是 v0.3 独立可选目录（已合入 16 例样本与 QA optics 验收）；`tools/synth_render`、`tests/synth_render`、`tests/qa_render` 是 v0.4 独立可选目录（已合入 27 例样本与 QA render 验收）；v0.5 trace 的 `src/trace_<token>`/`tests/trace_<token>`、`src/trace_io`/`tests/trace_io`、`tools/synth_trace`/`tests/synth_trace`、`tests/qa_trace` 见 §13.6；v0.6 HTML 报告的 `src/html_report`（呈现层）、`src/html_parse`、`src/html_image`、`tests/html_report`、`tests/html_parse`、`tests/html_image`、`tests/html_qa` 见 §14。仅当目录内已有 `CMakeLists.txt` 才 `add_subdirectory`，所以可选模块/工具/QA 目录缺失时不会破坏已有模块和公共测试。`src/cli/CMakeLists.txt` 复用同一张表逐个检测 `isp_eval_<id>` 目标，找不到时定义 `ISP_EVAL_CLI_HAVE_<ID>=0` 并走诚实的不可用错误分支（不写报告、不影响其他模块）；`report` 子命令同样在构建期探测 `isp_eval_html_report`/`parse`/`image` 目标。

- 编译告警：顶层提供 `isp_eval_enable_warnings(<target>)`（GCC/Clang `-Wall -Wextra -Wpedantic`，MSVC `/W4`）；所有库/可执行目标都应调用，保持零告警。
- include 路径由 `isp_eval_core` 以 `PUBLIC` 方式暴露 `${PROJECT_SOURCE_DIR}/include`；目标链接 `isp_eval_core` 即可 `#include "isp_eval/isp_eval.h"`。
- 构建/临时文件一律留在项目内（`build/` 已 gitignore；`scripts/build.ps1` 把进程级 `TMP/TEMP` 指到 `build/<dir>/tmp`）。

### 7.2 目标名与链接关系

| 目标 | 类型 | 负责人 | 说明 |
|---|---|---|---|
| `isp_eval_core` | STATIC（已存在） | W1 | 公共类型/校验/RGB 换算/结果判定/源包装/pair reader/ref 检查 |
| `isp_eval_io` | STATIC | W2 | `isp_eval_manifest_load_file`、`isp_eval_file_source_open`（NV12/PPM 流式） |
| `isp_eval_3dnr` | STATIC | W3 | `isp_eval_eval_3dnr` |
| `isp_eval_hdrwdr` | STATIC | W4 | `isp_eval_eval_hdr`、`isp_eval_eval_wdr` |
| `isp_eval_alsc` | STATIC | W5 | `isp_eval_eval_alsc` |
| `isp_eval_ccm` | STATIC | W6 | `isp_eval_eval_ccm` |
| `isp_eval_demosaic` | STATIC | W7 | `isp_eval_eval_demosaic` |
| `isp_eval_luma_nr` | STATIC（v0.2） | v0.2 `luma_nr` | `isp_eval_eval_luma_nr`；目录缺失时 CLI 诚实报不可用，不影响其他模块 |
| `isp_eval_chroma_nr` | STATIC（v0.2） | v0.2 `chroma_nr` | `isp_eval_eval_chroma_nr` |
| `isp_eval_sharpness` | STATIC（v0.2） | v0.2 `sharpness` | `isp_eval_eval_sharpness` |
| `isp_eval_dpc` | STATIC（v0.2） | v0.2 `dpc` | `isp_eval_eval_dpc` |
| `isp_eval_despike` | STATIC（v0.2） | v0.2 `despike` | `isp_eval_eval_despike` |
| `isp_eval_report` | STATIC | W8 | `isp_eval_report_write`；需要 `isp_eval_core` + `isp_eval_io`（W8 CMake 可在 `TARGET isp_eval_io` 存在时 `target_link_libraries(... PUBLIC isp_eval_io)`，最终 CLI 会链接全套） |
| `isp_eval_synth` | EXECUTABLE | W9 | 合成演示样本生成器（见 §8） |
| `isp_eval_synth_detail` | EXECUTABLE（v0.2，可选发现） | v0.2 新样本工具 | `tools/synth_detail/`、`tests/synth_detail/`；独立 15 例新样本工具，目标缺失时自动跳过，原 `isp_eval_synth` 19 例冻结不变 |
| `isp_eval_obc` | STATIC（v0.3，可选） | v0.3 `obc` | `isp_eval_eval_obc`；接口由公共层冻结，实现由独占 `src/obc/**` 提供；缺失时 CLI 报不可用 |
| `isp_eval_lsc` | STATIC（v0.3，可选） | v0.3 `lsc` | `isp_eval_eval_lsc` |
| `isp_eval_crosstalk` | STATIC（v0.3，可选） | v0.3 `crosstalk` | `isp_eval_eval_crosstalk` |
| `isp_eval_false_color` | STATIC（v0.3，可选） | v0.3 `false_color` | `isp_eval_eval_false_color` |
| `isp_eval_pfc` | STATIC（v0.3，可选） | v0.3 `pfc` | `isp_eval_eval_pfc` |
| `isp_eval_color_to_gray` | STATIC（v0.4，可选） | v0.4 `color_to_gray` | `isp_eval_eval_color_to_gray`；缺失时 CLI 诚实报不可用 |
| `isp_eval_hsv` | STATIC（v0.4，可选） | v0.4 `hsv` | `isp_eval_eval_hsv` |
| `isp_eval_saturation` | STATIC（v0.4，可选） | v0.4 `saturation` | `isp_eval_eval_saturation` |
| `isp_eval_contrast_brightness` | STATIC（v0.4，可选） | v0.4 `contrast_brightness` | `isp_eval_eval_contrast_brightness` |
| `isp_eval_gamma` | STATIC（v0.4，可选） | v0.4 `gamma` | `isp_eval_eval_gamma` |
| `isp_eval_adaptive_gamma` | STATIC（v0.4，可选） | v0.4 `adaptive_gamma` | `isp_eval_eval_adaptive_gamma` |
| `isp_eval_color_transform` | STATIC（v0.4，可选） | v0.4 `color_transform` | `isp_eval_eval_color_transform` |
| `isp_eval_dehaze` | STATIC（v0.4，可选） | v0.4 `dehaze` | `isp_eval_eval_dehaze` |
| `isp_eval_temperature_compensation` | STATIC（v0.4，可选） | v0.4 `temperature_compensation` | `isp_eval_eval_temperature_compensation` |
| `isp_eval_synth_render` | EXECUTABLE（v0.4，可选发现） | v0.4 样本/QA | 27 例目标参考合成样本生成器（`tools/synth_render/`） |
| `isp_eval_html_report` | STATIC（v0.6） | HTML 报告呈现层 | `isp_eval_html_render`、`isp_eval_html_write_file`、模型辅助函数（`src/html_report/`） |
| `isp_eval_html_parse` | STATIC（v0.6） | HTML 报告解析流 | `isp_eval_html_parse_directory`（`src/html_parse/`） |
| `isp_eval_html_image` | STATIC（v0.6） | HTML 报告图像嵌入流 | `isp_eval_html_load_crop_images`（`src/html_image/`） |
| `isp_eval` | EXECUTABLE | W1 | CLI（`run`/`trace`/`report`/`--version`/`--help`，见 §8、§13.1 与 §14） |
| `isp_eval_trace_io` | STATIC（v0.5） | trace 解析/输出组 | trace 清单/CSV 解析、分派、证据审核与报告（`isp_eval_trace_run_file`） |
| `isp_eval_trace_<token>` | STATIC（v0.5，15 族） | 各 trace 组 | `isp_eval_trace_eval_<token>`；15 个目标与 token 见 §13.6 |
| `isp_eval_synth_trace` | EXECUTABLE（v0.5） | 生成器组 | 45 例合成 trace 夹具生成器（`tools/synth_trace/`） |
| 各测试可执行 | EXECUTABLE | 各自路 | 命名建议 `isp_eval_test_<stream>_<topic>`；CTest 名加前缀 `contract.`/`io.`/`3dnr.`/`hdrwdr.`/`alsc.`/`ccm.`/`demosaic.`/`report.`/`html_report.`/`html_parse.`/`html_image.`/`html_qa.`/`synth.`/`qa.` |

模块库（W3–W7）只依赖 `isp_eval_core`（通过 `isp_eval_eval_input` 接收已打开的源，不直接调用 `isp_eval_file_source_open`）；测试若需真实文件源可链接 `isp_eval_io`（W2 合入后）。`isp_eval_report` 内部用 `isp_eval_file_source_open` 重开臂文件，故最终链接需要 `isp_eval_io`。静态库目标互相引用未解析符号是正常的，链接由最终可执行/测试目标收齐。

### 7.3 测试挂载方式

- 每个路的测试放在自己的 `tests/<stream>/CMakeLists.txt` 中：`add_executable(...)`、`target_link_libraries(... PRIVATE ...)`、`add_test(NAME <prefix>.<name> COMMAND <exe>)`；顶层已 `include(CTest)`，自动被 `ctest` 收集。
- 测试不得写到项目外；需要临时文件时写到 `${CMAKE_CURRENT_BINARY_DIR}` 或 `build/` 下，或用内存源。
- 至少覆盖：正常路径、缺信息/不匹配/开关未确认 → `UNVERIFIED`、A 与自身对照无改善、自己模块的目标/副作用断言。W10 独立 QA 在 `tests/qa/` 做跨模块、报告、CLI、合成样本与反例验收，不修改他人实现。

### 7.4 目录归属与历史并行分工（历史记录）

> 历史说明：下表为各阶段并行开发时的独占路径与分工记录，相应开发均已合入并完成；普通用户构建/运行无需按此分工操作，当前目录与构建方式见 §7.1–§7.3。

| 历史负责方/阶段 | 独占路径（可写） | 只读契约/依赖 |
|---|---|---|
| W1 | `include/isp_eval/**`、`src/core/**`、`tests/contract/**`、`src/cli/**`、`tests/cli/**`、`scripts/**`、`CMakeLists.txt`、`docs/contract.md`、`docs/next.md`、`README.md`、`.gitignore`、`.gitattributes` | — |
| W2 | `src/io/**`、`tests/io/**`、`docs/io.md` | 全部公共头（重点 `manifest.h`/`source.h`/`types.h`/`error.h`/`frame.h`）、`docs/contract.md` §1–§3、§7 |
| W3 | `src/3dnr/**`、`tests/3dnr/**`、`docs/3dnr.md` | 公共头（重点 `analysis.h`/`metric.h`/`frame.h`/`roi.h`/`source.h`）、`docs/contract.md` §1–§5 |
| W4 | `src/hdrwdr/**`、`tests/hdrwdr/**`、`docs/hdrwdr.md` | 同上（HDR/WDR 表项） |
| W5 | `src/alsc/**`、`tests/alsc/**`、`docs/alsc.md` | 同上（ALSC ROI 约定） |
| W6 | `src/ccm/**`、`tests/ccm/**`、`docs/ccm.md` | 同上（色卡参考/采样网格） |
| W7 | `src/demosaic/**`、`tests/demosaic/**`、`docs/demosaic.md` | 同上（`full_color` 参考） |
| W8 | `src/report/**`、`tests/report/**`、`docs/report.md` | `report.h`、`metric.h`、`types.h`、`frame.h`、`manifest.h`、`source.h`、`docs/contract.md` §6 |
| W9 | `tools/synth/**`、`tests/synth/**`、`docs/synth.md`、`samples/**`（仅小型样本/清单；大文件不入库） | 公共头、`docs/contract.md` §1–§3、§8 |
| W10 | `tests/qa/**`、`docs/qa.md` | 全部公共头、`docs/contract.md` 全文、各模块文档 |
| v0.2 `luma_nr` | `src/luma_nr/**`、`tests/luma_nr/**`、`docs/luma_nr.md` | 公共头（重点 `analysis.h`/`types.h`）、`docs/contract.md` §3、§10、`docs/next.md` |
| v0.2 `chroma_nr` | `src/chroma_nr/**`、`tests/chroma_nr/**`、`docs/chroma_nr.md` | 同上（`chroma_nr` 表项） |
| v0.2 `sharpness` | `src/sharpness/**`、`tests/sharpness/**`、`docs/sharpness.md` | 同上（`sharpness` 表项） |
| v0.2 `dpc` | `src/dpc/**`、`tests/dpc/**`、`docs/dpc.md` | 同上（`dpc` 表项） |
| v0.2 `despike` | `src/despike/**`、`tests/despike/**`、`docs/despike.md` | 同上（`despike` 表项） |
| v0.2 新样本工具 | `tools/synth_detail/**`、`tests/synth_detail/**`、`docs/synth_detail.md` | 原 `tools/synth/**`、`tests/synth/**` 与 19 例冻结历史不变；目标 `isp_eval_synth_detail` 可选发现 |
| v0.2 QA detail | `tests/qa_detail/**`、`docs/qa_detail.md` | 通过 `tests/qa/CMakeLists.txt` 可选接入；15 正常例 + 25 负例运行，不改已有 QA 断言 |
| v0.3 `obc` | `src/obc/**`、`tests/obc/**`、`docs/obc.md` | 公共头（重点 `analysis.h`/`types.h`）、`docs/contract.md` §3、§11、`docs/next.md` |
| v0.3 `lsc` | `src/lsc/**`、`tests/lsc/**`、`docs/lsc.md` | 同上（`lsc` 表项） |
| v0.3 `crosstalk` | `src/crosstalk/**`、`tests/crosstalk/**`、`docs/crosstalk.md` | 同上（`crosstalk` 表项） |
| v0.3 `false_color` | `src/false_color/**`、`tests/false_color/**`、`docs/false_color.md` | 同上（`false_color` 表项） |
| v0.3 `pfc` | `src/pfc/**`、`tests/pfc/**`、`docs/pfc.md` | 同上（`pfc` 表项） |
| v0.3 光学样本/QA | `tools/synth_optics/**`、`tests/synth_optics/**`、`tests/qa_optics/**` | 已合入 16 例光学样本、独立像素自检与 16 正常例 + 29 负例 QA 验收；目录仍按可选发现 |
| v0.4 `color_to_gray` | `src/color_to_gray/**`、`tests/color_to_gray/**`、`docs/color_to_gray.md` | 公共头（`analysis.h`/`types.h`）、`docs/contract.md` §3、§12、`docs/next.md` |
| v0.4 `hsv` | `src/hsv/**`、`tests/hsv/**`、`docs/hsv.md` | 同上（`hsv` 表项） |
| v0.4 `saturation` | `src/saturation/**`、`tests/saturation/**`、`docs/saturation.md` | 同上（`saturation` 表项） |
| v0.4 `contrast_brightness` | `src/contrast_brightness/**`、`tests/contrast_brightness/**`、`docs/contrast_brightness.md` | 同上（`contrast_brightness` 表项） |
| v0.4 `gamma` | `src/gamma/**`、`tests/gamma/**`、`docs/gamma.md` | 同上（`gamma` 表项） |
| v0.4 `adaptive_gamma` | `src/adaptive_gamma/**`、`tests/adaptive_gamma/**`、`docs/adaptive_gamma.md` | 同上（`adaptive_gamma` 表项） |
| v0.4 `color_transform` | `src/color_transform/**`、`tests/color_transform/**`、`docs/color_transform.md` | 同上（`color_transform` 表项） |
| v0.4 `dehaze` | `src/dehaze/**`、`tests/dehaze/**`、`docs/dehaze.md` | 同上（`dehaze` 表项） |
| v0.4 `temperature_compensation` | `src/temperature_compensation/**`、`tests/temperature_compensation/**`、`docs/temperature_compensation.md` | 同上（`temperature_compensation` 表项） |
| v0.4 render 样本/QA | `tools/synth_render/**`、`tests/synth_render/**`、`tests/qa_render/**` | 已按 §12 目标参考与真值约束实现并合入：27 例合成样本、独立像素自检与 QA render（27 正常例 + 94 负例） |
| v0.5 trace 模块/IO/样本/QA | `src/trace_<token>/**`、`tests/trace_<token>/**`、`src/trace_io/**`、`tests/trace_io/**`、`tools/synth_trace/**`、`tests/synth_trace/**`、`tests/qa_trace/**` | 15 族分析器、解析/分派/报告、45 例生成器与独立 QA 均已合入；边界与目录发现见 §13.6 |

历史并行约束（已随开发完成）：开发时禁止改公共头/顶层 CMake/docs/contract.md/README、改他人独占目录、向项目外写入、联网/下载/安装或创建远端/push；公共头冻结，遇到缺接口时报告协调方而不是各自扩展。当前贡献者请保持公共头与契约冻结边界，只改与改动相关的模块/测试/文档并同步更新测试；普通用户按 README 与 §7.1 构建/运行即可，无需按此表修改仓库。

---

## 8. CLI 与合成样本生成器（冻结接口与已落地实现）

### 8.1 CLI `isp_eval`（W1 实现，`src/cli/`）

```
isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
isp_eval trace --manifest <path> --out <dir>
isp_eval report --input <dir> --out <html-file>
isp_eval --version
isp_eval --help
```

- `run`：`isp_eval_manifest_load_file` → 检查模块可用性（CLI 模块表；可选模块库目标不存在时打印明确 unsupported 错误并退出 3，不写报告，其他已实现模块不受影响）→ 用 `isp_eval_file_source_open` 打开 `arm_a`、`arm_b` 及每个 `present && valid` 的参考（放入 `input.refs[kind]`；`valid=no` 或缺失保持 NULL）→ 按 `manifest.module` 从同一模块表调对应求值器 → 调 `isp_eval_report_write`（`crop_frame_offset` 默认 0；`evaluator_version` 由构建注入版本/git 号）→ 关闭全部源。
- `trace`：按 §13.1 读取 trace schema 1 清单与逐帧 CSV、执行三类结论门控、写出 `summary.txt` 与 `metrics.csv`（不生成 `crops/`）；缺 `trace_io`/模块库/输入结构错误退出 3 且不写报告，求值器硬错误退出 4 且不写报告。
- `report`（v0.6）：按 §14 读取现有 `run`/`trace` 报告目录并写出单文件离线 HTML；不读取原图/清单、不重算指标；`--out` 必须是新 HTML 文件且不覆盖已有文件；缺解析/嵌图库退出 3 且不写 HTML。
- 选项支持 `--manifest <path>`/`--manifest=<path>`、`--out <dir|file>`/`--out=<dir|file>`、`--input <dir>`/`--input=<dir>`（仅 `report`）；重复/缺值/空值/未知选项/额外参数为用法错误 2；`--crop-frame` 仅 `run` 支持。`run`/`trace` 的 `--out` 只创建单层输出目录，父目录须已存在。`--version` 输出 `isp-eval 0.8.0+git.<commit> (contract 1)`（无 Git 信息时省略 `+git.<commit>`），`--help` 输出完整用法与退出码。
- 退出码：`0` 报告已写出（无论结论是 improved/no_significant_change/improved_with_cost/worse/unverified 或 trace 的 unverified/contradicted/not_confirmed 等）；`2` 用法错误；`3` 清单/文件/源打开/报告写入/缺少模块库错误（不写报告）；`4` 求值器返回硬错误（不写报告）。错误信息写 stderr。
- CLI 目标已实现于 `src/cli/`；新增模块只要提供 `isp_eval_<id>`（或 trace 的 `isp_eval_trace_<token>`）可选目标即由模块表自动接入，不改变 CLI 参数与退出码。

### 8.2 合成自检样本 `isp_eval_synth`（`tools/synth/`）

```
isp_eval_synth --out <dir>
```

- 写入 `<out>/<case_id>/manifest.ini` 与相对路径媒体文件；退出码 `0` 成功、非 0 用法/IO 失败。只写 `--out` 下；不联网、不使用外部素材、输出确定性可复现（固定生成参数/种子，无时间戳）。
- 至少生成 6 个案例目录：`synthetic_3dnr`、`synthetic_hdr`、`synthetic_wdr`、`synthetic_alsc`、`synthetic_ccm`、`synthetic_demosaic`；全部满足 schema 1、`provenance = synthetic_selfcheck`、`switch_confirmed = yes`、§3 的必需 ROI/参考/格式/帧数约定；媒体为小尺寸（总计建议 ≤4 MB），由生成器运行时产生（默认输出目录不入 Git；如需随仓库提交小型示例，总大小保持很小）。
- 合成结果只能用于工具自检，报告必须保留 `provenance=synthetic_selfcheck` 与 `data_note`，不得表述为真机 ISP 效果。
- v0.2 新样本另由独立工具实现在 `tools/synth_detail/`、`tests/synth_detail/`，目标 `isp_eval_synth_detail`；原 `tools/synth/`、`isp_eval_synth` 及 19 例保持不变，顶层已按可选目录发现。
- 原 `isp_eval_synth` 的 19 例自 v0.2.0 起仅保留历史回归/兼容性意义，不再作为当前版本主要示例入口；全部样本为合成自检，不代表真实 ISP 或真机画质。
- 每个案例的尺寸、ROI、参考、预期差异方向与已知限制见 `docs/synth.md`；端到端 QA 记录见 `docs/qa.md`（原并行开发分工记录，已随基线完成）。

---

## 9. 历史并行开发验收与合并顺序（历史记录）

- 以下为 v0.1 基线并行开发时的分工、集成顺序与验收红线记录，均已执行完成；当前用户只需按 README 与 §7.1 构建/运行，贡献者继续遵守下列验收原则与目录边界。
- 历史交付方式：每阶段在自有目录内实现 + 自己的 `CMakeLists.txt` + CTest 测试 + `docs/<stream>.md`；在干净构建目录中 `scripts/build.ps1 -Clean` 通过且 `ctest` 全绿、零告警；不修改他人文件/公共头。
- 历史集成顺序：io/清单 → 各图像模块与报告（可并行）→ 合成样本 → CLI 集成 → 独立 QA 验收。
- 验收红线（仍适用）：不得写占位成功结果；A 与自身对照不得改善；缺必需信息/开关未确认/A-B 不对齐/副作用未测不得输出 improved；合成与真机必须可区分；报告必须包含同帧 OFF/ON 局部并排、差异图、CSV、可读摘要；所有构建/测试写入留在项目内。
- 契约变更：公共头/清单/文档与 `ISP_EVAL_CONTRACT_VERSION` 的兼容性变更需同步更新契约、测试与相关文档；历史并行开发阶段由协调方统一修改并通知同步。

---

## 10. v0.2 兼容扩展接口（`luma_nr` / `chroma_nr` / `sharpness` / `dpc` / `despike`）

本批为**兼容追加**：`ISP_EVAL_CONTRACT_VERSION` 与清单 schema 均保持 `1`，产品版本号由 `0.1.0` 升为 `0.2.0`（仅版本号变更，契约版本不变），既有六个模块标识、清单字段、结果模型、`finalize` 规则与报告输出全部不变。

| 模块标识 | 枚举 | 求值函数 | 目标库 | 独占路径 | 最低输入/ROI/参考 |
|---|---|---|---|---|---|
| `luma_nr` | `ISP_EVAL_MODULE_LUMA_NR` (7) | `isp_eval_eval_luma_nr` | `isp_eval_luma_nr` | `src/luma_nr/**`、`tests/luma_nr/**`、`docs/luma_nr.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `chroma_nr` | `ISP_EVAL_MODULE_CHROMA_NR` (8) | `isp_eval_eval_chroma_nr` | `isp_eval_chroma_nr` | `src/chroma_nr/**`、`tests/chroma_nr/**`、`docs/chroma_nr.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `sharpness` | `ISP_EVAL_MODULE_SHARPNESS` (9) | `isp_eval_eval_sharpness` | `isp_eval_sharpness` | `src/sharpness/**`、`tests/sharpness/**`、`docs/sharpness.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `dpc` | `ISP_EVAL_MODULE_DPC` (10) | `isp_eval_eval_dpc` | `isp_eval_dpc` | `src/dpc/**`、`tests/dpc/**`、`docs/dpc.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `despike` | `ISP_EVAL_MODULE_DESPIKE` (11) | `isp_eval_eval_despike` | `isp_eval_despike` | `src/despike/**`、`tests/despike/**`、`docs/despike.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |

函数签名统一冻结为：

```c
isp_eval_status isp_eval_eval_<id>(const isp_eval_eval_input *input,
                                   isp_eval_module_result *out,
                                   isp_eval_error *err);
```

- 不新增清单键、参考 kind、ROI role、报告字段或 schema 版本；第一批只使用既有 `primary`/`guard`。各模块主指标、副作用指标、单位/方向、经验阈值与限制由各自 `docs/<id>.md` 冻结，公共层不替模块定义阈值。
- 单帧 NV12 是必需的最低输入；未实现多帧时收到多帧必须返回 `UNVERIFIED`（原因说明），非 NV12 返回 `UNVERIFIED`；缺 `guard` 时副作用 `UNMEASURED`（目标改善最终 `UNVERIFIED`/`side_effect_not_measured`），缺 `primary`/ROI 越界/开关未确认/A-B 不匹配按既有 pair reader 规则转 `UNVERIFIED`。不得空实现、占位常数、复制帧、强行成功或以控制 API 冒充画质提升。
- 分析器只依赖 `isp_eval_core`，CMake 目标名固定 `isp_eval_<id>`；其目录内 `CMakeLists.txt` 调用 `isp_eval_enable_warnings` 并保持零告警。顶层与 CLI 通过 `ISP_EVAL_MODULE_STREAMS` 自动登记；可选目录缺失时其他模块可用，CLI 对缺失库诚实报错。
- v0.2 已合入独立新样本生成器 `isp_eval_synth_detail`（`tools/synth_detail/`、`tests/synth_detail/`）与独立 QA detail 验收（`tests/qa_detail/`、`docs/qa_detail.md`）；原 `isp_eval_synth` 19 例冻结并仅保留历史回归/兼容性意义，后续拆分方案与 40 族路线图见 `docs/next.md`。

---

## 11. v0.3 兼容扩展接口（`obc` / `lsc` / `crosstalk` / `false_color` / `pfc`）

公共层冻结标识、枚举、函数原型、模块表与可选目录发现后，v0.3 五项实现已按独占 `src/<id>`、`tests/<id>`、`docs/<id>.md` 合入，光学样本/独立像素检查与 QA optics 亦已合入；产品版本升为 `0.3.0`，`ISP_EVAL_CONTRACT_VERSION` 与清单 schema 均保持 `1`；已有 v0.1/v0.2 模块标识、枚举值、字段、结果模型、报告、测试与 v0.2 发布内容均不变。历史差异（OBC 严重截黑拆分与局部暗阶压缩、`false_color`/`pfc` 边缘几何与色度支撑）已解决并复测通过，不靠放宽阈值或改预期。

| 模块标识 | 枚举（追加） | 求值函数 | 目标库（可选） | 独占实现路径 | 最低输入/ROI/参考 |
|---|---|---|---|---|---|
| `obc` | `ISP_EVAL_MODULE_OBC` (12) | `isp_eval_eval_obc` | `isp_eval_obc` | `src/obc/**`、`tests/obc/**`、`docs/obc.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `lsc` | `ISP_EVAL_MODULE_LSC` (13) | `isp_eval_eval_lsc` | `isp_eval_lsc` | `src/lsc/**`、`tests/lsc/**`、`docs/lsc.md` | NV12 单帧；5 个具名 `primary`（`center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br`，沿用 ALSC）；无参考；额外 `guard` 非必需且不参与计分 |
| `crosstalk` | `ISP_EVAL_MODULE_CROSSTALK` (14) | `isp_eval_eval_crosstalk` | `isp_eval_crosstalk` | `src/crosstalk/**`、`tests/crosstalk/**`、`docs/crosstalk.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `false_color` | `ISP_EVAL_MODULE_FALSE_COLOR` (15) | `isp_eval_eval_false_color` | `isp_eval_false_color` | `src/false_color/**`、`tests/false_color/**`、`docs/false_color.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `pfc` | `ISP_EVAL_MODULE_PFC` (16) | `isp_eval_eval_pfc` | `isp_eval_pfc` | `src/pfc/**`、`tests/pfc/**`、`docs/pfc.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |

函数签名与既有 `isp_eval_eval_3dnr` 完全一致：

```c
isp_eval_status isp_eval_eval_<id>(const isp_eval_eval_input *input,
                                   isp_eval_module_result *out,
                                   isp_eval_error *err);
```

- **仅输出域**：五模块只评估 OFF/ON 输出帧上可观测的现象与副作用（如输出黑位、均匀性、格纹伪影、假彩/彩边、紫边及其保留区）；**不得表述为已经认证 RAW 内部 OBC/LSC/串扰/去伪彩/PFC 处理、寄存器、标定或增益变化**。输入为 schema 1 单帧 NV12（`frame_count=1, warmup_frames=0`）与既有 `primary`/`guard` 两类 ROI，不新增清单键、参考 kind、ROI role 或报告字段；其中 LSC 具体使用与 ALSC 相同的 5 个具名 `primary` 并复用它们做保护检查（见 §3 与 `docs/lsc.md`），额外 `guard` 只做越界校验、不参与计分。
- **未提供模块不得当成功**：若 `isp_eval_<id>` 可选库缺失，顶层构建跳过对应目录，CLI 模块表中 `ISP_EVAL_CLI_HAVE_<ID>=0`，运行对应 manifest 必须明确报 `is not available in this build (missing module library)` 并退出 3、不写报告；不得静默成功、不得用空实现/占位数据/复制帧或硬编码改善。缺少有效信息、非 NV12、多帧、缺 ROI/开关未确认/A-B 不匹配均须明确 `UNVERIFIED`+原因。
- **目录与目标发现**：顶层 `ISP_EVAL_MODULE_STREAMS` 已追加 `obc`/`lsc`/`crosstalk`/`false_color`/`pfc`（自动纳入存在的 `src/<id>`/`tests/<id>`），并可选发现 `tools/synth_optics`、`tests/synth_optics`、`tests/qa_optics`；这些目录现均已合入，目录缺失时仍安全跳过且不影响既有验收。
- **公共层与 QA 验证**：`tests/contract/test_v03_contract.c`（`contract_v03_modules`）验证新增标识/枚举/映射与 schema 1 清单可解析；`tests/cli/test_cli_v03.c`（`cli.v03_modules`）验证未提供模块时 CLI 诚实失败且旧模块可用；`tests/synth_optics`（10 项）与 `tests/qa_optics`（16 正常例 + 29 负例运行）已合入；当时 v0.3 集成基线全量 **CTest 122/122 通过、0 skipped**（历史记录；v0.5.0 为 242/242，历史 v0.7.0 为 273/273），50 个合成样本与 67 个负例已实跑核对。

---

## 12. v0.4 兼容扩展接口与目标参考设计（9 个目标参考离线族）

本批为兼容扩展，沿用 `ISP_EVAL_CONTRACT_VERSION = 1` 与清单 schema `1`（本节记录 v0.4.0 的历史扩展）：公共层追加 9 个离线族标识、枚举（17–25）、`isp_eval_eval_<id>` 原型、CLI/模块表、可选目录发现与界面测试；**9 个模块实现、27 例目标参考合成样本/生成器、独立 QA 与 §12.2.1 独立性校验均已合入**，旧清单/旧模块/旧版行为保持不变。若局部裁剪构建缺少对应可选库，CLI 仍明确报 `is not available in this build` 并退出 3、不写报告，绝不伪造成功。所有模块仅评估输出域文件级 OFF/ON 现象与目标参考符合度，不能认证 RAW 内部处理、寄存器或标定。

### 12.1 九项模块标识、函数、库与目标参考约定

函数签名统一为 `isp_eval_status isp_eval_eval_<id>(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)`（与 `isp_eval_eval_3dnr` 一致）；库目标 `isp_eval_<id>`；独占路径 `src/<id>/**`、`tests/<id>/**`、`docs/<id>.md`。

| 族 | 模块 token / 枚举值 | 函数 / 库 | 输入模式 | 必需 ROI（角色） | 必需目标参考（复用既有字段） | 真值与防误判约束 |
|---|---|---|---|---|---|---|
| I09 彩转灰 | `color_to_gray` / `ISP_EVAL_MODULE_COLOR_TO_GRAY` (17) | `isp_eval_eval_color_to_gray` / `isp_eval_color_to_gray` | NV12 单帧 `frame_count=1,warmup_frames=0` | `color_bars`（primary）、`gray_steps`（guard） | `ref.full_color`：PPM 单帧目标中性灰输出参考，与臂帧同宽高 | 以目标参考衡量去色后中性度与亮度/灰阶误差；盲目去色、压暗、丢层次不算改善；guard 查灰阶保留、裁切与偏色；缺/退化目标→`UNVERIFIED` |
| I12 HSV | `hsv` / `ISP_EVAL_MODULE_HSV` (18) | `isp_eval_eval_hsv` / `isp_eval_hsv` | NV12 单帧 | `color_chart`（primary）、`neutral_guard`（guard） | `ref.color_chart`：PPM 单帧目标色卡 + `chart_cols/rows/inset` 网格定义目标 H/S/V | 在各色块与目标色卡比较 H（环形）/S/V 距离；盲调色相或饱和度不算改善；guard 查中性块、裁切、串色；缺失效目标→`UNVERIFIED` |
| I13 饱和度 | `saturation` / `ISP_EVAL_MODULE_SATURATION` (19) | `isp_eval_eval_saturation` / `isp_eval_saturation` | NV12 单帧 | `color_patches`（primary）、`neutral_guard`（guard） | `ref.color_chart`：PPM 单帧目标色卡 + 网格/内缩定义各色块目标饱和度 | 以接近目标饱和度/彩度距离为改善；单纯升高饱和度、过饱和或整体加浓不算改善；guard 查中性灰/肤色、裁切与串色 |
| I14 对比度/亮度/明度 | `contrast_brightness` / `ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS` (20) | `isp_eval_eval_contrast_brightness` / `isp_eval_contrast_brightness` | NV12 单帧 | `tone_steps`（primary）、`detail_guard`（guard） | `ref.full_color`：PPM 单帧目标亮度/对比度/明度映射参考，同宽高 | 对照目标灰阶映射比较亮度/对比度/明度误差；盲目提亮、拉对比不算改善；guard 查高光/暗部裁切、细节损失与色偏 |
| I15 RGB/YUV Gamma | `gamma` / `ISP_EVAL_MODULE_GAMMA` (21) | `isp_eval_eval_gamma` / `isp_eval_gamma` | NV12 单帧 | `gray_ramp`（primary）、`color_guard`（guard） | `ref.full_color`：PPM 单帧目标 Gamma 响应/码值参考，同宽高 | 以目标灰阶坡道误差下降衡量 Gamma 符合度；不得以提亮或加对比代替目标曲线；guard 查断层、色偏与黑白裁切 |
| I16 自适应 Gamma | `adaptive_gamma` / `ISP_EVAL_MODULE_ADAPTIVE_GAMMA` (22) | `isp_eval_eval_adaptive_gamma` / `isp_eval_adaptive_gamma` | **NV12 时序** `frame_count>=2`（`warmup_frames` 允许），需场景明暗状态变化 | `scene_target`（primary）、`flicker_guard`（guard） | **同时必需** `ref.dark` 与 `ref.bright`：PPM 单帧暗/亮状态目标输出参考，均同宽高、非退化且可区分 | 按像素 luma 状态匹配对应目标参考；B 更接近目标且不新增抽动/闪烁/过冲才算改善；单帧、缺任一目标或场景未触发→`UNVERIFIED`；不做设备闭环 |
| I17 R2Y/COLORTRANS | `color_transform` / `ISP_EVAL_MODULE_COLOR_TRANSFORM` (23) | `isp_eval_eval_color_transform` / `isp_eval_color_transform` | NV12 单帧 | `color_bars`（primary）、`range_guard`（guard） | `ref.full_color`：PPM 单帧目标 RGB8 转换输出参考，同宽高 | 对照目标检查 R2Y/矩阵/UV 顺序/range/黑白位码值误差；guard 查范围、黑白位、中性偏色；缺目标→`UNVERIFIED` |
| I25 去雾 | `dehaze` / `ISP_EVAL_MODULE_DEHAZE` (24) | `isp_eval_eval_dehaze` / `isp_eval_dehaze` | NV12 单帧 | `haze_region`（primary）、`detail_guard`（guard） | `ref.full_color`：PPM 单帧无雾目标参考，同宽高 | 对照无雾目标衡量对比/层次/颜色误差下降，并查光晕、过增强、噪声、裁切；盲目提对比/饱和/提亮不算改善；缺目标→`UNVERIFIED` |
| I26 温度补偿 | `temperature_compensation` / `ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION` (25) | `isp_eval_eval_temperature_compensation` / `isp_eval_temperature_compensation` | **NV12 时序** `frame_count>=2`（冷→热顺序，`warmup_frames` 允许） | `scene_target`（primary）、`color_guard`（guard） | `ref.full_color`：PPM 单帧稳定目标参考，同宽高 | 比较冷/热帧间漂移与目标参考误差是否缩小，guard 查偏色/黑位/细节/降饱和；`source_frames`/`exposure_group`/`arm_*_config` 仅作追溯，不把温度码当摄氏度；缺可测漂移或目标→`UNVERIFIED`；不做设备闭环 |

### 12.2 目标参考、盲目增强与输入证据规则

- **目标参考优先于 A/B 自比**：v0.4 调色/转换/去雾类模块必须把单元测试与评估建立在 `valid=yes` 的明确目标参考上（PPM 目标输出图或目标色卡）；目标参考由外部提供、与 A/B 臂独立，不得从 A/B 输出反推或使用未声明默认值。参考必须满足既有 `ref.*` 格式与维度/网格约束，且不能是常数/退化图；参考与 arm A 计分帧相同或近似相同导致场景未触发的公共规则与 `dehaze` 局部阈值例外见 §12.2.1。缺失、`valid=no`、未打开、维度/网格不符、证据不足一律 `UNVERIFIED` 并写明原因，不能判 `improved`/`no_significant_change`。
- **有目标的调色/转换 vs 盲目提升**：目标指标必须表达“相对目标参考的误差/距离减小”（如 luma/色度/HSV/码值误差），而不是单纯“更饱和/更亮/对比更高”。若 B 只是远离目标地提高饱和度、提亮或拉对比，应判变差/无改善（或 `UNVERIFIED`），不得给分；guard 必须覆盖中性灰/肤色/黑白位/高光/暗部/细节/光晕等副作用，guard 未测时由 `finalize` 拦为 `UNVERIFIED`。A 与自身对照必须为 `no_significant_change`。
- **单帧 / 时序 / 设备闭环区分**：I09、I12、I13、I14、I15、I17、I25 为单帧 NV12（`frame_count=1, warmup_frames=0`），收到多帧输入返回 `UNVERIFIED`；I16、I26 为文件级 NV12 时序（`frame_count>=2`），必须从像素测得状态变化/漂移，缺失变化或目标参考不齐→`UNVERIFIED`，不把 `source_frames` 文本或温度码当结构化真值；设备闭环（AE/AWB/AF、实机开关/增益/温度控制与遥测）仍属于 A/S 硬件线，不在 v0.4 离线模块范围，文件版不能验证也不得声称闭环收益。
- **纯离线与旧版兼容**：九模块不新增清单字段、参考 kind、ROI role、报告字段或 schema 版本，复用既有 `primary`/`guard`、`ref.full_color`/`ref.color_chart`/`ref.dark`/`ref.bright` 与既有 NV12 文件源；旧清单、旧 122 项测试和旧模块行为完全不变。接口冻结阶段公共层只含接口与测试（历史）；九模块实现、27 例生成器、独立 QA 与 §12.2.1 独立性校验现已全部合入；若局部裁剪缺少可选模块库，CLI 仍明确不可用（退出 3、不写报告），绝不伪造成功。
- **公共层与集成验证**：`tests/contract/test_v04_contract.c`（`contract_v04_modules`）与 `tests/cli/test_cli_v04.c`（`cli.v04_modules`）已加入；接口冻结基线时 CTest 为 124/124（历史记录），随后九模块实现、27 例生成器、独立 QA 与 §12.2.1 独立性校验及回归已合入；历史 v0.7.0 全量干净构建零告警、CTest **273/273 通过、0 skipped**，27 个 render 样本真实 CLI 全部退出 0 且 verdict 与 `# expected_verdict` 一致。

### 12.2.1 v0.4 目标参考独立性校验（公共 C11 规则）

- **共享实现**：公共 core 提供 `isp_eval_target_ref_check_frames()`（`include/isp_eval/analysis.h`、`src/core/target_ref.c`），九个 v0.4 目标参考模块在真实 CLI 与直接求值 API 中共同调用同一检查。该检查只比较调用方**已经读入的**目标 PPM 帧视图与 arm A 计分帧/primary ROI 帧视图，不额外 reset/next/读取任何 source，因此不消耗流、不改变预热跳过顺序、不影响读取失败注入测试；各模块仍先执行原有格式/维度/网格/退化目标/读取错误/ROI/序列校验，再进入该检查，原有错误原因保持优先。
- **完整像素相同才保守排除（`dehaze` 例外见下）**：全帧目标参考（`ref.full_color`/`ref.dark`/`ref.bright`）仅在参考 PPM RGB8 与 arm A **计分帧**按帧声明 `range/matrix` 及实际 `stride_y/stride_uv` 转换后的 RGB8 **逐像素完全相同**时判为自证参考；对公共检查本身，参考与输入只差一个像素/通道（高度相似但不同）或仅局部区域相同不拒绝。色卡目标参考（`ref.color_chart`）在参考与帧同宽高时检查整幅逐像素相同；与尺寸无关，按契约 `chart_cols/rows/inset` 分别对参考整幅与 arm A primary ROI 采样，只有**所有网格单元**的 RGB 均值都相同才判为网格级自证；合法独立尺寸色卡、局部单元相同不拒绝。比较仅针对 arm A 计分帧，从不与 B 比较，因此 B 正确命中目标不会被误拒；也不依据样本名、文件名、`case_id`、路径或全图统计均值判断。
- **`dehaze` 局部近似参考例外（模块既有行为）**：`dehaze` 在通过整帧自证检查后，还会按 `docs/dehaze.md` §1/§8 对 `haze_region` 内 A 相对目标的四项平均误差（RGB MAE、luma MAE、contrast error、chroma error）做场景触发判定；四项均 `<= 0.25 code8` 时返回 `UNVERIFIED`，原因 `scene_not_triggered:arm_a_matches_target_reference`，全部指标无效、`side_effect = unmeasured`。这包括 `haze_region` 局部与 A 相同、局部仅差 1 像素/通道或近似相同等只要四项平均误差均不超过 `0.25 code8` 的情形；当参考与 A 计分帧整帧逐像素完全相同时，`dehaze` 也优先映射为该原因，而不是 `reference_equals_input:*`。因此去雾比公共“整帧逐像素相同”规则更严格，且报告原因码不同。该行为由既有 `dehaze.reference`/`qa_render.dehaze` 测试锁定。
- **时序与预热**：单帧模块只检查计分帧；`adaptive_gamma`/`temperature_compensation` 在已读的计分帧（`start_frame .. start_frame + frame_count - 1`，绝对帧索引）上检查，不额外读取或重置，warmup 帧不参与身份拒绝；公共检查命中时返回 `UNVERIFIED`，原因写为 `reference_equals_input:<kind>[:full_image|:grid]:frame=<绝对帧号>`，所有指标无效且 `side_effect = unmeasured`（`dehaze` 映射为上述 `scene_not_triggered:arm_a_matches_target_reference`）。旧版模块不在此检查范围（helper 返回 `NOT_APPLICABLE`），行为不变。
- **适用范围与保守性声明**：公共规则是**保守排除**“与 arm A 计分输入完整像素相同的参考”，不能凭像素反推参考文件的真实来源、生成方式或意图；它本身不会拦截高度相似但非逐像素相同的参考，也不声称检测所有可能的样本构造方式；但 `dehaze` 另执行上述 `haze_region` 四项误差 `<= 0.25 code8` 的局部场景触发门，局部相同或近似相同会被拒。该规则只适用于要求独立目标的新版 v0.4 模块；不改变旧版模块、既有 27 正常样本/94 QA 负例、生成器或阈值。

### 12.3 可选样本/QA 目录与样本约定

- `tools/synth_render`、`tests/synth_render`、`tests/qa_render` 已纳入可选目录发现（目录存在且含 `CMakeLists.txt` 才加入构建；缺失时自动跳过且不当作成功），并已合入 27 例目标参考合成样本、独立像素自检与 QA render 验收（27 正常例 + 94 负例）；生成器目标 `isp_eval_synth_render` 为九模块覆盖正常、副作用、A=A 无变化与目标参考约束，全部样本保留 `provenance = synthetic_selfcheck` 与冻结 `data_note`。

---

## 13. 独立日志评估公共契约（`trace` 子命令，trace schema 1）

本契约在已冻结的 v0.4.0 基础上定义独立于 image schema-1 的**纯 C11 日志评估层**，覆盖 15 个设备/日志族：`I07 RGBIR`、`A01–A04 AE`、`A05–A06 AWB`、`A07–A09 AF`、`S01–S05`。v0.5.0 已合入公共层、15 族纯内存分析器、`tools/synth_trace` 生成器、`src/trace_io` 解析/输出与独立 QA `tests/qa_trace`。它与 image schema-1 的 `run` 命令、25 个既有图像模块、报告格式、阈值、既有测试和 v0.4 发布内容完全分离；不依赖 ISP SDK、不依赖真实硬件、不读 RAW、不控制设备，不写任何假成功。当前产品版本为 `0.8.0`（不改变本章既有日志契约），`ISP_EVAL_CONTRACT_VERSION = 1`、清单 schema `1` 与 `ISP_EVAL_TRACE_SCHEMA_VERSION = 1` 不变。25 个图像模块与 15 个日志族各评估文件/日志证据，**不等于 40 项实机画质或硬件验收**。

### 13.1 子命令、输入与报告语义

- **CLI**：新增独立子命令 `isp_eval trace --manifest <path> --out <dir>`（支持 `--manifest=<path>`、`--out=<dir>`，选项可任意顺序，重复/缺值/空值/未知选项/额外位置参数/`--crop-frame` 均为用法错误退出 `2`）。`trace` 不写图像 `crops/`，不调用 image 模块表。
- **入口**：公共头 `include/isp_eval/trace.h` 声明 `isp_eval_trace_run_file(manifest_path, out_dir, err)` 作为解析/CLI/输出来源组的 runner 接口；CLI 仅在可选目标 `isp_eval_trace_io` 存在且链接时调用它，否则明确报 `trace evaluation is not available in this build (missing trace parser/output library); no report was written` 并退出 `3`、不创建报告目录/文件。缺失任一 trace 模块库时同样由 runner 明确报不可用（退出 `3`、不写报告），绝不写空报告或假通过。
- **退出码与报告**：`0` 已写报告（即使结论为 `unverified`/`invalid`/`not_confirmed`/`contradicted`）；`2` 用法错误；`3` trace 清单/CSV/版本/表头/IO/缺失模块库/报告写入错误（不写报告）；`4` 求值器硬错误/内部错误（不写报告）。清单/CSV 结构或版本无法解析属于 `3` 且不写报告；成功解析后出现的语义证据不足（缺参考、缺关键量、时间未对齐、readback/applied 缺失）写入报告，对应结论必须 `unverified` 并写明原因，不得判提升。硬错误不得覆盖为成功。
- **三类结论分开**：`summary.txt` 必须分别记录且不得合并成单一 `verdict=improved`：
  - `log_format: valid|invalid|unverified` + `log_format_reason`；
  - `controlled_ab: improved|no_significant_change|worse|unverified` + `controlled_ab_reason`；
  - `hardware_evidence: confirmed|not_confirmed|contradicted|unverified` + `hardware_evidence_reason`；
  - 另有 `side_effect: unmeasured|clean|cost` + `side_effect_note`，以及 `trace_schema/module/trace_id/source/device/scene/provenance` 和 `metrics:` 列表。`metrics.csv` 沿用既有 image `metrics.csv` 列（`module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason`），`module` 写 trace token；不生成 crop PPM。
- **三类判定红线**：
  - `log_format` 检查 schema/版本、固定 CSV 表头与列数、必需元数据、来源/设备/场景一致性、时间戳有效性/顺序、事件引用、参考声明与缺失状态；`log_format != valid` 时 `controlled_ab` 与 `hardware_evidence` 必须为 `unverified`。
  - `controlled_ab` 仅在 `log_format=valid`、按**场景事件相对时间**对齐（非帧号巧合）、独立参考 `present=yes && valid=yes && independent=yes`、关键值和所需 `effective/readback` 证据齐全、副作用已测（`side_effect != unmeasured`）时，才可给 `improved/no_significant_change/worse`；缺关键量、未对齐、缺/无效/非独立参考、`stable=yes` 自证或只有帧号相同，一律 `unverified`，绝不判 `improved`。无参考或组件缺失不能生成假效果。
  - `hardware_evidence` 只依据实际执行证据（事件时刻、readback 与实际 applied、effective、readback_ok 相互印证）；只写 `readback_ok=yes` 或 `stable=yes` 不足以 `confirmed`；缺字段为 `unverified`，矛盾为 `contradicted`，明确未执行为 `not_confirmed`；它不因 `controlled_ab=improved` 自动变成 `confirmed`。
  - **合成来源与原因码区分**：`provenance=synthetic_selfcheck` 时，runner 在最终 CLI 报告**无条件强制** `hardware_evidence=unverified`，原因固定为 `synthetic_selfcheck_hardware_evidence_unverified`（S04 DUMMY 恒为 `capability_only_unverified`）；即使逐帧/清单出现 readback/applied 矛盾或 `effective=no`/`readback_ok=no`，也不会升级为 `contradicted`/`not_confirmed`。各模块**直调**时可能写入模块级原因（如 I07 的 `synthetic_selfcheck_not_hardware_evidence`、A05/A06 的 `synthetic_selfcheck:cannot_confirm_hardware`），但 CLI 报告一律以 runner 覆盖后的 `hardware_evidence_reason` 为准；其他非 `synthetic_selfcheck` 声明的矛盾/未生效可由 runner 审计得出 `contradicted`/`not_confirmed`。

### 13.2 固定版本清单（`trace_schema = 1`）

清单为 INI 风格 UTF-8/ASCII 文本；必需节/键如下（未知键/重复键/缺必需键/空必需值/非法枚举为输入错误退出 `3`；语义缺失也可保留在报告中标为 `unverified`，由 runner/模块按既定规则处理；parser 组按本节冻结解析规则）：

```ini
[trace]
trace_schema = 1
module = <15 个 trace token 之一>
trace_id = <非空唯一记录 ID>
source = <非空日志/记录来源 ID>
device = <非空设备/板/固件描述>
scene = <非空场景/扰动方案描述>
provenance = device_record | synthetic_selfcheck | <其他显式声明>
time_basis = relative_ms
sync_tolerance_ms = <非负十进制 u32，相对时间对齐容差>
frames_csv = <相对清单的安全路径，指向逐帧 CSV>
description = <可选短说明>

[arm_a]  # 与 [arm_b] 结构相同
config_requested = <A 臂请求配置>
config_readback = <A 臂读回配置>
config_applied = <A 臂实际生效配置>
effective = yes | no | unknown
readback_ok = yes | no | unknown

[event.<id>]
kind = perturbation | stimulus | restore | settle | capability | query | reference
time_ms = <相对场景原点的有限十进制毫秒>
arm = A | B | both | none
description = <可选>

[reference.<name>]
kind = <参考类别>
present = yes | no
valid = yes | no | unknown
independent = yes | no | unknown
source = <独立参考来源 ID/路径>
value = <可选有限十进制数值>
expected = <可选文本目标，如版本/状态/校验和>
unit = <可选；有 value 时必填>
time_ms = <可选相对时间>
missing_reason = <present!=yes 或 valid!=yes 时必填，说明缺失/无效原因>

[values]  # 可选，声明逐帧 CSV 核心 22 列之后的观测列
columns = col1,col2,...       # 安全列名，不重复、不覆盖核心列
units = unit1,unit2,...       # 与 columns 等长、非空
```

- 每个 trace 必须声明 `trace_schema=1`、`time_basis=relative_ms`、`sync_tolerance_ms`、`frames_csv`，以及至少一个 `[event.<id>]`；`source/device/scene` 在清单与逐帧 CSV 中都必须非空且一致。`provenance=device_record` 用于真实设备/日志记录，`synthetic_selfcheck` 用于合成自检；任何合成/占位记录不得标为真实设备记录，也不得表述为真机画质或闭环收益。
- `[event.<id>]` 是场景事件（扰动/激励/恢复/稳定/能力查询/参考时刻），`id` 为节后缀；事件与帧都用同一场景原点下的 `time_ms`。`sync_tolerance_ms` 固定相对时间对齐窗口；**禁止把 A/B 帧号相同当作同步证明**，允许且要求按场景事件相对时间比较（例如帧时间落入事件前后窗内才可配对；窗口由模块文档细化但不得以帧号巧合代替时间依据）。
- 独立参考可多个；模块表中 `required_reference` 指定的参考必须 `present=yes && valid=yes && independent=yes` 才可用于 `controlled_ab`。缺失/`valid=no`/`independent=no`/非空 `missing_reason` 必须保留在报告中并导致受影响结论 `unverified`；不得忽略缺失状态或补默认值。

### 13.3 固定逐帧 CSV（v1）与扩展测量字段编码

核心列固定为 `ISP_EVAL_TRACE_CSV_HEADER` 的 22 列、顺序与拼写完全一致（由 `src/core/trace.c` 导出并在 `tests/contract/test_trace_contract.c` 校验）；每行必须字段数一致、无引号、字段内不得含逗号/CR/LF，文件为 ASCII/UTF-8 无 BOM、LF 换行、无空行/注释行：

```
trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,reference_present,reference_valid,reference_independent,reference_missing,missing_fields
```

| # | 核心列 | 取值/编码 | 含义与约束 |
|---|---|---|---|
| 1 | `trace_schema` | 固定 `1` | 每行必须为 `1`，与清单 `trace_schema` 一致 |
| 2 | `frame_index` | 无符号十进制 uint64 | 每臂内 `(arm, frame_index)` 唯一；帧号只是标识，**不能**单独证明 A/B 同步 |
| 3 | `time_ms` | 有限十进制毫秒（非 NaN/Inf） | 相对场景原点的真实时间；按文档行顺序全局/逐臂单调不减，不可回退；对齐用事件相对时间窗而非帧号 |
| 4 | `arm` | `A` 或 `B` | A/B 两臂分别记录；同一帧号可在两臂出现但时间仍须各自对齐 |
| 5 | `source` | 非空文本 | 与清单 `source` 完全一致 |
| 6 | `device` | 非空文本 | 与清单 `device` 完全一致 |
| 7 | `scene` | 非空文本 | 与清单 `scene` 完全一致 |
| 8 | `config_requested` | 非空文本 | 该帧/臂的请求配置；与清单 `[arm_a]/[arm_b]` 一致或按模块规则兼容细化，不得冲突 |
| 9 | `config_readback` | 非空文本 | 实际读回配置；缺证据用空/unknown 会在模块执行证据门变为 `unverified`，不得省略后伪填 |
| 10 | `config_applied` | 非空文本 | 实际生效配置；与请求/读回冲突会被判矛盾/未生效 |
| 11 | `effective` | `yes`/`no`/`unknown` | 实际生效三态；缺证据不得写 `yes` 猜测 |
| 12 | `readback_ok` | `yes`/`no`/`unknown` | 读回是否成功三态 |
| 13 | `stable` | `yes`/`no`/`unknown` | 设备上报字段，只作输入；**绝不是**对齐、独立参考、实际生效或硬件执行证明 |
| 14 | `event_id` | 清单事件 id 或空 | 非空时必须在 `[event.<id>]` 中存在；与帧的时间/臂兼容规则由模块检查 |
| 15 | `event_kind` | `perturbation`/`stimulus`/`restore`/`settle`/`capability`/`query`/`reference` 或空 | 非空时必须与对应清单事件 `kind` 一致 |
| 16 | `event_time_ms` | 有限十进制毫秒或空 | 非空时必须与对应清单事件 `time_ms` 一致 |
| 17 | `perturbation` | `yes`/`no`/`unknown` | 标记该帧是否位于扰动/事件影响段；模块可据此解释副作用移动 |
| 18 | `reference_present` | `yes`/`no`/`unknown` | 该帧独立参考是否提供；正常证据要求 `yes` |
| 19 | `reference_valid` | `yes`/`no`/`unknown` | 该帧独立参考是否有效；正常证据要求 `yes` |
| 20 | `reference_independent` | `yes`/`no`/`unknown` | 该帧独立参考是否独立；正常证据要求 `yes`；不得自证/非独立 |
| 21 | `reference_missing` | 空或缺失/无效原因文本 | 参考不可用时必填，并与清单 `missing_reason`/参考状态一致；文本不含逗号/CR/LF |
| 22 | `missing_fields` | 空或 `;` 分隔的缺失字段名 | 表示该帧缺失的核心/扩展现测列（如 `ae_control_luma;af_motor_position_steps`）；非空即证据缺失，不得以 0/默认值补齐 |

**扩展测量字段（`[values]`）编码**：

- 清单 `[values]` 必须同时声明 `columns`（逗号分隔列名）与等长 `units`（逗号分隔单位）；CSV 表头严格为上述 22 个核心列后面按声明顺序追加这些列，字段数 = `22 + columns 数`。列名不得重复、不得覆盖 22 个核心列、总数不超过 `ISP_EVAL_TRACE_MAX_VALUES`（16）；每列单位必须为 §13.5.2 要求的精确拼写（区分大小写）。
- 观测单元格写**原始逐帧观测值**（有限十进制，非 NaN/Inf；不用千分位/引号/逗号）；flag 仅 `0` 或 `1`，count 为非负整数，code8 通常为有限数且按模块文档域（如 `[0,255]`），`%` 为 `[0,100]`，`ms`/ratio 按模块文档域。不得把模块输出指标（如 `ae_settle_time_ms`、`ae_luma_error`、`flicker_band_amplitude`、`af_focus_time_ms` 等）伪造成观测列；除非 §13.5.2 明确该名称本身是原始观测列（如 A05/S01–S05/I07 的同名原始量），也不得填每臂均值/最终判定值。
- 单元格为空/非法时解析器必须把对应 `value_valid=false`，并在同一行 `missing_fields` 写出该列名；不得补 0、插值、复制前帧或用默认值。缺少必需列/单位不符/逐帧缺失/`missing_fields` 非空时，受影响的 `controlled_ab`/`hardware_evidence` 必须按模块规则 `unverified`/`unmeasured`，不得判提升。额外未要求列可声明用于保留设备字段，但不得替代必需列，模块可忽略或按文档量化。
- 参考缺失的帧级表达：正常帧三态 `yes,yes,yes,` 且 `reference_missing` 空；清单声明缺失的参考（如 nochange 证据不足例）对应帧写 `no,no,no,<missing_reason>` 且与清单 `missing_reason` 一致；无必需参考的 S04 DUMMY 帧可写 `no,unknown,unknown,` 且无 `reference_missing`。缺参考信息不得伪装成 `yes`。
- 所有时间均采用 `time_ms` 场景相对时间；`stable=yes` 只是设备/日志报告的一个输入字段，**不是**对齐、独立参考、实际生效或硬件执行的证明，不能据此自证 `improved/confirmed`。缺少时间戳或事件相对时间未对齐，任何“改善”均无效。

### 13.4 公共头、结果模型与失败安全默认

- `include/isp_eval/trace.h` 冻结 `isp_eval_trace_module`（1–15）、`isp_eval_trace_check_kind`（三类结论）、`isp_eval_trace_format_outcome`、`isp_eval_trace_effect_outcome`、`isp_eval_trace_hw_outcome`、`isp_eval_trace_tri_state`、模块 flags、固定清单/CSV 数据结构（`isp_eval_trace_arm_config`、`isp_eval_trace_event`、`isp_eval_trace_reference`、`isp_eval_trace_value_def`、`isp_eval_trace_frame`、`isp_eval_trace_document`）和结果结构 `isp_eval_trace_result`。
- 模块函数统一签名：

```c
isp_eval_status isp_eval_trace_eval_<token>(
    const isp_eval_trace_document *document,
    isp_eval_trace_result *out,
    isp_eval_error *err);
```

- 公共 core（`src/core/trace.c`）提供模块表 `isp_eval_trace_module_table()`/`isp_eval_trace_module_find()`、token/family/name 查询、枚举名、固定 CSV 头常量，以及 `isp_eval_trace_result_init()`（默认 `log_format=unverified`、`controlled_ab=unverified`、`hardware_evidence=unverified`、副作用 `unmeasured`）和 `isp_eval_trace_result_add_metric()`（新指标默认 `valid=false`）。任何未实现/缺省结果都是 `unverified`，从不默认通过。
- `include/isp_eval/isp_eval.h` 也包含 `trace.h`；旧 image 头/枚举/API/CLI `run` 不变。`trace.h` 只声明 15 个模块函数与 runner 接口，不包含业务实现；15 族业务实现位于各自 `src/trace_<token>/**` 并已合入当前版本（仍不写空实现/假数据）。

### 13.5 15 族模块表、并行职责：最小输出指标与真实日志观测列

**公共层（已落地）**：`include/isp_eval/trace.h`、`src/core/trace.c`、`src/core/CMakeLists.txt`、`include/isp_eval/isp_eval.h`、`src/cli/cli_args.[ch]`（trace 路由）、`src/cli/cli_main.c`、`src/cli/CMakeLists.txt`、顶层 `CMakeLists.txt`（`ISP_EVAL_TRACE_STREAMS` 与可选目录）、`tests/contract/test_trace_contract.c`、`tests/cli/test_cli_trace_skeleton.c`。15 族分析器、`tools/synth_trace` 生成器、`src/trace_io` 解析/输出与独立 QA `tests/qa_trace` 均已合入；当前产品版本 `0.8.0`，日志契约保持不变。

> **关键区分（设备使用者必读）**：§13.5.1 的“最小输出指标”是各模块写入 `metrics.csv` 的评估结果，由分析器从原始日志计算；**不能把派生指标当成输入观测列填入 CSV**。§13.5.2 的“真实日志观测列”才是清单 `[values] columns` 与逐帧 CSV 扩展列必须提供的**逐帧原始观测**。例如 A02 的 `ae_settle_time_ms`/`ae_luma_error`/`ae_oscillation_count` 是输出指标，输入必须给逐帧 `ae_control_luma`（code8）；A06 的 `awb_settle_time_ms`/`awb_oscillation_count` 是输出指标，输入只给逐帧 `awb_chroma_error`（code8）序列；A07–A09 也必须给原始查询/马达/窗口统计列而不是输出指标列。仅 A05/S01–S05/I07 等模块的部分输出指标名与其真实逐帧原始观测列同名（仍是逐帧原始值，不是平均值/最终判定）。当前生成器 45 例已按 §13.5.2 真实观测列生成并通过独立 QA 45/45 验证；设备用户应按 §13.5.2 生成，不要拿输出指标冒充观测列。

#### 13.5.1 最小输出指标（模块结果 `isp_eval_trace_result.metrics` → `metrics.csv`）

下表仅冻结各模块**至少应输出**的指标 ID、角色、方向与单位；模块可另加附加/诊断指标（如 I07 额外声明列），但不得减少/改名最小集。无效指标必须带 `invalid_reason`，不得输出假的有效数。

| 族 / token | 最小输出指标 `metric_id`（role；direction；unit） |
|---|---|
| I07 `rgbir` | `ir_capability_flag`（target；none；flag）；`ir_illumination_readback_flag`（target；none；flag）；`normal_mode_contamination_flag`（side_effect；lower_is_better；flag）；另可对额外 `[values]` 列输出量化诊断指标 |
| A01 `ae_stats` | `ae_luma_error`（target；lower_is_better；code8）；`ae_stats_latency_ms`（target；lower_is_better；ms）；`ae_clip_pct`（side_effect；lower_is_better；%） |
| A02 `ae_control` | `ae_settle_time_ms`（target；lower_is_better；ms）；`ae_luma_error`（target；lower_is_better；code8）；`ae_oscillation_count`（side_effect；lower_is_better；count） |
| A03 `ae_flicker` | `flicker_band_amplitude`（target；lower_is_better；%）；`flicker_update_latency_ms`（target；lower_is_better；ms）；`underexposure_pct`（side_effect；lower_is_better；%） |
| A04 `ae_policy` | `backlight_subject_error`（target；lower_is_better；code8）；`strategy_settle_time_ms`（target；lower_is_better；ms）；`highlight_clip_pct`（side_effect；lower_is_better；%） |
| A05 `awb_stats` | `awb_chroma_error`（target；lower_is_better；code8）；`awb_stats_latency_ms`（target；lower_is_better；ms）；`neutral_cast_error`（side_effect；lower_is_better；code8） |
| A06 `awb_control` | `awb_settle_time_ms`（target；lower_is_better；ms）；`awb_chroma_error`（target；lower_is_better；code8）；`awb_oscillation_count`（side_effect；lower_is_better；count） |
| A07 `af_query` | `af_query_latency_ms`（target；lower_is_better；ms）；`af_position_report_error`（target；lower_is_better；steps）；`af_unexpected_move_count`（side_effect；lower_is_better；count） |
| A08 `af_window` | `af_window_peak_ratio`（target；higher_is_better；ratio）；`af_window_latency_ms`（target；lower_is_better；ms）；`af_window_leak_ratio`（side_effect；lower_is_better；ratio） |
| A09 `af_search` | `af_focus_time_ms`（target；lower_is_better；ms）；`af_focus_error`（target；lower_is_better；steps）；`af_hunting_count`（side_effect；lower_is_better；count） |
| S01 `init_gain` | `init_ready_time_ms`（target；lower_is_better；ms）；`version_match_flag`（target；higher_is_better；flag）；`gain_index_match_flag`（target；higher_is_better；flag）；`unexpected_reset_count`（side_effect；lower_is_better；count） |
| S02 `bypass` | `bypass_readback_confirm_flag`（target；higher_is_better；flag）；`restore_error`（target；lower_is_better；code8）；`restore_latency_ms`（target；lower_is_better；ms）；`bypass_artifact_count`（side_effect；lower_is_better；count） |
| S03 `iq_load` | `iq_load_confirm_flag`（target；higher_is_better；flag）；`calibration_match_flag`（target；higher_is_better；flag）；`sensitive_target_error`（target；lower_is_better；code8）；`calibration_artifact_count`（side_effect；lower_is_better；count） |
| S04 `dummy` | `dummy_interface_flag`（target；none；flag；仅诊断/能力标记；无画质副作用指标）；`controlled_ab`/`hardware_evidence` 恒 `unverified`、`side_effect=unmeasured` |
| S05 `day_night` | `day_night_switch_latency_ms`（target；lower_is_better；ms）；`day_night_state_match_flag`（target；higher_is_better；flag）；`day_night_chatter_count`（side_effect；lower_is_better；count） |

#### 13.5.2 真实日志观测列、独立参考、事件与最小有效序列（按现有模块文档/实现冻结）

下表是设备用户生成日志清单/CSV 的**输入契约**：`[values] columns` 必须逐项提供下列列（名称与单位精确匹配），并在逐帧 CSV 中填**原始逐帧观测值**；单位域同时受模块实现校验。除表中必需列外可追加模块允许的额外观测列（不得替代必需列）。缺列/单位不符/空值/越界/关键缺失字段按“缺证据原因”处理，至少使对应结论 `unverified`/`unmeasured`，绝不判提升。

时间窗口约定：`T = sync_tolerance_ms`；表中 `[a,b]` 均为闭区间（含端点），`[a,b)` 与 `[a,+∞)` 按数学半开/无界区间；事件与帧时间一律为同一场景原点的 `time_ms`，禁止用帧号/行号相同替代时间依据。

| 族 / token | 真实必需观测列（`[values] columns`：unit，域/约束） | 必需独立参考（节名：字段与要求） | 事件、相对时间对齐与最小有效序列 | 典型缺证据/无效原因（前缀） |
|---|---|---|---|---|
| I07 `rgbir` | `ir_capability_flag`：flag（0/1）；`ir_illumination_readback_flag`：flag（0/1）；`normal_mode_contamination_flag`：flag（0/1）。三个 flag 列在**同一臂全部有效帧必须一致**（不可前 0 后 1）；**缺列不推导、无文本/设备名回退**（结构化加固）；附加测量列可另声明并按键名量化（如 `ir_leakage`、`color_cast`、`visible_loss`、`noise`，单位随声明） | `reference.hardware_spec`：`present=yes, valid=yes, independent=yes`，`source` 非空，`missing_reason` 空；可选结构化 `value`（有 `value` 时 `unit` 必填；仅 `unit=flag` 时解释为 0/1 能力规格）；`expected`/设备名/来源/场景/配置文本只作追溯元数据，不参与能力或照明判定 | 至少 1 个合法事件；至少各有 1 条 A/B 帧；硬件证据需要存在 `kind=capability` 事件且至少 1 条 B 帧按 `time_ms` 相对该事件对齐（事件时间≠帧号）；`controlled_ab` 恒 `unverified`；最小有效：A/B 各≥1 帧、三 flag 有效且整臂一致、capability 事件+B 对齐帧（硬件确认还需 `provenance=device_record` 且执行证据齐全）；确认仅为日志证据，不验证硬件来源 | `missing_arm_frames`、`missing_value:<flag>`、`unit_mismatch:<col>:expected=flag`、`inconsistent_flag_values:<col>:arm=<A或B>`、`missing_capability_log:no_capability_event`、`capability_event_not_aligned`、`events_not_aligned:no_aligned_b_frame`、`missing_reference:hardware_spec`、`invalid_reference`/`non_independent_reference`/`reference_missing_reason`、`no_ir_capability:ordinary_bayer`、`missing_evidence:<flag>:<reason>`、`missing_fields`/`frame_reference_*`；合成来源模块直调原因为 `synthetic_selfcheck_not_hardware_evidence`，最终 CLI 报告由 runner 覆盖为 `synthetic_selfcheck_hardware_evidence_unverified`（S04 DUMMY 为 `capability_only_unverified`） |
| A01 `ae_stats` | `ae_stats_reported_luma`：code8，[0,255]；`ae_stats_observed_luma`：code8，[0,255]；`ae_stats_latency_ms`：ms，≥0；`ae_stats_clip_pct`：%，[0,100]。每帧须满足 `abs(reported_luma-observed_luma) <= 4.0 code8`；**输出指标 `ae_luma_error`/`ae_clip_pct` 不是输入列** | `reference.target_luma`：`present/valid/independent=yes`，`source` 非空，`missing_reason` 空，`has_value` 有限且∈[0,255]，`unit=code8` | 取首个 `kind∈{perturbation,stimulus,restore,settle,query,reference}` 且 `arm=both` 的事件；A/B 按 `time_ms` 最近配对（`abs(tA-tB)<=sync_tolerance_ms`），配对时间 `t_pair=(tA+tB)/2`；至少 1 对 post 配对落在 `[event.time_ms, event.time_ms+tol]`；post 配对（`t_pair>=event.time_ms`）至少 **3 对**；最小有效=事件+3 对 post 配对、4 列逐帧有效/一致、参考与帧参考证据齐全、执行证据 OK | `missing_observation_column:ae_stats_reported_luma/ae_stats_observed_luma/ae_stats_latency_ms/ae_stats_clip_pct`、`observation_unit_mismatch`、`missing_reference:target_luma`、`reference_not_present`/`reference_not_valid`/`reference_not_independent`/`reference_missing_reason`、`missing_required_event`、`event_not_aligned`、`short_sequence`、`stats_inconsistent`、`missing_fields`、执行 `missing_execution_evidence`/`execution_evidence_not_effective`/`execution_evidence_contradicted`；`log_format_invalid` |
| A02 `ae_control` | `ae_control_luma`：code8，[0,255]（逐帧独立主体/区域平均亮度；**不是** `ae_settle_time_ms`/`ae_luma_error`/`ae_oscillation_count` 输出指标） | `reference.target_luma`：同上 `present/valid/independent=yes`、`source`、`missing_reason` 空、`has_value∈[0,255]`、`unit=code8` | 取首个 `kind∈{perturbation,stimulus}` 且 `arm=both` 事件；A/B 最近时间配对；至少 1 对 post 在 `[E,E+T]`；post 配对≥**3 对**；**双臂**均须在 post 配对中达到连续 2 对 `abs(luma-target)<=8.0 code8`（否则 settle 无效/unverified）；最小有效=事件+3 对 post+双臂各连续 2 对达标+参考/帧参考/执行证据齐全 | `missing_observation_column:ae_control_luma`、`unit_mismatch`、`missing_reference:target_luma`、`missing_required_event`、`event_not_aligned`、`short_sequence`、`target_metric_invalid:ae_settle_time_ms:not_settled_within_log:arm_a/arm_b`、`missing_fields`、执行证据原因、`log_format_invalid` |
| A03 `ae_flicker` | `ae_flicker_band_luma`：code8，[0,255]（每臂 post 均值须≥4.0）；`ae_flicker_stripe_delta`：code8，[0,255]；`ae_flicker_update_latency_ms`：ms，≥0；`ae_flicker_underexposure_pct`：%，[0,100]（**不是** `flicker_band_amplitude`/`flicker_update_latency_ms`/`underexposure_pct` 输出指标） | `reference.flicker_source`：`present/valid/independent=yes`，`source` 非空，`missing_reason` 空，`has_value` 有限且 `>0`，`unit=Hz`，`has_time_ms` 有限且 `abs(ref.time_ms-event.time_ms)<=sync_tolerance_ms` | 取首个 `kind∈{perturbation,stimulus,reference}` 且 `arm=both` 事件；A/B 最近时间配对，post 配对≥**4 对**，至少 1 对在 `[E,E+T]`；首末 post 配对时间跨度 `>= 2.0*1000.0/frequency_hz` ms（至少 2 个频闪周期）；4 列逐帧有效；最小有效=事件+4 对 post 且覆盖≥2 周期、频闪带均值≥4、参考/帧参考/执行证据齐全 | `missing_observation_column:ae_flicker_band_luma/ae_flicker_stripe_delta/ae_flicker_update_latency_ms/ae_flicker_underexposure_pct`、`reference_time_unaligned:flicker_source`、`reference_value_missing`/`reference_unit_mismatch`、`missing_required_event`、`event_not_aligned`、`short_sequence`、`insufficient_illumination_coverage`、`degenerate_flicker_band:arm=...`、`missing_fields`、执行证据原因 |
| A04 `ae_policy` | `ae_policy_subject_luma`：code8，[0,255]；`ae_policy_highlight_luma`：code8，[0,255]；`ae_policy_highlight_clip_pct`：%，[0,100]（**不是** `backlight_subject_error`/`strategy_settle_time_ms`/`highlight_clip_pct` 输出指标） | `reference.target_luma`：`present/valid/independent=yes`、`source`、`missing_reason` 空、`has_value∈[0,255]`、`unit=code8` | 取首个 `kind∈{perturbation,stimulus}` 且 `arm=both` 事件；A/B 最近时间配对；post 配对≥**3 对**、至少 1 对在 `[E,E+T]`；双臂各连续 2 对 `abs(subject_luma-target)<=8.0`（否则 `not_settled_within_log`）；最小有效=事件+3 对 post+双臂连续达标+参考/帧参考/执行证据齐全 | `missing_observation_column:ae_policy_subject_luma/ae_policy_highlight_luma/ae_policy_highlight_clip_pct`、`unit_mismatch`、`missing_reference:target_luma`、`missing_required_event`、`event_not_aligned`、`short_sequence`、`target_metric_invalid:strategy_settle_time_ms:not_settled_within_log:arm_a/arm_b`、`missing_fields`、执行证据原因 |
| A05 `awb_stats` | `awb_chroma_error`：code8，有限≥0；`awb_stats_latency_ms`：ms，有限≥0；`neutral_cast_error`：code8，有限≥0。三列均为外部独立逐帧测量；输出指标同名但取 post 窗口均值（仍须给逐帧原始值） | `reference.neutral_target`：`present/valid/independent=yes`、`source` 非空、`missing_reason` 空；若带 `value` 则须单位非空/有限（`kind` 可写 `neutral_target`） | 取首个 `kind∈{perturbation,stimulus}` 且 `arm=both` 事件 E；每臂必须有至少 1 帧 `time_ms∈[E-T,E]`（pre_anchor）和至少 1 帧 `time_ms∈[E,E+T]`（post_anchor）；post 测量窗 `[E,E+5000]`，并在严格晚于 E 的最近 `perturbation/stimulus/restore` 事件前关闭；每臂每指标窗内≥1 帧有效；最小有效=每臂 pre+post 锚各≥1 帧、窗内三列有效、参考/帧参考/执行证据齐全 | `missing_observation_column:<col>`、`observation_unit_mismatch:<col>`、`missing_reference:neutral_target`、`reference_not_present`/`reference_invalid`/`reference_not_independent`/`reference_missing_reason`、`missing_perturbation_event`、`event_not_shared_by_ab`、`event_not_aligned:arm=...:missing_pre_anchor/missing_post_anchor`、`reference_not_confirmed_in_frames`、`reference_missing_in_frames`、`missing_fields`、`execution_evidence_not_complete`、`target_metric_invalid:<id>`、`side_effect_not_measured`、`log_format_invalid` |
| A06 `awb_control` | **仅** `awb_chroma_error`：code8，有限≥0（逐帧独立色度误差序列）。`awb_settle_time_ms`/`awb_oscillation_count` 是分析器派生输出指标，**不得**作为输入列；即使声明也不会替代 `awb_chroma_error` 或影响判据 | `reference.neutral_target`：`present/valid/independent=yes`、`source` 非空、`missing_reason` 空；若带 `value` 须单位/有限有效 | 取首个 `kind∈{perturbation,stimulus}` 且 `arm=both` 事件 E；每臂 pre_anchor `[E-T,E]`、post_anchor `[E,E+T]` 各≥1 帧；post 窗 `[E,E+5000]`（被下一个严格晚于 E 的 `perturbation/stimulus/restore` 截断）；每臂 post 有效样本总数≥**2** 才可算 settle、≥**3** 才可算 oscillation；settle 取最后一次 `>3.0 code8` 之后首个 `<=3.0 code8` 样本相对 E 的毫秒时间（此后至窗末不得再超限；样本总数<2 无 settle，无候选为 `settle_not_reached`），oscillation 由相邻样本 `abs(Δ)>=0.5 code8` 的方向反转次数推导；最小有效=每臂 pre 锚≥1 帧 + post 窗≥3 个有效样本（settle 需总数≥2 且末尾保持 `<=3.0`；oscillation 需总数≥3）、参考/帧参考/执行证据齐全 | `missing_observation_column:awb_chroma_error`、`observation_unit_mismatch`、`missing_reference:neutral_target`、`reference_*`、`missing_perturbation_event`、`event_not_shared_by_ab`、`event_not_aligned:arm=...:missing_pre_anchor/missing_post_anchor`、`insufficient_post_event_samples_for_settle:arm=<A或B>`、`settle_not_reached:arm=<A或B>`、`insufficient_post_event_samples_for_oscillation:arm=<A或B>`、`side_effect_not_measured`、`missing_fields`、`execution_evidence_not_complete`、`log_format_invalid` |
| A07 `af_query` | `af_query_request_ms`：ms，≥0；`af_query_response_ms`：ms，≥0（每个对齐查询帧须 `response>=request`，容差 1e-9 ms）；`af_position_reported_steps`：steps；`af_motor_position_steps`：steps（该臂全部帧须有效，用于副作用移动计数）；**不是** `af_query_latency_ms`/`af_position_report_error`/`af_unexpected_move_count` 输出列 | `reference.af_target`：`present/valid/independent=yes`、`source` 非空、`missing_reason` 空、`has_value` 有限、`unit=steps` | 至少一个 `kind=query` 且 arm 适用于 A（`both`/`A`）的事件，以及至少一个适用于 B（`both`/`B`）的事件；每臂至少 1 帧 `abs(frame.time_ms-event.time_ms)<=tol` 与该查询事件对齐；每个对齐查询帧 `abs(motor-ref.value)<=2.0 steps`（否则失锁）；最小有效=查询事件+每臂≥1 对齐查询帧+全部帧马达位置有效+4 列齐全+参考/帧参考/执行证据齐全 | `missing_value_column:af_query_request_ms/af_query_response_ms/af_position_reported_steps/af_motor_position_steps`、`missing_query_event:arm=...`、`unaligned_query_frame`、`invalid_timing:response_before_request`、`not_locked`、`stable_flag_contradicted_by_actual_position`、`missing_reference:af_target`/`reference_value_missing`/`reference_unit_mismatch`、`missing_fields`、`frame_reference_*`、`side_effect_unmeasured`、`log_format_invalid` |
| A08 `af_window` | `af_window_start_steps`：steps；`af_window_end_steps`：steps；`af_window_in_peak`：ratio；`af_window_total_peak`：ratio；`af_window_out_energy`：ratio；`af_window_total_energy`：ratio。窗口须 `end-start>0`，目标在窗内、A/B 窗一致；统计须 `in_peak>=0`、`total_peak>0`、`in_peak<=total_peak`、`out_energy>=0`、`total_energy>0`、`out_energy<=total_energy`；**不是** `af_window_peak_ratio`/`af_window_latency_ms`/`af_window_leak_ratio` 输出列 | `reference.af_target`：`present/valid/independent=yes`、`source` 非空、`missing_reason` 空、`has_value` 有限、`unit=steps` | 清单必须恰有 **1 个** `kind∈{perturbation,stimulus}` 且 `arm=both` 的共享扰动事件；每臂取 `[E,E+T]` 内最早响应统计行；每臂该行 6 列全部有效；最小有效=唯一扰动事件+每臂≥1 响应行（6 列有效、窗口合法、目标在窗内）+参考/帧参考/执行证据齐全 | `missing_value_column:af_window_start_steps/...`、`missing_reference:af_target`/`reference_value_missing`/`reference_unit_mismatch`、`missing_perturbation_event`、`ambiguous_perturbation_event`、`unaligned_window_row:arm=...`、`wrong_window:...`、`invalid_window_config`、`window_config_mismatch`、`invalid_window_stats`、`missing_fields`、`frame_reference_*`、`side_effect_unmeasured`、`log_format_invalid` |
| A09 `af_search` | `af_motor_position_steps`：steps（**该臂全部帧**均须有效有限；相位窗用于目标，全部帧用于 hunting 副作用）。**不是** `af_focus_time_ms`/`af_focus_error`/`af_hunting_count` 输出列 | `reference.af_target` 必须 `present/valid/independent=yes`、`source` 非空、`missing_reason` 空；近/远靶目标值按优先级解析：① `expected` 文本含 `near_steps=<n>;far_steps=<n>`（亦接受 `near=<n>;far=<n>`，`,`/空格/大小写不敏感）；② `expected` 仅一键且 reference 自身有 `value`+`unit=steps` 时补另一侧；③ `expected` 不含近/远键时用额外独立参考 `reference.af_target_near` 与 `reference.af_target_far`（各自 `present/valid/independent=yes`、`source`、`missing_reason` 空、`value` 有限、`unit=steps`，仅一额外参考时可用自身 `value` 补另一侧）；近/远值必须有限且互不相同 | **两个独立相位事件**：清单必须恰有 1 个 `kind∈{perturbation,stimulus}`、`arm=both` 且 id（不区分大小写）含 `near` 的事件，以及恰有 1 个同样条件且 id 含 `far` 的事件；id 同时含 `near` 与 `far` 为 `ambiguous_near_far_event`，缺失/多个分别为 `missing_near_far_event`/`ambiguous_near_far_events`，两事件 `time_ms` 差≤1e-9 为 `invalid_timing:near_far_events_same_time`；较早事件定义相位窗 `[early.time_ms, late.time_ms)`，较晚事件定义 `[late.time_ms,+∞)`；每臂每相位≥1 帧，且最早相位帧相对相位事件延迟 `<=sync_tolerance_ms`；相位内按时间顺序要求**最后一段连续锁定** `abs(position-phase_target)<=2.0 steps`（收敛帧=该末段首帧），否则 `not_converged:arm=...:phase=...`；最小有效=2 个不同时刻 near/far 事件+每臂每相位≥1 帧且收敛+全部帧马达位置有效+参考有效 | `missing_value_column:af_motor_position_steps`、`missing_near_far_reference:af_target_near`、`invalid_near_far_reference:expected_partial_near_far_keys/identical_near_far_steps`、`missing_reference:af_target`/`reference_*`、`missing_near_far_event:phase=near/far`、`ambiguous_near_far_events:phase=...`、`ambiguous_near_far_event`、`invalid_timing:near_far_events_same_time`、`missing_phase_frames:arm=...:phase=...`、`unaligned_phase_start:arm=...:phase=...`、`not_converged:arm=...:phase=...`、`missing_motor_readback`、`missing_fields`、`frame_reference_*`、`side_effect_unmeasured:...`、`log_format_invalid` |
| S01 `init_gain` | `init_ready_time_ms`：ms，≥0；`version_match_flag`：flag（0/1）；`gain_index_match_flag`：flag（0/1）；`unexpected_reset_count`：count（非负整数）。这些同时是输出指标名，但输入必须提供逐帧原始观测值 | `reference.expected_state`：`present/valid/independent=yes`、`source` 非空、`missing_reason` 空；可选 `expected` 文本（版本/增益索引/初始化期望）；若带 `value` 须单位/有限有效 | 事件优先级 `stimulus` > `settle` > `query` > `capability` > `perturbation` > `restore` > `reference`（只取 `arm != none`）；每臂取 `abs(frame.time_ms-event.time_ms)<=sync_tolerance_ms` 的最近帧，须存在 A/B 对齐帧；优先取两臂对齐且 4 列全有效的事件；最小有效=1 个事件+每臂≥1 对齐帧+4 列有效+参考与帧参考/执行证据齐全；`controlled_ab` 恒 `unverified`（`controlled_ab_not_applicable:init_gain_state_only`），只作状态/执行证据 | `missing_reference:expected_state`、`reference_*`、`missing_value_column:<id>`、`unit_mismatch:<id>`、`missing_value:<id>:arm=...`、`invalid_value_domain:<id>:arm=...`、`event_time_not_aligned`、`missing_fields`、`missing_execution_evidence`、`readback_ok_but_not_effective`、`version_mismatch:arm=b`、`gain_index_mismatch:arm=b`、`unexpected_reset_count`、`init_ready_timeout`、`log_format_invalid` |
| S02 `bypass` | `bypass_readback_confirm_flag`：flag（0/1）；`restore_error`：code8，[0,255]；`restore_latency_ms`：ms，≥0；`bypass_artifact_count`：count（非负整数）。同名输出指标由这些逐帧原值汇总/判定 | `reference.restore_reference`：`present/valid/independent=yes`、`source` 非空、`missing_reason` 空；若带 `value` 须单位/有限有效 | 事件优先级 `restore` > `settle` > `perturbation` > `stimulus` > `query` > `capability` > `reference`（仅 `arm != none`）；每臂取 `abs(frame.time_ms-event.time_ms)<=sync_tolerance_ms` 最近帧，优先两臂对齐且 4 列有效的首事件；最小有效=1 个事件+每臂≥1 对齐行+4 列有效+参考/帧参考/执行证据齐全；旁路/恢复阈值：B bypass 确认=1、恢复延迟≤1000ms、restore_error 变化≥0.5 code8/延迟变化≥1.0ms 才计分；旁路成功本身不算改善 | `missing_reference:restore_reference`、`reference_*`、`missing_value_column:<id>`、`unit_mismatch`、`missing_value`、`invalid_value_domain`、`event_not_aligned`、`missing_fields`、`missing_execution_evidence`、`readback_ok_but_not_effective`、`contradiction:readback_applied_mismatch`、`bypass_readback_not_confirmed:arm_b`、`restore_latency_timeout`、`side_effect_not_measured`、`log_format_invalid` |
| S03 `iq_load` | `iq_load_confirm_flag`：flag（0/1）；`calibration_match_flag`：flag（0/1）；`sensitive_target_error`：code8，[0,255]；`calibration_artifact_count`：count（非负整数）。输入逐帧原始值，输出由模块汇总/判定 | `reference.calibration_expected`：`present/valid/independent=yes`、`source` 非空、`missing_reason` 空；可选 `expected` 文本（版本/校验和/敏感靶期望）；若带 `value` 须单位/有限有效 | 事件优先级 `stimulus` > `settle` > `query` > `perturbation` > `restore` > `capability` > `reference`（仅 `arm != none`）；每臂取 `abs(frame.time_ms-event.time_ms)<=sync_tolerance_ms` 最近帧；最小有效=1 个事件+每臂≥1 对齐行+4 列有效+参考/帧参考/执行证据齐全；B 加载确认/校验匹配须为 1，`sensitive_target_error` 变化≥0.5 code8 才显著（加载成功本身不判改善） | `missing_reference:calibration_expected`、`reference_*`、`missing_value_column:<id>`、`unit_mismatch`、`missing_value`、`invalid_value_domain`、`event_not_aligned`、`missing_fields`、`missing_execution_evidence`、`readback_ok_but_not_effective`、`iq_load_not_confirmed:arm_b`、`calibration_mismatch:arm_b`、`side_effect_not_measured`、`log_format_invalid` |
| S04 `dummy` | `dummy_interface_flag`：flag（0/1，仅诊断/能力标记） | 无必需参考；若声明参考须满足通用格式合法性 | 事件优先级 `capability` > `query` > `stimulus` > `settle` > `perturbation` > `restore` > `reference`（仅 `arm != none`）；可按时间窗对齐取最近帧，最小可用观测=每臂≥1 对齐帧且 flag 有效；但无论有效或缺失/格式非法，`controlled_ab` 与 `hardware_evidence` **恒 `unverified`（`capability_only_unverified`）**、`side_effect` 恒 `unmeasured`（`not_applicable:capability_only_no_quality_side_effect`），不产生任何质量收益 | `missing_value_column:dummy_interface_flag`、`unit_mismatch`、`missing_value`、`invalid_value_domain`、`log_format_invalid`；固定 `capability_only_unverified` |
| S05 `day_night` | `day_night_switch_latency_ms`：ms，≥0；`day_night_state_match_flag`：flag（0/1）；`day_night_chatter_count`：count（非负整数）；输入逐帧原始值 | `reference.day_night_scene`：`present/valid/independent=yes`、`source` 非空、`missing_reason` 空；可选 `expected` 文本（场景转换期望）；若带 `value` 须单位/有限有效 | 事件优先级 `perturbation` > `stimulus` > `restore` > `settle` > `query` > `capability` > `reference`（仅 `arm != none`）；每臂取 `abs(frame.time_ms-event.time_ms)<=sync_tolerance_ms` 最近帧；最小有效=1 个事件+每臂≥1 对齐行+3 列有效+参考/帧参考/执行证据齐全；规则：B `state_match=0` 且 A=1→`worse`；**B=0 且 A=0→`unverified`（`day_night_target_state_not_matched`，两臂都未达目标不算无变化）**；B=1 且 latency>1000ms→`unverified`（`day_night_switch_timeout`）；否则按状态匹配（0/1 变化）+延迟变化≥1.0ms 计分；side_effect chatter B>0→`cost` | `missing_reference:day_night_scene`、`reference_*`、`missing_value_column:<id>`、`unit_mismatch`、`missing_value`、`invalid_value_domain`、`event_not_aligned`、`missing_fields`、`missing_execution_evidence`、`readback_ok_but_not_effective`、`day_night_target_state_lost`、`day_night_target_state_not_matched`、`day_night_switch_timeout`、`side_effect_not_measured`、`log_format_invalid` |

#### 13.5.3 四个重点语义（A09 / A06 / S05 / I07）

- **A09 `af_search` 必须是两相事件**：清单必须同时有独立的 near 相位事件和 far 相位事件（均 `kind∈{perturbation,stimulus}`、`arm=both`，id 分别含 `near`/`far` 且不同时含两者），两事件时间不同；不能用单个 `near_far_target_switch` 事件或把 near/far 写进同一个 id 代替。两事件将时间轴划为两个相位窗：较早事件到较晚事件前为第一相位，较晚事件起为第二相位；每臂两相位都要有帧、最早相位帧延迟≤`sync_tolerance_ms`，相位末尾必须连续锁定在各自目标 `±2.0 steps` 内。近/远靶目标值须按 §13.5.2 优先级提供（推荐用 `reference.af_target_near`/`reference.af_target_far` 两个结构化参考或 `expected=near_steps=<n>;far_steps=<n>`；仅一个 `value` 无法表示两个不同目标）；输入只给 `af_motor_position_steps` 逐帧位置，`af_focus_time_ms`/`af_focus_error`/`af_hunting_count` 由分析器导出。
- **A06 `awb_control` 必须给逐帧误差序列**：`[values] columns` 只填 `awb_chroma_error`（code8，逐帧独立中性测量误差），分析器自行计算 `awb_settle_time_ms` 和 `awb_oscillation_count`；不要填生成器旧式的 `awb_settle_time_ms`/`awb_oscillation_count` 列，也不要填一个固定最终误差代替时间序列。每臂在换光事件前后锚窗各≥1 帧、事后窗 `[E,E+5000]`（被下一个 `perturbation|stimulus|restore` 截断）内至少 3 个有效样本；settle 取最后一次 `>3.0 code8` 之后首个 `<=3.0 code8` 样本的时间（其后至窗末不得再超限；样本总数需≥2，无候选则 `settle_not_reached:arm=<A|B>`）；振荡由相邻 `|Δ|>=0.5 code8` 的方向反转推导（样本总数需≥3）；`stable`/自报振荡列不参与。
- **S05 `day_night` 两臂都未达目标不算无变化**：若 A/B 的 `day_night_state_match_flag` 均为 0，必须返回 `controlled_ab=unverified`、原因 `day_night_target_state_not_matched`，不得判 `no_significant_change`；只有目标状态已达成/可比（如 B=1 或 B 优于/劣于 A，且延迟未超 1000ms）后，才按状态匹配变化与延迟变化阈值（≥1.0ms）给出 `improved`/`worse`/`no_significant_change`；B=0 且 A=1 为 `worse`，B 匹配=1 但延迟>1000ms 为 `day_night_switch_timeout` unverified；B 抖动由 `day_night_chatter_count` 独立标 `cost`。
- **I07 `rgbir` 必须整臂标志一致且只用结构化观测列**：三个契约 flag 列（`ir_capability_flag`、`ir_illumination_readback_flag`、`normal_mode_contamination_flag`）在同一臂的所有有效帧中各自必须为同一 0/1 值；不能在同一个 run 里前段写 0、后段写 1 作为“状态变化”（会触发 `inconsistent_flag_values:<col>:arm=A|B` 使对应指标无效、副作用 `unmeasured`）；要表达不同阶段请拆成独立 run/用例。已移除全部自由文本扫描和缺列回退：三列缺任一即对应指标无效、硬件证据 `unverified`、污染缺列副作用 `unmeasured`；设备名/来源/场景/配置/`expected` 文本不能替代结构化观测或推断 Bayer/RGBIR/IR 照明。`controlled_ab` 恒 `unverified`；合成来源 `hardware_evidence` 恒 `unverified`（模块直调原因 `synthetic_selfcheck_not_hardware_evidence`；最终 CLI 报告由 runner 覆盖为 `synthetic_selfcheck_hardware_evidence_unverified`）；即使 `device_record` 也仅为日志声明，不验证硬件来源。

**其余并行职责与目录边界（15 族分析器、`tools/synth_trace` 生成器、`src/trace_io` 与独立 QA `tests/qa_trace` 均已合入）**：

- **解析与 CLI/输出组**：独占 `src/trace_io/**`、`tests/trace_io/**`、`docs/trace_io.md`，目标 `isp_eval_trace_io`，实现 `isp_eval_trace_run_file()`、固定 manifest/CSV 解析、模块库可用性检查（缺库退出 3 不写报告）、15 族 dispatch 和 trace `summary.txt`/`metrics.csv` 输出。可与 15 族并行；不得改 image `run` 行为或旧报告。
- **AE 组（A01–A04）**：独占 `src/trace_ae_stats/**`、`src/trace_ae_control/**`、`src/trace_ae_flicker/**`、`src/trace_ae_policy/**` 及对应 test/docs；目标 `isp_eval_trace_<token>`。
- **AWB 组（A05–A06）**：独占 `src/trace_awb_stats/**`、`src/trace_awb_control/**` 及对应 test/docs。
- **AF 组（A07–A09）**：独占 `src/trace_af_query/**`、`src/trace_af_window/**`、`src/trace_af_search/**` 及对应 test/docs。
- **S 组（S01–S05）**：独占 `src/trace_init_gain/**`、`src/trace_bypass/**`、`src/trace_iq_load/**`、`src/trace_dummy/**`、`src/trace_day_night/**` 及对应 test/docs。
- **RGBIR 组（I07）**：独占 `src/trace_rgbir/**` 及对应 test/docs；仅能力/硬件证据，无画质收益。
- **生成器组**：独占 `tools/synth_trace/**`、`tests/synth_trace/**`、`docs/synth_trace.md`，目标 `isp_eval_synth_trace`；生成显式 `synthetic_selfcheck` 日志/CSV/参考夹具，覆盖正常、副作用、无变化、缺参考/缺失字段/未对齐、DUMMY 能力标记等；不得伪称真实设备记录或预置假改善。
- **独立 QA 组**：独占 `tests/qa_trace/**`、`docs/qa_trace.md`；已合入，真实 CLI 15 族 45 正例 + 340 负例全部通过，三类结论分离，缺参考/未对齐/`stable` 自证/DUMMY 负例和既有全量测试无回归。

### 13.6 CMake/目录约定与最终验证基线

- 顶层 `ISP_EVAL_TRACE_STREAMS` 冻结 15 个 stream token；自动发现可选 `src/trace_<token>` / `tests/trace_<token>`、`src/trace_io` / `tests/trace_io`、`tools/synth_trace` / `tests/synth_trace`、`tests/qa_trace`。目录不存在时安全跳过，不破坏 image run/旧测试；各组只在自己的目录新增 CMakeLists，不改公共表（CMake 可用性接线由集成层按既有可选 target 模式维护）。
- CLI 的 `trace` 路由与 `ISP_EVAL_CLI_HAVE_TRACE_IO` 条件编译已启用：`src/trace_io` 目标已链接，`isp_eval trace --manifest <path> --out <dir>` 实际可用，生成 `summary.txt`/`metrics.csv`（无图像 crops）；缺模块库时 runner 诚实报不可用并退出 3、不写报告。
- 最终 v0.5.0 集成验证：构建零告警，CTest **242/242 通过、0 failed、0 skipped**；15 个 trace 族目标在 CMake 中全部 `enabled` / `ISP_EVAL_TRACE_IO_HAVE_*=1`，15 个 `qa_trace.<token>` 均实际执行而非跳过，`qa_trace.expected_table` 通过。真实 CLI 复核：45 个日志场景（15 族 ×3）全部与冻结矩阵一致、`hardware_evidence` 45/45 为 `unverified`、`controlled_ab` 与 `side_effect` 分列；QA `tests/qa_trace` 实际执行 45 正例 + 340 负例 = 385 次真实 CLI 运行全部通过；旧 77 个图像场景（19+15+16+27）与 161 个旧负例（13+25+29+94）全部通过，既有 25 个图像模块与旧交付物无回归。
- 真实同源数据接入：图像端由用户提供同源同场景同帧范围的外部 OFF/ON 输出（NV12/PPM；v0.4 九模块按 §12 提供独立目标参考），日志端由用户提供设备日志清单/逐帧 CSV 与独立参考/事件并按 §13.2–§13.5 生成；仓库不包含真实数据集，全部内置样本/QA 均为 `synthetic_selfcheck`。25 个图像模块是输出域文件级评估，15 个日志族是本地日志证据评估，**不是 40 项实机画质或硬件验收**；v0.5.0 已通过集成与独立 QA 验收（242/242），v0.6.0 保留全部既有检查并通过 HTML 报告相关检查（273/273，见 §14）；v0.7.0 保留全部 273 项并通过 `false_color` 874 项检查（见 §15），验收范围仅限本仓库文件/日志证据自检。

### 13.7 短示例与最终状态

- `docs/trace_example.ini`、`docs/trace_example_frames.csv`、`docs/trace_example.md` 提供 trace schema 1 的**可生成、按真实逐帧观测列**示例：A02 `ae_control` 使用 `ae_control_luma`（code8），事件为 `light_step@1000ms` 与晚段 `settle_check@1160ms`（各帧事件引用均在 ±`sync_tolerance_ms` 内）；`docs/trace_example.md` 还给出 A06 逐帧 `awb_chroma_error`、A09 双相位 near/far 事件与参考、S05 两臂未达目标不算无变化、I07 整臂结构化 flag 的短片段。
- 示例使用 `provenance = synthetic_selfcheck`，**只说明格式/观测契约，不是实际设备项目或真机验收证据**。真实 CLI 已验证 `docs/trace_example.ini`：`log_format=valid`、`controlled_ab=improved`（`ae_settle_time_ms 120→40 ms`、`ae_luma_error 11.833→6.667`）、`side_effect=clean`、`hardware_evidence=unverified`（最终 CLI 报告原因 `synthetic_selfcheck_hardware_evidence_unverified`），3 项指标全部有效。
- 当前实际可用命令：`powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean`；`.\build\dev\src\cli\isp_eval.exe --version`（0.8.0）；`.\build\dev\src\cli\isp_eval.exe run --manifest <清单> --out <报告目录>`；`.\build\dev\src\cli\isp_eval.exe trace --manifest docs\trace_example.ini --out build\trace_example_out`；`.\build\dev\src\cli\isp_eval.exe report --input <报告目录> --out <新HTML文件>`；五个生成器 `isp_eval_synth`（19 例）、`isp_eval_synth_detail`（15 例）、`isp_eval_synth_optics`（16 例）、`isp_eval_synth_render`（27 例）、`isp_eval_synth_trace`（45 例）分别用 `--out <目录>` 生成合计 122 个合成自检场景。
- 所有 trace 样本/报告均仅属本地日志/合成自检：`synthetic_selfcheck` 一律在最终 CLI 报告中输出 `hardware_evidence=unverified`，原因 `synthetic_selfcheck_hardware_evidence_unverified`（S04 DUMMY 为 `capability_only_unverified`；模块直调内部原因码以各模块文档为准，与 CLI 报告不同）；`provenance=device_record` 也只是用户日志声明，不验证硬件/来源真实性；不代表真实 ISP、RAW 内部处理、寄存器/标定或设备闭环收益。

### 13.8 解析与公共 API 表达能力核对（最终状态与保留限制）

**表达能力与已验证结论（对照 `include/isp_eval/trace.h` 公共结构）**：

- **22 核心列与扩展观测列可表达且已验证**：`trace_schema/module` → `isp_eval_trace_document`；第 2–22 列一一对应 `isp_eval_trace_frame` 的 `frame_index/time_ms+time_valid/arm/source/device/scene/config_requested/config_readback/config_applied/effective/readback_ok/stable/event_id/event_kind/event_time_ms+event_time_valid/perturbation/reference_present/reference_valid/reference_independent/reference_missing/missing_fields`；清单 `[event.<id>]`、`[reference.<name>]`、`[values]` 分别映射到 `events[16]`、`references[8]`、`values[16]` 与 `frames[]`。15 族所需扩展列最多 A08 6 列（≤16 上限），全部为有限 `double` + `value_valid[]`，单位由 `[values] units` 声明。
- **最终 IO 修复已落地**：`[reference.<name>]` 的存储名只剥离一次 `reference.` 前缀为裸名（拒绝空/重复/歧义名），使 A01–A09 与 S/RGBIR 参考均正确消费，并允许模块文档规定的 `[event, next_event)` 相位窗（A09 near/far）；I07 改为纯结构化三列观测（无自由文本扫描、无缺列回退）；生成器 45 例与独立 QA 使用真实原始观测列/双相位/整臂 flag/S05 双匹配。真实 CLI 45/45 正例、340/340 负例与示例均通过；此前各项阻断均已解除，当前 15 族无剩余解析或 API 不可表达阻断。

**保留限制（能力边界，不是待修复阻断）**：

1. **B4 帧级多参考限制**：`isp_eval_trace_frame` 只有一组 `reference_present/valid/independent/reference_missing`；A09 可同时使用主参考 `af_target` 与 `af_target_near`/`af_target_far` 等多个参考，但帧级字段只能表达主参考/总体参考状态，额外参考的 present/valid/independent 在清单级 `references[]` 检查；**无法逐帧分别表达每个参考的缺失状态**。当前 A09 按主参考/总体逐帧状态与清单级 near/far 参考工作；若未来要求逐帧多参考状态，需要扩展 frame 字段或采集约定。
2. **硬件声明仅为日志证据，不验证来源**：所有模块以 `provenance == "device_record"` 字符串作为进入硬件证据判定的门槛；`provenance`、`source`、`device`、`scene` 是无签名自由文本，公共 API 无设备身份认证、日志签名、链式完整性或物理硬件校验。任何自写日志填 `device_record` 且字段自洽都可能得到 `hardware_evidence=confirmed`，这只证明**日志声明内部一致**，不代表真实设备执行、真实传感器存在、RAW 内部处理、寄存器/标定或设备闭环。`synthetic_selfcheck` 由 runner 无条件强制 `hardware_evidence=unverified`，最终 CLI 报告原因 `synthetic_selfcheck_hardware_evidence_unverified`（S04 DUMMY 为 `capability_only_unverified`），即使日志存在矛盾或未生效也不会输出 `contradicted`/`not_confirmed`；真实硬件/来源核验需设备桥、签名采集链路或独立审计，超出纯文件 C11 层。
3. **S04 `dummy` 仅占位**：`dummy_interface_flag` 只作能力/接口标记；`controlled_ab` 与 `hardware_evidence` 恒 `unverified`（格式有效时 `capability_only_unverified`）、`side_effect` 恒 `unmeasured`；不产生任何画质收益，也不验证真实 DUMMY 设备行为或接口实现。
4. **字段长度与文本编码**：`source/device/scene` 固定 `ISP_EVAL_ID_MAX=128`、`config_*`/`expected` 256、`reference.source`/`paths` 1024、`missing_fields`/`reference_missing` 256 字节；超长字段应按格式错误拒绝或受截断限制。A09 near/far 参考优先推荐两个额外结构化参考（或在 `expected` 保留 `near_steps=...;far_steps=...` 原文），解析器已支持多参考与 `expected` 原文保留。
5. **验收边界**：25 个图像模块为输出域文件级 OFF/ON 评估，15 个日志族为本地设备日志证据评估，合计 40 族覆盖但**不是 40 项实机画质/硬件验收**；全部内置样本为 `synthetic_selfcheck`，真实同源素材需用户按其采集约定接入；所有报告仅作本地文件/日志自检，不代表真实 ISP、RAW 内部、寄存器/标定或真机画质；v0.5.0 已通过集成与独立 QA 验收（242/242），v0.6.0 保留全部既有检查并通过 HTML 报告相关检查（273/273，见 §14）；v0.7.0 保留全部 273 项并通过 `false_color` 874 项检查（见 §15），验收范围仅限本仓库文件/日志证据自检。

---

## 14. v0.6 离线 HTML 视觉报告（`report` 子命令，兼容追加）

本章为 v0.6.0 兼容追加：产品版本升至 `0.6.0`，`ISP_EVAL_CONTRACT_VERSION = 1`、图像清单 schema `1`、trace schema `1`、v0.5 报告文件格式、判据、指标与 `run`/`trace` 行为均保持不变，仅新增只读呈现层与 `report` 子命令（本节为历史版本记录）。完整说明、接口与安全边界见 [`html_report.md`](html_report.md)，独立 QA 见 [`qa_html.md`](qa_html.md)。

- **复用现有输出**：`report --input <现有报告目录> --out <新HTML文件>` 只读取 `<input>/summary.txt`、`<input>/metrics.csv` 与 `summary.txt` 中 `crop:` 行引用的 `<input>/crops/<roi>_{off,on,ab,diff}.ppm`。不读取 manifest/原图/原始 ISP 输出/参考图/trace CSV，不调用求值器/ISP/SDK，不重算指标或改变判定；旧 v0.5.0 报告目录直接兼容。
- **单文件离线**：输出单个 UTF-8 HTML（内联 CSS、无 JavaScript、无外链、无网络请求；CSP `default-src 'none'; img-src data:; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'`），局部 PPM 无损转为 PNG data URI 内嵌；重复运行确定性输出一致；移到独立目录可离线打开，无需报告目录/原图/辅助文件。
- **页面内容**：首屏用例/模块/结果/一句有数据的解释与来源徽章/横幅；合成自检明确标识且不写成通过/已核实；按报告真实字段展示主收益与代价、方向/单位/A 值与 B 值/差量、完整指标表、原始字段；图像按同 ROI 展示 OFF/ON/并排 AB/绝对差异图与比例说明并提供纯 CSS“查看原尺寸”；trace 的 `log_format`/`controlled_ab`/`hardware_evidence` 三轴、代价与缺失证据分别展示且不生成任何图片；无效指标显示 `—` 与原因；长表可折叠；小屏/暗色/打印可读；不跨单位评分、不补造阈值或时间序列。
- **缺图/错误/覆盖**：缺失、损坏、超限或路径非法的单张 crop 以“该图不可用：原因”占位且不阻断 HTML（不造图）；`crop_error` 原样呈现；格式/超限/不一致错误退出 `3` 且不写 HTML；`--out` 必须是新文件且父目录存在，拒绝覆盖任何已存在文件（包括输入 `summary.txt`/`metrics.csv`/`crops/*.ppm`）或目录，失败时删除半成品。
- **分享边界**：HTML 内嵌局部图与报告文本（可能含设备/场景/配置/参考来源等），对外分享前请自行审查截图与文本；报告不包含本机绝对路径、时间戳或无关原始文件。`report` 不改变 trace `hardware_evidence` 仅为本地日志字段一致性分类的边界，合成来源仍恒 `unverified`。
- **验证基线**：v0.6.0 干净构建零告警，全量 CTest **273/273 通过、0 failed、0 skipped**（v0.5.0 既有 242 项 + `html_report.*` 7 + `cli.report` 1 + `html_parse.*` 7 + `html_image.*` 7 + `html_qa.*` 9）；真实 CLI 覆盖 77 图像 + 45 日志报告的 `run`/`trace` → `report` 全部成功，178 个 ROI 共 712 张 crop 全部内嵌；删除原样本与原始报告目录后仅凭报告目录副本重渲染 122/122 字节一致；缺图/覆盖/路径穿越/中文转义/CSV 不一致等负例全部通过。
- **数据集元数据**：`docs/datasets/` 与 `datasets/catalog/` 仅记录公开来源、许可、署名与校验元数据/CSV；不包含也不下载第三方媒体，不是同源 ISP OFF/ON 开关对，不增加运行依赖或改变判据。

---

## 15. v0.7 兼容说明（`false_color` 有限修复，兼容追加）

本章为 v0.7.0 兼容追加：产品版本升至 `0.7.0`，`ISP_EVAL_CONTRACT_VERSION = 1`、图像清单 schema `1`、trace schema `1`、报告文件格式、全部指标定义/单位/顺序、既有门限与 `run`/`trace`/`report` 行为均保持不变；仅新增 `false_color` 的 A 侧假彩色度来源证据门控（`docs/false_color.md` §3.3/§4.2.1）。

- **行为变化**：A 侧假彩色度达到有效证据但不符合来源证据三条（边缘局部异常、相邻色度格交替、单相位主导）任一，且原判定会声称目标改善时，最终结论为 `unverified`，原因 `scene_not_triggered:ambiguous_primary_chroma`（`target_outcome=inconclusive`）；9 项已测指标的有效性/数值与已测 `side_effect`（`clean`/`cost`/`unmeasured` 及 guard 损失 note）完整保留。A=A、已测恶化、缺 guard 与真正无证据场景保持既有语义。
- **未改范围**：公共头、清单 schema、报告格式、HTML 报告协议、CLI 参数/退出码、其他模块（含 `luma_nr`/`chroma_nr`）与运行依赖均未改变；未改任何既有门限或旧测试期望（仅版本断言随 0.7.0 更新）。
- **验证**：v0.7.0 干净构建零告警，CTest **273/273 通过、0 failed、0 skipped**，`false_color.analysis` 874 checks；公开复验、对照数字与残留局限见 [`validation/false-color.md`](validation/false-color.md)；降噪未改说明见 [`validation/noise.md`](validation/noise.md)。
