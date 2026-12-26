# LSC 输出效果评估（`isp_eval_eval_lsc`）— 静态镜头阴影，显式复用 ALSC 逻辑

本文档冻结 `src/lsc` 中 `isp_eval_eval_lsc` 的输入范围、身份映射、指标定义、判定规则、测试夹具与联调边界。
实现位于 `src/lsc/lsc.c`，测试位于 `tests/lsc/test_lsc.c`，构建目标为 `isp_eval_lsc`。本模块遵循
`docs/contract.md`（contract = 1 / manifest schema = 1），只写入自己的独占路径
`src/lsc/**`、`tests/lsc/**`、`docs/lsc.md`。

**实现复用声明（重要）**：LSC 与既有 ALSC 的五个平场 ROI 约定和评分/保护逻辑完全一致；本模块
**显式复用** 已有 `isp_eval_eval_alsc`（`isp_eval_lsc` 链接 `isp_eval_alsc`，调用其求值器并把结果身份映射为
LSC），没有复制/维护第二份 ALSC 算法。ALSC 的五个同名 `primary` ROI（`center`、`corner_tl`、`corner_tr`、
`corner_bl`、`corner_br`）同时用于目标均匀性计分与全部保护检查（中心压暗、高光过曝/截断、过补偿、角部色偏、
角部空间噪声），不存在另起一套保护区域。LSC 仅额外收紧输入：**只接受单帧 NV12、拒绝 PPM/RGB24**，并把
结果模块身份、指标 ID 与文案/原因中的模块标识映射为 `lsc`。

**边界声明**：本模块只读 A/B 两臂的 **ISP 输出帧**（NV12 8-bit），不读取 RAW、不推断/验证内部 LSC 标定表、
增益网格或插值方式；所有“偏差/色偏/噪声/截断”结论均只描述**输出帧**。`provenance` 由清单/报告区分
`real_device` 与 `synthetic_selfcheck`；合成样本仅用于工具链路自检，不代表真机 ISP 效果。

当前集成状态：实现使用公共符号 `ISP_EVAL_MODULE_LSC` 与 `isp_eval_eval_lsc`
（与 `isp_eval_eval_luma_nr` 同签名）；公共枚举/类型映射/原型/顶层模块表/CLI 调度已登记，
`isp_eval_lsc` 按 `ISP_EVAL_MODULE_STREAMS` 顺序在 `isp_eval_alsc` 之后链接并纳入全量构建与验收。

---

## 1. 输入约定与前置校验

