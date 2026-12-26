# isp-eval 公共契约（contract = 1 / manifest schema = 1）

本文件与 `include/isp_eval/*.h` 共同冻结首批并行开发的接口、数据格式、输入清单、报告输出、目录与目标边界。由 W1 维护；任何一路若发现必须改动公共头/清单字段/输出格式，先向 W1 提出，由 W1 统一更新并升版本号，不得各自修改。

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
| lsc（v0.3 接口 / `isp_eval_lsc`） | NV12 单帧（`frame_count=1, warmup_frames=0`）；仅输出域，不能认证 RAW 内部 LSC 网格/通道标定 | ≥1 个 `primary`（亮度均匀性目标区）与 ≥1 个 `guard` | 无（不要求 `ref.*`） | ≥1 个 `guard`（中心/纹理保留区）测过补偿、偏色与噪声；缺 `guard` 则副作用 `UNMEASURED` |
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
- v0.3 五模块（`obc`/`lsc`/`crosstalk`/`false_color`/`pfc`）同样只使用 schema 1 单帧 NV12 的 `primary`/`guard` 两类 ROI，不新增清单字段、参考类型或报告字段；**功能仅限输出域（输出帧可观测现象），不能认证 RAW 内部处理/寄存器/标定**。未提供的模块库必须在构建/CLI 中保持缺失与明确的不可用错误（退出 3、不写报告），不得把未提供模块当成功，不得使用空实现或占位结果；收到多帧/非 NV12/缺有效 ROI/开关未确认/A-B 不匹配时明确 `UNVERIFIED`+原因。
- v0.4 九模块（`color_to_gray`/`hsv`/`saturation`/`contrast_brightness`/`gamma`/`adaptive_gamma`/`color_transform`/`dehaze`/`temperature_compensation`）保持 `ISP_EVAL_CONTRACT_VERSION = 1` 与清单 schema `1` 不变，不新增清单键、参考 kind、ROI role 或报告字段；必需目标参考复用既有 `ref.full_color`/`ref.color_chart`/`ref.dark`/`ref.bright` 字段，缺失/无效/退化目标及缺 ROI/格式不符/证据不足一律 `UNVERIFIED`+原因，不得默认通过、伪造成功或盲调增强算改善；旧清单与旧模块行为不变。九模块实现、27 例渲染样本与独立 QA 已合入，接口、清单与旧模块行为保持不变。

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

- `isp_eval.h`：总入口；`ISP_EVAL_CONTRACT_VERSION 1`、`ISP_EVAL_VERSION_STRING "0.4.0"`。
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
  - v0.4 兼容追加（接口已冻结并已合入各目录实现；若可选目录缺失时 CLI 仍诚实报不可用）：`isp_eval_eval_color_to_gray`、`isp_eval_eval_hsv`、`isp_eval_eval_saturation`、`isp_eval_eval_contrast_brightness`、`isp_eval_eval_gamma`、`isp_eval_eval_adaptive_gamma`、`isp_eval_eval_color_transform`、`isp_eval_eval_dehaze`、`isp_eval_eval_temperature_compensation`（签名与上面完全相同，对应 `ISP_EVAL_MODULE_COLOR_TO_GRAY` 等枚举值 17–25）
- `report.h`：`isp_eval_report_options`（`output_dir`、`crop_frame_offset`）、`isp_eval_report_write(manifest, result, options, evaluator_version, err)`（W8 实现）。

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
- CMake ≥3.16 + CTest；本机工具链见 README（VS 2022 自带 CMake 3.22.22040401 + Ninja；CodeBlocks MinGW-w64 GCC 8.1.0；无系统 PATH 安装，不修改全局配置）。
- 顶层 `CMakeLists.txt` 归 W1 独占。它按固定列表自动 `add_subdirectory` 仅当目录内已有 `CMakeLists.txt`（所以各路可独立落盘并合入构建，无需改顶层）：

```
src/core  src/io
src/3dnr  src/hdrwdr  src/alsc  src/ccm  src/demosaic  src/luma_nr  src/chroma_nr  src/sharpness  src/dpc  src/despike
src/obc  src/lsc  src/crosstalk  src/false_color  src/pfc
src/color_to_gray  src/hsv  src/saturation  src/contrast_brightness  src/gamma  src/adaptive_gamma  src/color_transform  src/dehaze  src/temperature_compensation
src/report  src/cli
tools/synth
tools/synth_detail
tools/synth_optics
tools/synth_render
tests/contract  tests/cli  tests/io
tests/3dnr  tests/hdrwdr  tests/alsc  tests/ccm  tests/demosaic  tests/luma_nr  tests/chroma_nr  tests/sharpness  tests/dpc  tests/despike
tests/obc  tests/lsc  tests/crosstalk  tests/false_color  tests/pfc
tests/color_to_gray  tests/hsv  tests/saturation  tests/contrast_brightness  tests/gamma  tests/adaptive_gamma  tests/color_transform  tests/dehaze  tests/temperature_compensation
tests/report  tests/synth  tests/synth_detail  tests/synth_optics  tests/synth_render  tests/qa  tests/qa_optics  tests/qa_render
```