| 项 | 约定 |
|---|---|
| 模块 | 清单 `module = lsc`（`ISP_EVAL_MODULE_LSC`）；结果 `module = ISP_EVAL_MODULE_LSC`，不采用被错标的清单字段（即使调用内部复用 ALSC，返回身份仍为 LSC） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。A/B 任一非 NV12 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>`（例如 `got=ppm`）。A/B 格式不同 → `ab_mismatch: format <a> != <b>`。注意：内部复用的 `isp_eval_eval_alsc` 本身支持 PPM，LSC 在委派前先做 NV12 限制 |
| 帧数 | 仅支持**单计分帧** `frame_count == 1` 且 `warmup_frames == 0`（由复用 ALSC 的校验执行，原因后缀映射为 `lsc_evaluates_single_scoring_frame`）；多帧/warmup → 全部指标无效 + `UNVERIFIED`。`start_frame` 合法前序帧由 pair reader 跳过 |
| 必需 ROI | 与 ALSC 完全相同的 5 个 `primary` ROI：精确名称 `center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br`（区分大小写）；缺任一 → `missing_roi:<name>`；存在但非 `primary` → `roi_role_invalid:<name>`；全部指标无效 + `UNVERIFIED` |
| 保护检查区域 | **复用上述 5 个 primary ROI**：中心压暗检查用 `center` 与角均值；高光截断检查用五区饱和/整帧截断；过补偿/暗角用四角相对中心；角部色偏/空间噪声用四角相对中心。额外 `guard`/其他 ROI 仅由 pair reader 做越界校验，不参与 LSC 计分 |
| 必需参考 | 无，不读取任何 `ref.*` |
| 数值定义 | 内部调用冻结的 `isp_eval_frame_to_rgb8` 把 NV12（limited/full、BT.601/BT.709）转成全幅 0..255 RGB8，再按 ALSC 冻结公式计算 luma/chroma；limited/full 两量程统一到全幅码域。因复用 ALSC，输出指标数值与同输入下 ALSC 数值一一对应，只是 ID 前缀为 `lsc_` |
| 流式约束 | 通过 `isp_eval_eval_alsc` 的 pair reader 读取单个计分帧；不保留帧视图、不修改/释放源或像素、不关闭源、不打开文件 |
| 失败语义 | 缺 manifest/臂源、开关未确认、A/B 不匹配、序列越界、ROI 越界/角色错误/缺失、非 NV12、多帧/warmup、ROI 近黑/饱和、噪声不可测等 → 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；仅 API 误用（`out/input == NULL`）或内部映射失败返回非 OK 错误码 |

本模块的 `lsc_finish_unverified` 用于 LSC 自身前置校验（缺 manifest/源、格式不符/格式不匹配）失败路径：
仍初始化 `module = ISP_EVAL_MODULE_LSC`、固定 7 项 `lsc_*` 无效指标、副作用 `unmeasured` 与原因，
并调用 core `finalize`。委派 ALSC 得到的全部 UNVERIFIED/VERIFIED 结果由包装器逐项映射为 LSC 身份
（见 §2），保留 ALSC 的具体原因（仅把单帧拒绝文案中的 `alsc_evaluates_single_scoring_frame` 映射为
`lsc_evaluates_single_scoring_frame`，其他原因本就模块中立）。

---

## 2. 结果身份映射与指标（固定 7 项）

包装器在调用 `isp_eval_eval_alsc(input, &inner, &err)` 后：

1. 重新初始化输出为 `ISP_EVAL_MODULE_LSC`；
2. 复制 `inner` 的全部指标，ID 前缀 `alsc_` → `lsc_`（保持 label、role、direction、unit、valid、
   A/B 值与 `invalid_reason` 不变）；
3. 复制 `target_outcome`、`side_effect_status`、`side_effect_note` 与未验证原因，调用 core
   `isp_eval_module_result_finalize` 生成最终 `verdict`/`verdict_reason`；
4. 结果中不出现 `alsc_*` 指标 ID、`ISP_EVAL_MODULE_ALSC` 模块值或含 `alsc` 的失败原因/note。

| # | 指标 ID | role | direction | unit | 定义（与 ALSC 同名逻辑一致） |
|---|---|---|---|---|---|
| 1 | `lsc_worst_corner_dev_pct` | `target` | `lower_is_better` | `%` | 四角相对中心亮度偏差的最差角：`max_c abs(L_center - L_c)/L_center*100`（主目标） |
| 2 | `lsc_worst_dark_corner_pct` | `target` | `lower_is_better` | `%` | 最差暗角 `max_c max(0, (L_center - L_c)/L_center*100)`；0 表示无角比中心暗 |
| 3 | `lsc_worst_overcomp_pct` | `target` | `lower_is_better` | `%` | 最差过补偿（角比中心亮）`max_c max(0, (L_c - L_center)/L_center*100)` |
| 4 | `lsc_corner_color_cast` | `side_effect` | `lower_is_better` | `chroma code` | 四角中最大的 `max(abs(Cb_corner - Cb_center), abs(Cr_corner - Cr_center))`（输出全幅色度码） |
| 5 | `lsc_corner_spatial_noise` | `side_effect` | `lower_is_better` | `luma code` | 四角 ROI 空间噪声最大值：相邻像素 luma 差 RMS `sqrt(sum(d^2)/(2*pair_count))` |
| 6 | `lsc_center_luma` | `side_effect` | `none` | `luma code` | `center` ROI 平均输出亮度（中心锚点） |
| 7 | `lsc_highlight_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | 整帧 `max(R,G,B) >= 250` 的高光截断像素比例 |

其中 `L = 0.2126*R + 0.7152*G + 0.0722*B`；`Cb = 128 - 0.168736*R - 0.331264*G + 0.5*B`，
`Cr = 128 + 0.5*R - 0.418688*G - 0.081312*B`，均基于 `isp_eval_frame_to_rgb8` 的输出全幅 RGB8。
`delta = b - a`；百分比指标变化量单位为百分点（pp）。

---

## 3. 经验阈值与判定规则（继承 ALSC，项目经验值）

以下阈值与 `docs/alsc.md` 冻结的 ALSC 逻辑一致；LSC 通过调用 ALSC 实际执行同一组常量。若后续 ALSC
更新阈值，必须同步本文件与 `tests/lsc/` 断言，保持文档、测试与行为一致。

| 常量（ALSC 源码） | 值 | 含义 |
|---|---|---|
| `ALSC_NEAR_BLACK_LUMA_CODE` | `16.0` luma code | ROI 均值低于此值判近黑 `near_black_roi:<name>:arm_a|b` |
| `ALSC_SATURATED_CLIP_FRACTION` | `0.05`（5%） | ROI 高光截断像素占比达到此值判饱和 |
| `ALSC_SATURATED_MEAN_LUMA_CODE` | `245.0` luma code | ROI 均值达到此值判饱和 |
| `ALSC_HIGHLIGHT_CODE` | `250` | 单像素高光截断（max RGB） |
| `ALSC_DEV_SIGNIFICANCE_PP` | `1.0` pp | 目标均匀性偏差显著变化门限 |
| `ALSC_CENTER_DARKEN_TOL_PCT` | `5.0`% | 中心压暗反伪改善门限：`(C_B-C_A)/C_A*100 <= -5.0` |
| `ALSC_HIGHLIGHT_CLIP_INCREASE_PP` | `5.0` pp | 整帧新增高光截断反伪改善门限 |
| `ALSC_OVERCOMP_COST_PCT` | `3.0`% | 过补偿成本绝对门限 |
| `ALSC_OVERCOMP_COST_DELTA_PCT` | `1.0`% | 过补偿成本增量门限 |
| `ALSC_COLOR_CAST_COST_DELTA_CODE` | `1.5` chroma code | 角部色偏成本增量 |
| `ALSC_NOISE_ABS_DELTA_CODE` | `1.5` luma code | 角部噪声成本绝对增量 |
| `ALSC_NOISE_REL_RATIO` | `1.25` | 角部噪声相对增长比 |
| `ALSC_NOISE_REL_MIN_DELTA_CODE` | `0.75` luma code | 相对噪声成本所需最小绝对增量 |

核心规则（由 ALSC 实现并在本模块测试覆盖）：

- **目标结论**：令 `D = lsc_worst_corner_dev_pct`、`C = lsc_center_luma`、`K = lsc_highlight_clip_pct`。
  中心压暗守卫 `(C_B-C_A)/C_A*100 <= -5.0` 或高光截断守卫 `K_B-K_A >= 5.0 pp` 成立 → 强制
  `target_outcome = worse`（禁止“压暗中心拉平比值”或“整图推白/过曝制造平坦”的伪改善）；
  否则 `D_B <= D_A - 1.0` → `improved`，`D_B >= D_A + 1.0` → `worse`，其余 `no_significant_change`。
- **副作用**：过补偿（`over_B >= 3.0%` 且 `over_B >= over_A + 1.0%`）、角部色偏增量
  `>=1.5`、角部噪声增量（绝对/相对上述阈值）、中心压暗/高光截断守卫 → `cost`；全部可测且无成本 →
  `clean`；角噪声不可测（角 ROI 1×1 无相邻对）→ `unmeasured`（`noise_unmeasurable:roi_too_small:<corner>`），
  此时若目标改善则最终 `unverified`（`side_effect_not_measured`）。
- **无效区域**：任一 ROI 近黑（`<16`）或饱和（截断 `>=5%` 或均值 `>=245`）→ 全部 7 项指标无效 +
  `UNVERIFIED`，保留具体原因（如 `near_black_roi:center:arm_a`、`saturated_roi:center:arm_b`）；
  转换失败同样 `UNVERIFIED`。
- **A == B**：所有指标 A=B，`target_outcome = no_significant_change`、副作用 `clean`（或噪声不可测时
  `unmeasured`），绝不判改善；`no_significant_change + cost → worse` 由 core `finalize` 生成。