模块目录列表由顶层单一 `ISP_EVAL_MODULE_STREAMS` 表驱动；`tools/synth_detail`、`tests/synth_detail` 是 v0.2 新样本工具的独立可选目录；`tools/synth_optics`、`tests/synth_optics`、`tests/qa_optics` 是 v0.3 独立可选目录（含 `CMakeLists.txt` 才纳入，现已合入 16 例样本与 QA optics 验收）；`tools/synth_render`、`tests/synth_render`、`tests/qa_render` 是 v0.4 独立可选目录（含 `CMakeLists.txt` 才纳入，现已合入 27 例渲染样本与 QA render 验收）。仅当目录内已有 `CMakeLists.txt` 才 `add_subdirectory`，所以可选模块/工具/QA 目录缺失时不会破坏已有模块和公共测试。`src/cli/CMakeLists.txt` 复用同一张表逐个检测 `isp_eval_<id>` 目标，找不到时定义 `ISP_EVAL_CLI_HAVE_<ID>=0` 并走诚实的不可用错误分支（不写报告、不影响其他模块）。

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
| `isp_eval` | EXECUTABLE | W1（后续） | CLI（见 §8） |
| 各测试可执行 | EXECUTABLE | 各自路 | 命名建议 `isp_eval_test_<stream>_<topic>`；CTest 名加前缀 `contract.`/`io.`/`3dnr.`/`hdrwdr.`/`alsc.`/`ccm.`/`demosaic.`/`report.`/`synth.`/`qa.` |

模块库（W3–W7）只依赖 `isp_eval_core`（通过 `isp_eval_eval_input` 接收已打开的源，不直接调用 `isp_eval_file_source_open`）；测试若需真实文件源可链接 `isp_eval_io`（W2 合入后）。`isp_eval_report` 内部用 `isp_eval_file_source_open` 重开臂文件，故最终链接需要 `isp_eval_io`。静态库目标互相引用未解析符号是正常的，链接由最终可执行/测试目标收齐。

### 7.3 测试挂载方式

- 每个路的测试放在自己的 `tests/<stream>/CMakeLists.txt` 中：`add_executable(...)`、`target_link_libraries(... PRIVATE ...)`、`add_test(NAME <prefix>.<name> COMMAND <exe>)`；顶层已 `include(CTest)`，自动被 `ctest` 收集。
- 测试不得写到项目外；需要临时文件时写到 `${CMAKE_CURRENT_BINARY_DIR}` 或 `build/` 下，或用内存源。
- 至少覆盖：正常路径、缺信息/不匹配/开关未确认 → `UNVERIFIED`、A 与自身对照无改善、自己模块的目标/副作用断言。W10 独立 QA 在 `tests/qa/` 做跨模块、报告、CLI、合成样本与反例验收，不修改他人实现。

### 7.4 独占路径（下一批并行，互不冲突）

| 负责人 | 独占路径（可写） | 只读契约/依赖 |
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
| v0.4 render 样本/QA | `tools/synth_render/**`、`tests/synth_render/**`、`tests/qa_render/**` | 已合入 27 例目标参考样本、独立像素自检与 27 正常例 + 94 负例 QA 验收；目录按可选发现 |

禁止：改公共头/顶层 CMake/docs/contract.md/README；改他人独占目录；向项目外写入；联网/下载/安装；创建远端/push。公共头已冻结，遇到确实缺接口，报告 W1 而不是各自扩展。

---

## 8. CLI 与合成样本生成器（冻结接口，后续实现）

### 8.1 CLI `isp_eval`（W1 后续实现，`src/cli/`）

```
isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
isp_eval --version
```

- `run`：`isp_eval_manifest_load_file` → 检查模块可用性（CLI 模块表；可选模块库目标不存在时打印明确 unsupported 错误并退出 3，不写报告，其他已实现模块不受影响）→ 用 `isp_eval_file_source_open` 打开 `arm_a`、`arm_b` 及每个 `present && valid` 的参考（放入 `input.refs[kind]`；`valid=no` 或缺失保持 NULL）→ 按 `manifest.module` 从同一模块表调对应求值器 → 调 `isp_eval_report_write`（`crop_frame_offset` 默认 0；`evaluator_version` 由构建注入版本/git 号）→ 关闭全部源。
- 退出码：`0` 报告已写出（无论结论是 improved/no_significant_change/improved_with_cost/worse/unverified）；`2` 用法错误；`3` 清单/文件/源打开/报告写入错误；`4` 求值器返回硬错误。错误信息写 stderr。
- CLI 目标已实现于 `src/cli/`；后续新增模块只要提供 `isp_eval_<id>` 可选目标即由模块表自动接入，不改变 CLI 参数与退出码。

### 8.2 合成自检样本 `isp_eval_synth`（W9，`tools/synth/`）

```
isp_eval_synth --out <dir>
```

- 写入 `<out>/<case_id>/manifest.ini` 与相对路径媒体文件；退出码 `0` 成功、非 0 用法/IO 失败。只写 `--out` 下；不联网、不使用外部素材、输出确定性可复现（固定生成参数/种子，无时间戳）。
- 至少生成 6 个案例目录：`synthetic_3dnr`、`synthetic_hdr`、`synthetic_wdr`、`synthetic_alsc`、`synthetic_ccm`、`synthetic_demosaic`；全部满足 schema 1、`provenance = synthetic_selfcheck`、`switch_confirmed = yes`、§3 的必需 ROI/参考/格式/帧数约定；媒体为小尺寸（总计建议 ≤4 MB），由生成器运行时产生（默认输出目录不入 Git；如需随仓库提交小型示例，总大小保持很小）。
- 合成结果只能用于工具自检，报告必须保留 `provenance=synthetic_selfcheck` 与 `data_note`，不得表述为真机 ISP 效果。
- v0.2 新样本另由独立工具实现在 `tools/synth_detail/`、`tests/synth_detail/`，目标 `isp_eval_synth_detail`；原 `tools/synth/`、`isp_eval_synth` 及 19 例保持不变，顶层已按可选目录发现。
- 原 `isp_eval_synth` 的 19 例自 v0.2.0 起仅保留历史回归/兼容性意义，不再作为当前版本主要示例入口；全部样本为合成自检，不代表真实 ISP 或真机画质。
- W9 在 `docs/synth.md` 说明每个案例的尺寸、ROI、参考、预期差异方向与已知限制；W10 用其做端到端 QA。

---

## 9. 并行开发验收与合并顺序