- 最终 `verdict`/`verdict_reason` 由 core `isp_eval_module_result_finalize` 按契约 §4.2 冻结表生成，
  模块不自行写“全面改善”。

---

## 4. 测试与夹具（`tests/lsc/`）

测试为纯 C11、内存 NV12/RGB24 源（不依赖 io、不写文件），`tests/lsc/CMakeLists.txt` 注册 4 个 CTest：
`lsc.positive`、`lsc.guards`、`lsc.stride`、`lsc.abnormal`。测试同时断言结果身份：`ISP_EVAL_MODULE_LSC`、
`lsc_*` 指标 ID、每个指标 label 非空、无 `alsc_*`/`alsc` 泄露（含异常路径的 reason/note）。

| 套件 | 覆盖场景与断言 |
|---|---|
| `lsc.positive` | 改善且 clean（64×48 full NV12：中心 200，四角 A=160/B=192 → `worst_corner_dev` 20%→4%，`improved`/`clean`/`target_improved`）；A==B（含本身 20% 暗角、本身 5% 过补偿）`no_significant_change`/`clean`；退化 A 10%→B 25% 判 `worse`；limited range 归一化（中心 Y=200→RGB 214，角 160/180 → 偏差 46/214 vs 23/214，仍 `improved`）；token `lsc` ↔ `ISP_EVAL_MODULE_LSC`、与 ALSC 不混淆、清单错标 `module=alsc` 时结果身份仍 `lsc`；指标角色/方向/单位断言 |
| `lsc.guards` | 轻度过补偿（A 角暗 20% → B 角亮 4%）`improved_with_cost` + note `overcompensation`；重度过补偿（20%→20% 反号）`worse`/`side_effect_cost_without_target_improvement`；中心压暗伪改善（200/160 → 170/170）`worse` + `center_darkened`；中心轻微下降 ≤5% 的真改善仍 `improved`/`clean`；整帧过曝/截白守卫（背景 255，截断 +72.9pp）`worse` + `highlight_clipping`；整帧全白饱和 → 全部指标无效 `saturated_roi:center:arm_b`；单角近黑/中心近黑 → `near_black_roi:...` 无效；1×1 五 ROI 噪声不可测 → 目标 `improved` 但副作用 `unmeasured`、最终 `unverified`/`side_effect_not_measured` |
| `lsc.stride` | padded NV12 stride（80/72、76/96，填充全 0xA5 哨兵）与紧凑 stride 的 7 项指标 A/B 值逐项一致（1e-12），A/B 不同 stride 一致，结果仍 `improved`/`clean` |
| `lsc.abnormal` | NULL 参数 `INVALID_ARG`；缺 manifest/arm 源、开关未确认、缺 ROI `corner_br`、角色错误 `roi_role_invalid:corner_tl`、ROI 越界、无 primary、`frame_count=0`（`sequence_invalid`）；**PPM/RGB24 被 LSC 拒绝**（`unsupported_format:expected_nv12:got=ppm`，即使内部 ALSC 本可接受 PPM）；多帧/warmup 拒绝且原因/note/指标 reason 中为 `lsc_evaluates_single_scoring_frame` 无 `alsc`；A/B 尺寸不匹配与 NV12/PPM 格式不匹配 `ab_mismatch`；非法帧视图 stride `invalid_frame_view` |

### 4.1 自测结果

项目工具链（C11 无扩展，`-Wall -Wextra -Wpedantic` 零告警）下：全量 CTest 中 `lsc.*` 4 项通过，
直接运行 `isp_eval_test_lsc.exe`：**1536 checks / 0 failures**（positive 254、guards 382、stride 153、abnormal 747）。
真实 CLI/独立 QA 通过 `tests/qa_optics` 覆盖 `lsc` 3 个正常例与 5 个负例，报告与局部图核对通过；
`lsc` 独立结果身份、无 `alsc_*` 泄漏与 `docs/contract.md` §11 一致。

### 4.2 建议清单/样本

清单只用既有 schema 1，`module = lsc`，`[roi.*]` 使用与 ALSC 相同的 5 个 `primary` ROI：

```ini
[manifest]
schema = 1
provenance = synthetic_selfcheck
case_id = sample_lsc_full

[case]
module = lsc
scene = flat_field
source_id = synth/lsc_v1
source_frames = frame 0
exposure_group = single
arm_a_config = lsc=off
arm_b_config = lsc=on
switch_confirmed = yes
start_frame = 0
frame_count = 1
warmup_frames = 0

[arm_a]
path = off.nv12
format = nv12
width = 64
height = 48
frames = 1
stride_y = 64
stride_uv = 64
range = full
matrix = bt709

[arm_b]
path = on.nv12
format = nv12
width = 64
height = 48
frames = 1
stride_y = 64
stride_uv = 64
range = full
matrix = bt709

[roi.center]
x = 24
y = 16
width = 16
height = 16
role = primary

[roi.corner_tl]
x = 4
y = 4
width = 12
height = 12
role = primary

[roi.corner_tr]
x = 48
y = 4
width = 12
height = 12
role = primary

[roi.corner_bl]
x = 4
y = 32
width = 12
height = 12
role = primary

[roi.corner_br]
x = 48
y = 32
width = 12
height = 12
role = primary
```

构造建议：

- 64×48（或更大偶数宽高）单帧 NV12 平场；背景/中心/四角填充均匀，5 个 ROI 互不重叠并建议坐标/宽高取偶数以对齐
  4:2:0 色度最近邻取样（例：center=(24,16,16,16)，四角=(4,4,12,12)/(48,4,12,12)/(4,32,12,12)/(48,32,12,12)）。
- full 正例：背景 128，中心 200，四角 A=160（暗 20%）、B=192（暗 4%）；limited 正例可用中心 200、四角 A=160/B=180
  （经全幅换算后中心 luma 214，偏差 46/214→23/214，仍 `improved`）。
- 反例建议：B 角比中心更暗（worse）、B 中心压暗到 170 拉平四角（center_darkened → worse）、B 背景/整帧推到 255（过曝伪改善 → worse 或饱和 UNVERIFIED）、B 轻度过补偿（角亮 4% → improved_with_cost）、角 1×1（噪声不可测 → unverified）、缺任一 ROI 或 `module=alsc` 不能冒充 LSC 身份。平场 ROI 不要设为近黑/饱和（否则按 §3 得到 UNVERIFIED）；纹理场景不适合作为平场样本。

---

## 5. 联调边界、内存与限制

- **独占路径与集成**：实现仅修改 `src/lsc/**`、`tests/lsc/**`、`docs/lsc.md`；公共枚举
  `ISP_EVAL_MODULE_LSC`、`isp_eval_eval_lsc`、token `lsc`、顶层 `ISP_EVAL_MODULE_STREAMS`
  与 CLI 模块表项已登记（`src/alsc` 先于 `src/lsc` 构建，`isp_eval_lsc` 链接 `isp_eval_alsc`），
  全量构建与测试通过。
- **依赖与复用**：`src/lsc/CMakeLists.txt` 在 configure 时检查 `TARGET isp_eval_alsc`，缺目标会明确报错；
  `isp_eval_lsc` `PUBLIC` 链接 `isp_eval_core` 与 `isp_eval_alsc`，`tests/lsc` 同样链接二者与 core。
  纯 C11、无第三方运行依赖、不调用 libm。
- **复杂度与内存**：内部统计为 ALSC 单帧流程（ROI 转 RGB8 + 空间噪声差分）；峰值内存与最大 ROI 面积线性
  相关、由 ALSC 单帧缓冲管理，不保留帧副本；本模块自身仅做结果映射，不打开/关闭源、不写文件。
- **限制**：与 ALSC 相同，只评输出平场效果，不能证明内部 RAW LSC 表/增益正确；噪声估计是单帧相邻像素差，
  强纹理 ROI 会被当作噪声；色偏/噪声阈值和中心压暗容差为项目经验值；`lsc_corner_color_cast` 等指标在
  理论零值处可能有 1e-14 量级浮点残差（来自 RGB8 色度换算），判定阈值远大于该噪声。若 ALSC 未来改动，
  本模块数值随之变化，必须同步更新 `docs/lsc.md` 与 `tests/lsc/`，不得按单次结果临时调参或挑帧。