- 每路交付：独占目录内实现 + 自己的 `CMakeLists.txt` + CTest 测试 + `docs/<stream>.md`；在干净构建目录中 `scripts/build.ps1 -Clean` 通过且 `ctest` 全绿、零告警；不修改他人文件/公共头。
- 建议集成顺序：W2（io/清单）→ W3–W7（模块，可并行）、W8（报告，可先按契约+TBD 测试）→ W9（合成样本）→ W1 CLI 集成 → W10 独立 QA 验收。W3–W7 可先用内存源独立开发，不必等 W2；W8 可用手工构造 manifest 结构 + W2 文件源测试。
- 验收红线：不得写占位成功结果；A 与自身对照不得改善；缺必需信息/开关未确认/A-B 不对齐/副作用未测不得输出 improved；合成与真机必须可区分；报告必须包含同帧 OFF/ON 局部并排、差异图、CSV、可读摘要；所有构建/测试写入留在项目内。
- 契约变更：由 W1 统一改公共头/清单/文档并升 `ISP_EVAL_CONTRACT_VERSION`，再通知各路同步。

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
| `lsc` | `ISP_EVAL_MODULE_LSC` (13) | `isp_eval_eval_lsc` | `isp_eval_lsc` | `src/lsc/**`、`tests/lsc/**`、`docs/lsc.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `crosstalk` | `ISP_EVAL_MODULE_CROSSTALK` (14) | `isp_eval_eval_crosstalk` | `isp_eval_crosstalk` | `src/crosstalk/**`、`tests/crosstalk/**`、`docs/crosstalk.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `false_color` | `ISP_EVAL_MODULE_FALSE_COLOR` (15) | `isp_eval_eval_false_color` | `isp_eval_false_color` | `src/false_color/**`、`tests/false_color/**`、`docs/false_color.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |
| `pfc` | `ISP_EVAL_MODULE_PFC` (16) | `isp_eval_eval_pfc` | `isp_eval_pfc` | `src/pfc/**`、`tests/pfc/**`、`docs/pfc.md` | NV12 单帧；≥1 `primary` + ≥1 `guard`；无参考 |

函数签名与既有 `isp_eval_eval_3dnr` 完全一致：

```c
isp_eval_status isp_eval_eval_<id>(const isp_eval_eval_input *input,
                                   isp_eval_module_result *out,
                                   isp_eval_error *err);
```

- **仅输出域**：五模块只评估 OFF/ON 输出帧上可观测的现象与副作用（如输出黑位、均匀性、格纹伪影、假彩/彩边、紫边及其 guard 保留区）；**不得表述为已经认证 RAW 内部 OBC/LSC/串扰/去伪彩/PFC 处理、寄存器、标定或增益变化**。输入为 schema 1 单帧 NV12（`frame_count=1, warmup_frames=0`）与既有 `primary`/`guard` 两类 ROI，不新增清单键、参考 kind、ROI role 或报告字段。
- **未提供模块不得当成功**：若 `isp_eval_<id>` 可选库缺失，顶层构建跳过对应目录，CLI 模块表中 `ISP_EVAL_CLI_HAVE_<ID>=0`，运行对应 manifest 必须明确报 `is not available in this build (missing module library)` 并退出 3、不写报告；不得静默成功、不得用空实现/占位数据/复制帧或硬编码改善。缺少有效信息、非 NV12、多帧、缺 ROI/开关未确认/A-B 不匹配均须明确 `UNVERIFIED`+原因。
- **目录与目标发现**：顶层 `ISP_EVAL_MODULE_STREAMS` 已追加 `obc`/`lsc`/`crosstalk`/`false_color`/`pfc`（自动纳入存在的 `src/<id>`/`tests/<id>`），并可选发现 `tools/synth_optics`、`tests/synth_optics`、`tests/qa_optics`；这些目录现均已合入，目录缺失时仍安全跳过且不影响既有验收。
- **公共层与 QA 验证**：`tests/contract/test_v03_contract.c`（`contract_v03_modules`）验证新增标识/枚举/映射与 schema 1 清单可解析；`tests/cli/test_cli_v03.c`（`cli.v03_modules`）验证未提供模块时 CLI 诚实失败且旧模块可用；`tests/synth_optics`（10 项）与 `tests/qa_optics`（16 正常例 + 29 负例运行）已合入，全量 **CTest 122/122 通过、0 skipped**，全部 50 个合成样本与 67 个负例（13 旧 QA + 25 detail + 29 optics）已实跑核对。

---

## 12. v0.4 兼容扩展接口与目标参考设计（9 个目标参考离线族）

本批在 `ISP_EVAL_CONTRACT_VERSION = 1` 与清单 schema `1` 基础上追加 9 个离线族标识、枚举（17–25）、`isp_eval_eval_<id>` 原型、CLI/模块表、可选目录发现与接口测试；产品版本已随 v0.4.0 发布更新为 `0.4.0`，接口/schema 与旧清单/旧模块/旧版行为不变。九模块实现、27 例渲染样本、独立 QA 与共享目标参考独立性校验均已合入；若对应可选库缺失，CLI 仍明确报 `is not available in this build` 并退出 3、不写报告。所有模块仅评估输出域文件级 OFF/ON 现象与目标参考符合度，不能认证 RAW 内部处理、寄存器或标定。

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

- **目标参考优先于 A/B 自比**：v0.4 调色/转换/去雾类模块必须把单元测试与评估建立在 `valid=yes` 的明确目标参考上（PPM 目标输出图或目标色卡）；目标参考由外部提供、与 A/B 臂独立，不得从 A/B 输出反推或使用未声明默认值。参考必须满足既有 `ref.*` 格式与维度/网格约束，且不能是常数/退化图或与输入逐像素相同导致场景未触发。缺失、`valid=no`、未打开、维度/网格不符、证据不足一律 `UNVERIFIED` 并写明原因，不能判 `improved`/`no_significant_change`。
- **有目标的调色/转换 vs 盲目提升**：目标指标必须表达“相对目标参考的误差/距离减小”（如 luma/色度/HSV/码值误差），而不是单纯“更饱和/更亮/对比更高”。若 B 只是远离目标地提高饱和度、提亮或拉对比，应判变差/无改善（或 `UNVERIFIED`），不得给分；guard 必须覆盖中性灰/肤色/黑白位/高光/暗部/细节/光晕等副作用，guard 未测时由 `finalize` 拦为 `UNVERIFIED`。A 与自身对照必须为 `no_significant_change`。
- **单帧 / 时序 / 设备闭环区分**：I09、I12、I13、I14、I15、I17、I25 为单帧 NV12（`frame_count=1, warmup_frames=0`），多帧输入在未实现前返回 `UNVERIFIED`；I16、I26 为文件级 NV12 时序（`frame_count>=2`），必须从像素测得状态变化/漂移，缺失变化或目标参考不齐→`UNVERIFIED`，不把 `source_frames` 文本或温度码当结构化真值；设备闭环（AE/AWB/AF、实机开关/增益/温度控制与遥测）仍属于 A/S 硬件线，不在 v0.4 离线模块范围，文件版不能验证也不得声称闭环收益。
- **纯离线与旧版兼容**：九模块不新增清单字段、参考 kind、ROI role、报告字段或 schema 版本，复用既有 `primary`/`guard`、`ref.full_color`/`ref.color_chart`/`ref.dark`/`ref.bright` 与既有 NV12 文件源；旧清单、旧版测试和旧模块行为完全不变。九模块实现、样本与 QA 已合入；未提供模块库时 CLI 明确不可用（退出 3、不写报告），绝不伪造成功。
- **公共层验证**：`tests/contract/test_v04_contract.c`（`contract_v04_modules`）、`tests/contract/test_v04_target_ref.c`、`tests/cli/test_cli_v04.c`（`cli.v04_modules`）与 `tests/cli/test_cli_v04_identity.c` 已加入；全量干净构建零告警、CTest **168/168 通过、0 skipped**；九模块实现、27 例生成器、独立 QA 与 §12.2.1 共享独立性校验及回归均已合入。

### 12.2.1 v0.4 目标参考独立性校验（公共 C11 规则）

- **共享实现**：公共 core 提供 `isp_eval_target_ref_check_frames()`（`include/isp_eval/analysis.h`、`src/core/target_ref.c`），九个 v0.4 目标参考模块在真实 CLI 与直接求值 API 中共同调用同一检查。该检查只比较调用方**已经读入的**目标 PPM 帧视图与 arm A 计分帧/primary ROI 帧视图，不额外 reset/next/读取任何 source，因此不消耗流、不改变预热跳过顺序、不影响读取失败注入测试；各模块仍先执行原有格式/维度/网格/退化目标/读取错误/ROI/序列校验，再进入该检查，原有错误原因保持优先。
- **完整像素相同才保守排除**：全帧目标参考（`ref.full_color`/`ref.dark`/`ref.bright`）仅在参考 PPM RGB8 与 arm A **计分帧**按帧声明 `range/matrix` 及实际 `stride_y/stride_uv` 转换后的 RGB8 **逐像素完全相同**时判为自证参考；参考与输入只差一个像素/通道（高度相似但不同）或仅局部区域相同不拒绝。色卡目标参考（`ref.color_chart`）在参考与帧同宽高时检查整幅逐像素相同；与尺寸无关，按契约 `chart_cols/rows/inset` 分别对参考整幅与 arm A primary ROI 采样，只有**所有网格单元**的 RGB 均值都相同才判为网格级自证；合法独立尺寸色卡、局部单元相同不拒绝。比较仅针对 arm A 计分帧，从不与 B 比较，因此 B 正确命中目标不会被误拒；也不依据样本名、文件名、`case_id`、路径或全图统计均值判断。
- **时序与预热**：单帧模块只检查计分帧；`adaptive_gamma`/`temperature_compensation` 在已读的计分帧（`start_frame .. start_frame + frame_count - 1`，绝对帧索引）上检查，不额外读取或重置，warmup 帧不参与身份拒绝；目标与某计分帧像素相同时返回 `UNVERIFIED`，原因写为 `reference_equals_input:<kind>[:full_image|:grid]:frame=<绝对帧号>`，所有指标无效且 `side_effect = unmeasured`。旧版模块不在此检查范围（helper 返回 `NOT_APPLICABLE`），行为不变。
- **适用范围与保守性声明**：规则是**保守排除**“与 arm A 计分输入完整像素相同的参考”，不能凭像素反推参考文件的真实来源、生成方式或意图；它不会拦截高度相似但非逐像素相同的参考，也不声称检测所有可能的样本构造方式。该规则只适用于要求独立目标的新版 v0.4 模块；不改变旧版模块、既有 27 正常样本/94 QA 负例、生成器或阈值。

### 12.3 可选样本/QA 目录与样本约定

- 顶层已可选发现并合入 `tools/synth_render`、`tests/synth_render`、`tests/qa_render`（目录存在且含 `CMakeLists.txt` 才纳入）；生成器目标 `isp_eval_synth_render` 覆盖九模块 27 例正常/副作用/不变样本，使用独立目标 PPM 参考，保留 `provenance = synthetic_selfcheck` 与冻结 `data_note`；`tests/synth_render` 与 `tests/qa_render` 已覆盖独立像素/CLI 自检与 27 正常例 + 94 负例 QA 验收。
