# Dehaze 输出效果评估（`isp_eval_eval_dehaze`）— 无雾目标参考、可见度/对比恢复与清晰区保护

本文档冻结 `src/dehaze` 中 `isp_eval_eval_dehaze` 的输入约定、指标定义、方向、经验阈值、判定规则、测试夹具与联调边界。
实现位于 `src/dehaze/dehaze.c`，测试位于 `tests/dehaze/test_dehaze.c`，构建目标为 `isp_eval_dehaze`。
本模块遵循 `docs/contract.md`（contract = 1 / manifest schema = 1）§12 的目标参考与防误判约定，以及 `docs/next.md` §2 的 I25 `dehaze` 覆盖说明，
只写入自己的独占路径 `src/dehaze/**`、`tests/dehaze/**`、`docs/dehaze.md`。

**边界声明（重要）**：本模块是**输出帧效果评估器，不是 ISP，也不是物理去雾/透射率反演工具**。它只读取同源单帧
NV12 的 A/B 输出与外部提供的 `ref.full_color` 无雾目标 PPM 参考图，在输出域直接比较相对目标的亮度/对比/色度误差
及清晰区副作用。它**不估计大气光、不估计或假设真实透射率/暗通道先验/深度**，不读取 RAW/Bayer，不推断或认证
RAW 内部去雾算法、寄存器、模型或标定；所有“去雾效果”仅指**输出像素相对声明无雾目标参考的接近程度**。
`provenance` 由清单/报告区分 `real_device` 与 `synthetic_selfcheck`，本模块不修改；合成样本只用于工具链路与
判定规则自检，不代表真实设备画质或实机改善。

当前集成状态：公共层（`include/isp_eval/analysis.h` 的 `isp_eval_eval_dehaze` 原型、`types.h` 的
`ISP_EVAL_MODULE_DEHAZE = 24` 与 `dehaze` token 映射、顶层 `ISP_EVAL_MODULE_STREAMS`、CLI 模块表）与
v0.4 九模块实现、27 例目标参考生成器、独立 QA 均已合入；当前 v0.7.0 全量干净构建零告警、CTest 273/273 通过、0 skipped。
本模块实现在 `src/dehaze/**`，由顶层与 CLI 自动发现并启用，无需修改公共头、顶层 CMake、`src/core`、`src/cli`
或任何既有模块；局部裁剪构建若缺少可选模块库，CLI 仍按契约明确报不可用并退出 3、不写报告。

---

## 1. 输入约定与前置校验

| 项 | 约定 |
|---|---|
| 模块 | 清单 `module = dehaze`（`ISP_EVAL_MODULE_DEHAZE`）；结果 `module = ISP_EVAL_MODULE_DEHAZE`，不采用被错标的清单字段 |
| A/B 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。PPM/RGB24 等非 NV12 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 仅支持**单计分帧**：`frame_count == 1` 且 `warmup_frames == 0`；其他序列 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_sequence:frame_count=<n>:warmup_frames=<n>:dehaze_evaluates_single_scoring_frame`。`start_frame` 可为任意合法绝对帧号（由 pair reader 跳过前序帧） |
| 同源/同帧 | A/B 必须由 `isp_eval_pair_reader` 按同帧读取且格式/宽高/总帧数/range/matrix 一致；不匹配由 pair reader 返回 `ab_mismatch:...` 等并转 `UNVERIFIED` |
| 必需主 ROI | 精确名称 `haze_region`，角色必须为 `primary`（有雾目标区）。缺该 ROI → `missing_roi:haze_region`；角色非 primary → `roi_role_invalid:haze_region:expected_primary`；像素数 `< 8` → `no_target_evidence:haze_region_too_small:pixels=<n>:min=8`；均全部指标无效 + `UNVERIFIED` |
| 必需保护 ROI | 精确名称 `detail_guard`，角色必须为 `guard`（已清晰/细节保留区）。缺失/角色错/像素数 `< 8` 时，`haze_region` 目标指标仍有效，5 项 guard 指标无效且副作用 `unmeasured`；最终由 core `finalize` 按契约判定（目标改善 → `UNVERIFIED` / `side_effect_not_measured`） |
| 必需目标参考 | 必须有 `valid = yes` 且已打开的 `ref.full_color`（PPM P6 RGB8 单帧，与臂帧**同宽高**），作为无雾目标输出图。缺失/`valid=no`/未打开分别由 `isp_eval_ref_available` 给出 `missing_reference:full_color`、`invalid_reference:full_color:<reason>`、`reference_not_opened:full_color`；非 PPM 单帧 → `unsupported_format: full_color reference must be ppm single frame`；尺寸不符 → `ab_mismatch: reference dimensions arm=<W>x<H> reference=<W>x<H>`；参考 reset/读帧/视图失败 → `reference_reset_failed:...`、`reference_read_failed:...`、`invalid_reference_frame:...`。任一情况全部指标无效 + `UNVERIFIED` |
| 目标非退化 | `haze_region` 内目标参考 luma 标准差必须 `>= 2.0 code8` 且 `max-min >= 8.0 code8`，否则 `degenerate_reference:full_color_low_contrast_in_haze_region:std=<v>:range=<v>` + 全部指标无效 + `UNVERIFIED`；禁止用常数/近乎平坦目标充当无雾参考 |
| 场景触发 | `haze_region` 内若 A 与目标几乎逐像素一致（A 的 RGB MAE、luma MAE、contrast error、chroma error 全部 `<= 0.25 code8`），说明无雾场景/参考复制自 A，返回 `scene_not_triggered:arm_a_matches_target_reference` + 全部指标无效 + `UNVERIFIED`，不判提升 |
| 数值域 | 臂帧通过 core 冻结换算 `isp_eval_frame_to_rgb8`（按各帧自带 range/matrix，色度最近邻）转成 RGB8 后，在 0..255 RGB8 码值域计算；目标参考为 PPM RGB8 原值。均与契约 §1.3 一致 |
| 流式/内存约束 | 只通过 `isp_eval_pair_reader_next` 读取一个计分帧视图；只读取 `haze_region`/`detail_guard` 内有效像素（按行 stride 转 RGB，不读取行填充/ROI 外像素）；不保留帧视图、不修改/释放源或像素、不关闭源、无堆成员；模块内部按 ROI 宽度临时分配行缓冲（见 §8），返回前释放 |
| 失败语义 | 比较不可成立（开关未确认、A/B 不匹配、源缺失/截断、序列越界、ROI 越界/缺失、格式/序列不支持、参考缺失/无效/未打开/不符/退化、场景未触发、帧视图不符）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；仅 API 误用（`out/input == NULL`）返回 `ISP_EVAL_ERR_INVALID_ARG`，内存分配失败返回 `ISP_EVAL_ERR_NO_MEMORY` |

`isp_eval_pair_reader_open` 的错误文本（`switch_not_confirmed`、`ab_mismatch:...`、`missing_manifest`、
`missing_source:arm_a|arm_b`、`sequence_invalid`、`sequence_out_of_range:...`、`missing_primary_roi`、
`invalid_roi:...`、`source_info_invalid:...`、`invalid_frame_view:...` 等）会原样写入 `verdict_reason`、
全部指标 `invalid_reason` 与副作用 note 的 `not_measured:` 内容。读帧错误（如
`source_eof_before_expected_frame:...`）和帧视图与源信息不一致（`frame_view_mismatch:...`）同样转全部指标无效 +
`UNVERIFIED`，不使用部分统计。

---

## 2. 数值定义（RGB8 输出码域）

对 ROI 内每个像素 `(x,y)`，记目标参考、A 臂、B 臂经冻结换算后的 RGB8 为 `RGB_ref`、`RGB_A`、`RGB_B`。

- **luma / 色度**（与 demosaic 一致的 BT.601 全幅系数，单位 code8）：
  - `Y = 0.299 R + 0.587 G + 0.114 B`
  - `Cb = -0.168736 R - 0.331264 G + 0.5 B`
  - `Cr = 0.5 R - 0.418688 G - 0.081312 B`
- **逐像素误差**：
  - `luma_err = |Y - Y_ref|`
  - `chroma_err = (|Cb - Cb_ref| + |Cr - Cr_ref|) / 2`
  - `rgb_err = (|R - R_ref| + |G - G_ref| + |B - B_ref|) / 3`
- **ROI 聚合**：
  - `luma_mae = mean(luma_err)`；`color_error = mean(chroma_err)`；`target_error = mean(rgb_err)`。
  - `contrast = sqrt(mean(Y^2) - mean(Y)^2)`（ROI 内 luma 的总体标准差，Newton 迭代开方，不依赖 libm）。
  - `contrast_error = |contrast_arm - contrast_ref|`：相对目标的对比度偏差（**双向绝对偏差，不是“对比越大越好”**）。
- **参考梯度与掩码**（仅用于 `detail_guard`，严格在 ROI 内计算，不读 ROI 外像素）：
  - `dx = |Y_ref(x+1,y) - Y_ref(x,y)|`（最后一列改用 `|Y(x,y)-Y(x-1,y)|`，宽为 1 时取 0）；
  - `dy = |Y_ref(x,y+1) - Y_ref(x,y)|`（最后一行改用 `|Y(x,y)-Y(x,y-1)|`，高为 1 时取 0）；
  - `grad = dx + dy`；`edge` 若 `grad >= 12.0`；`flat` 若 `grad <= 2.0`。
- **清晰区指标**：
  - `halo`（光晕/过冲代理）：仅对 `detail_guard` 中参考 `edge` 像素求 `mean(|Y_arm - Y_ref|)`；
  - `noise`（噪声放大代理）：仅对参考 `flat` 像素求邻域 luma 绝对差均值；每个 flat 像素累加水平差与垂直差
    （前向差；最后一列/行改后向差；ROI 宽或高为 1 时对应轴不累加），对所有邻接差计数求均值；
  - `clip_pct`：guard 内任一 RGB 通道等于 `0` 或 `255` 的像素百分比（`% pixels`）；
  - `target_error` / `color_error`：与 §2 同定义，度量清晰区相对目标的整体偏离与色度偏离。
- 所有统计为有限 `double`；`delta = b_value - a_value` 由 core/报告统一计算；关侧为 0 时不报百分比。

---

## 3. 指标（固定 8 项：3 项目标 + 5 项副作用）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `dehaze_region_luma_mae` | `target` | `lower_is_better` | `code8` | `haze_region` 内 B/A 相对无雾目标的 luma MAE（可见度/亮度层次恢复） |
| 2 | `dehaze_region_contrast_error` | `target` | `lower_is_better` | `code8` | `haze_region` 内 `abs(contrast_arm - contrast_ref)`（对比恢复；过增强同样变大） |
| 3 | `dehaze_region_color_error` | `target` | `lower_is_better` | `code8` | `haze_region` 内平均色度误差（去雾色幕/饱和度/色偏相对目标） |
| 4 | `detail_guard_target_error` | `side_effect` | `lower_is_better` | `code8` | `detail_guard` 内 RGB MAE 相对目标（清晰区整体保留） |
| 5 | `detail_guard_halo` | `side_effect` | `lower_is_better` | `code8` | guard 参考边缘像素的 luma 绝对误差均值（光晕/过冲代理） |
| 6 | `detail_guard_noise` | `side_effect` | `lower_is_better` | `code8` | guard 参考平坦像素邻域 luma 差均值（噪声放大代理） |
| 7 | `detail_guard_color_error` | `side_effect` | `lower_is_better` | `code8` | guard 内平均色度误差相对目标（色偏/过饱和/去色） |
| 8 | `detail_guard_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | guard 内任一 RGB 通道 0/255 的截断像素百分比（裁切/过增强） |

有效性规则：

- 正常路径下 3 项目标指标恒有效（`haze_region` 像素数足够、参考非退化、场景已触发、换算成功）。
- `detail_guard` 可用（存在、角色为 `guard`、像素数 `>= 8`）时：指标 4、7、8 恒有效；指标 5（halo）需参考
  `edge` 像素 `>= 4`，否则无效，原因 `no_guard_edge_evidence:edge_pixels=<n>:min=4`；指标 6（noise）需参考
  `flat` 像素 `>= 4` 且存在邻接像素对，否则无效，原因
  `no_guard_flat_evidence:flat_pixels=<n>:min=4` 或 `no_guard_flat_evidence:no_neighbor_pairs:flat_pixels=<n>`。
- `detail_guard` 不可用（缺失/角色错/过小）时，指标 4–8 全部无效并写对应原因
  （`missing_roi:detail_guard`、`roi_role_invalid:detail_guard:expected_guard`、`no_guard_evidence:guard_too_small`），
  副作用状态固定 `unmeasured`，note 为 `not_measured: <原因>`。
- 任一整体 `UNVERIFIED` 路径把全部 8 项写为无效并带同一原因；副作用 `unmeasured`，note 为 `not_measured: <原因>`。

---

## 4. 经验阈值（项目经验值，不是行业标准或物理模型参数）

以下常量冻结于 `src/dehaze/dehaze.c` 顶部；调整必须同步修改本文件与 `tests/dehaze/` 断言，不得按单次结果临时调参。

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `DEHAZE_MIN_REGION_PIXELS` | `8` | pixels | `haze_region` 最少像素数，不足即无目标证据 |
| `DEHAZE_MIN_GUARD_PIXELS` | `8` | pixels | `detail_guard` 最少像素数，不足即 guard 不可用 |
| `DEHAZE_MIN_EDGE_PIXELS` | `4` | pixels | guard 中参考边缘像素最少数量（halo 证据） |
| `DEHAZE_MIN_FLAT_PIXELS` | `4` | pixels | guard 中参考平坦像素最少数量（noise 证据） |
| `DEHAZE_EDGE_GRAD_MIN` | `12.0` | code8/px | 参考边缘掩码阈值（`|dx|+|dy|`） |
| `DEHAZE_FLAT_GRAD_MAX` | `2.0` | code8/px | 参考平坦掩码阈值 |
| `DEHAZE_MIN_TARGET_STD` | `2.0` | code8 | 目标参考在 `haze_region` 内最小 luma 标准差（防退化目标） |
| `DEHAZE_MIN_TARGET_RANGE` | `8.0` | code8 | 目标参考在 `haze_region` 内最小 luma 极差（防退化目标） |
| `DEHAZE_TARGET_ABS_DELTA_MIN` | `0.5` | code8 | 目标指标显著变化绝对下限 |
| `DEHAZE_TARGET_REL_DELTA_MIN` | `0.05` | ratio | 目标指标显著变化相对下限（A 值的 5%） |
| `DEHAZE_GUARD_ABS_COST` | `0.75` | code8 | guard target/color/noise 成本绝对下限 |
| `DEHAZE_GUARD_REL_COST` | `0.10` | ratio | guard target/color/noise 成本相对下限（A 值 10%） |
| `DEHAZE_HALO_ABS_COST` | `1.0` | code8 | guard halo 成本绝对下限 |
| `DEHAZE_HALO_REL_COST` | `0.10` | ratio | guard halo 成本相对下限（A 值 10%） |
| `DEHAZE_CLIP_PP_COST` | `1.0` | 百分点 | guard 截断像素占比相对 A 的增加门限 |
| `DEHAZE_SCENE_MATCH_TOL` | `0.25` | code8 | A 与目标近乎逐像素一致的场景未触发容差 |

---

## 5. 判定规则与防误判

记目标指标 A/B 值为 `(A_i, B_i)`；记 guard 指标 `T`（target_error）、`H`（halo）、`N`（noise）、`C`（color_error）、
`K`（clip_pct）。

### 5.1 目标结论（`target_outcome`）

3 项目标指标均为 `lower_is_better`（越小越接近目标）。对每个指标定义显著阈值
`thr_i = max(0.5, 0.05 * |A_i|)`：

```text
if A_i - B_i >= thr_i: 该指标 improved
elif B_i - A_i >= thr_i: 该指标 worse
else: 该指标 no_significant_change
```

聚合规则（保守防误判）：

```text
if 任一目标指标 worse:        target_outcome = worse
elif 任一目标指标 improved:   target_outcome = improved
else:                         target_outcome = no_significant_change
```

- **对比不是越大越好**：`dehaze_region_contrast_error` 是相对目标标准差的绝对偏差；B 拉对比超过目标时误差反而
  增大，判 `worse`，不会因“对比更高”得分。`luma_mae` 与 `color_error` 同理只以“更接近目标”为改善。
- **防盲调**：盲目提亮会抬高 `luma_mae`，盲目加饱和/偏色会抬高 `color_error`，即使另一项（如 contrast error）
  变好，任一目标指标显著 worse 即强制 `target_outcome = worse`。
- **A==B 相同输入**：所有差值 0，目标为 `no_significant_change`，guard 差值 0 无成本；正常有雾 A 对无雾目标时
  最终 `verdict = no_significant_change`（`target_no_significant_change`），绝不判改善。
- **无证据不判提升**：参考缺失/无效/未打开/格式或尺寸不符/退化、`scene_not_triggered`、`haze_region` 缺失/过小
  均直接 `UNVERIFIED`；`detail_guard` 缺失/过小/无 detail 证据时副作用 `unmeasured`，即使目标 `improved` 也由
  `finalize` 判 `UNVERIFIED`（`side_effect_not_measured`）。

### 5.2 明显副作用（`side_effect_status` / `side_effect_note`）

guard 可用且像素数足够时，成本条件（均只在 B 相对 A 变差时触发；A==B 恒不触发）：

| 检查 | 成本条件 | 说明 |
|---|---|---|
| 清晰区整体偏离 | `T_B >= T_A + max(0.75, 0.10*T_A)` | 清晰区相对目标 RGB 误差增大（过增强/改动/涂改/失焦） |
| 光晕/过冲 | `H` 有效且 `H_B >= H_A + max(1.0, 0.10*H_A)` | 参考边缘像素 luma 误差增大（边缘过冲/光晕/晕边） |
| 噪声放大 | `N` 有效且 `N_B >= N_A + max(0.75, 0.10*N_A)` | 参考平坦区邻域 luma 抖动增大（锐化/去雾放大噪声） |
| 色偏/过饱和 | `C_B >= C_A + max(0.75, 0.10*C_A)` | guard 色度误差相对目标增大 |
| 裁切/过增强 | `K_B >= K_A + 1.0 pp` | guard 中任一 RGB 通道 0/255 的像素占比增加 |

状态与 note：

1. guard 不可用（缺失/角色错/过小）→ `unmeasured`，note `not_measured: <原因>`；5 项 guard 指标全部无效。
2. guard 可用且任一成本条件成立 → `cost`，note 以 `cost:` 开头并列出触发项与 A/B 数值：
   `guard_target_error_increase(...)`、`guard_halo_increase(...)`、`guard_noise_amplified(...)`、
   `guard_color_error_increase(...)`、`guard_clip_increase(...)`。
3. guard 可用、无成本项且 `halo` 或 `noise` 至少一项有效（`edge_count >= 4` 或 `flat_count >= 4` 且有邻接差）
   → `clean`，note 写明 guard 各项 A→B 数值；单项不可测的指标写 `guard_halo=not_measured(<原因>)` 或
   `guard_noise=not_measured(<原因>)`，不阻断另一项与其余 guard 指标。
4. guard 可用、无成本项，但 `halo` 与 `noise` 均无证据（参考 guard 既无边缘也无平坦像素，例如平滑斜坡）
   → `unmeasured`，note `not_measured: no_guard_detail_evidence:edge_pixels=<n>:flat_pixels=<n>`；目标改善时
   最终 `UNVERIFIED`（`side_effect_not_measured`），不凭不可测 guard 宣称 clean/improved。

最终 `verdict` 只由 core `isp_eval_module_result_finalize` 按契约 §4.2 表生成：例如
`improved + clean → improved`，`improved + cost → improved_with_cost`，
`improved + unmeasured → unverified`（`side_effect_not_measured`），
`no_significant_change + cost → worse`（`side_effect_cost_without_target_improvement`），`worse + 任意 → worse`。
本模块不自行写“全面改善”，不把合成自检结果表述为真机或 RAW 内部认证。

---

## 6. 测试与夹具（`tests/dehaze/`）

测试为纯 C11、内存 NV12/RGB24 源（实现 `isp_eval_source_ops`），不依赖 `src/io`、不写文件、不写项目外；
测试自带 RGB→NV12 编码器（limited BT.709 / full BT.601，2×2 色度平均）与标准合成场景：
96×64 帧；`haze_region` = `(4,4,52,32)` 含 4 条不同亮度/颜色的 8px 横带（目标 luma 标准差约 57、极差约 149）；
`detail_guard` = `(4,40,52,20)` 含 4px 宽 40/210 竖条与平坦灰区（同时具备参考边缘与参考平坦像素）。
A 臂在 `haze_region` 内以 `0.55*target + 0.45*150` 模拟有雾低对比/色幕，guard 区与目标逐字节一致。
`tests/dehaze/CMakeLists.txt` 注册 6 个 CTest：`dehaze.positive`、`dehaze.counter`、`dehaze.cost`、
`dehaze.reference`、`dehaze.stride`、`dehaze.abnormal`。

| 套件 | 覆盖场景与断言 |
|---|---|
| `dehaze.positive` | limited BT.709 正例：A 有雾、B 等于目标 → `improved`/`clean`/`target_improved`，3 项目标误差显著下降（实测 luma MAE 29.39→0.18、contrast error 25.78→0.04、color error 6.26→0.17），5 项 guard A==B 精确相等；full BT.601 正例同样 `improved`/`clean`；相同输入 A==B（A 有雾、B=A）→ 全部指标 A==B、`no_significant_change`/`clean`；更雾反例 B → 3 项目标均显著变差、`worse`；模块身份（`dehaze` token/枚举、错标 manifest 仍返回 DEHAZE、指标 ID 唯一且属本模块）；`start_frame=2` 从 3 帧源中跳读第 3 帧且指标与单帧正例逐项一致 |
| `dehaze.counter` | 过增强/盲调反例：B 拉对比 1.5×（contrast error 变差、`worse`，即使 luma_mae 变好也被 any-worse 规则拦截）；B 盲目整体提亮 +55（luma_mae 变差、`worse`）；B 盲目饱和度 ×1.8（color_error 变差、`worse`）；目标参考指向不同暗场景时 B 提亮更远离目标、`worse` 不判提升 |
| `dehaze.cost` | 目标改善 + guard 有代价 → `improved_with_cost`/`cost`/`target_improved_with_side_effect_cost`：噪声放大（±18 棋盘噪声，note 含 `guard_noise_amplified`）、光晕/过冲（参考边缘 ±35 过冲，note 含 `guard_halo_increase`）、色偏（RGB `(+20,-6,-20)`，note 含 `guard_color_error_increase`）、裁切（×1.5 截断，note 含 `guard_clip_increase`）；均断言对应 guard 指标 B>A 且 3 项目标仍改善 |
| `dehaze.reference` | 缺参考（`missing_reference:full_color`）、`valid=no`（`invalid_reference:full_color:<reason>`）、未打开（`reference_not_opened:full_color`）、参考 reset/读失败、参考非 PPM 单帧格式、参考尺寸不符、常数/低对比退化目标（`degenerate_reference:...`）、参考等于 A 输出（`scene_not_triggered:arm_a_matches_target_reference`）；缺 `haze_region`、无 primary、`haze_region` 角色错/过小（2×2=4）；缺 `detail_guard`、角色错、1×1 过小 → 目标有效但副作用 `unmeasured`、最终 `unverified`/`side_effect_not_measured`；guard 平滑斜坡无边缘无平坦证据 → `unmeasured`/`unverified`（`no_guard_detail_evidence`）；guard 纯平坦 → halo 无效/noise 有效 → `clean`；guard 1px 棋盘 → noise 无效/halo 有效 → `clean` |
| `dehaze.stride` | 紧凑 stride(96/96) vs padded stride(112/104) 指标逐项 `1e-12` 一致；A/B 不同 padded stride(112/104 vs 120/112) 一致；填充字节保持 `0xA5` 哨兵未被读取/改写；ROI 贴右/下边界（even：haze `(40,40,56,24)`、guard `(0,0,48,32)`）与奇尺寸贴边 ROI（haze `(41,41,55,23)`、guard `(1,1,31,29)`）紧凑/填充 stride 指标一致且均 `improved` |
| `dehaze.abnormal` | NULL 参数 `INVALID_ARG`；缺 manifest/arm 源、开关未确认、ROI 越界/无 primary、`frame_count=0`、PPM 臂拒绝、多帧/warmup 拒绝（`dehaze_evaluates_single_scoring_frame`）、A/B 尺寸/格式/range/matrix 不匹配、源截断（`source_eof_before_expected_frame`）、非法 UV stride 视图（`invalid_frame_view`）、帧视图尺寸不符（`frame_view_mismatch`） |

### 6.1 自测结果

按项目工具链（`scripts/build.ps1`，C11 无扩展，`-Wall -Wextra -Wpedantic`）完成干净全量构建：
**零告警**，CTest **168/168 通过、0 skipped**。直接运行 `isp_eval_test_dehaze.exe`：**1984 checks / 0 failures**
（positive 389、counter 258、cost 284、reference 488、stride 203、abnormal 362）。

另在 `build/`（gitignore，不提交）用真实文件源做 CLI 冒烟联调：96×64 NV12 limited BT.709 + `ref.full_color`
PPM，`module = dehaze`，`switch_confirmed = yes`；CLI 退出码 0，写出 `summary.txt`、`metrics.csv` 与 2 个 ROI 的
8 个局部图 PPM；正例 `verdict: improved`、`verdict_reason: target_improved`、`side_effect: clean`，报告指标
`dehaze_region_luma_mae 29.3947→0.17525`、`dehaze_region_contrast_error 25.776→0.0441827`、
`dehaze_region_color_error 6.26117→0.166408`，guard 5 项 `0→0`。该样本仅用于链路自检，不代表真实 ISP 画质。

### 6.2 建议清单与构造

清单只用既有 schema 1，`module = dehaze`，A/B 为同源同帧 NV12，参考为独立无雾目标 PPM：

```ini
[manifest]
schema = 1
provenance = synthetic_selfcheck
case_id = synthetic_dehaze

[case]
module = dehaze
scene = haze_bands_clear_detail
source_id = synth/render_v04
source_frames = frame 0
exposure_group = single
arm_a_config = dehaze=off
arm_b_config = dehaze=on
switch_confirmed = yes
start_frame = 0
frame_count = 1
warmup_frames = 0

[arm_a]
path = media/off.nv12
format = nv12
width = 96
height = 64
frames = 1
stride_y = 96
stride_uv = 96
range = limited
matrix = bt709

[arm_b]
path = media/on.nv12
format = nv12
width = 96
height = 64
frames = 1
stride_y = 96
stride_uv = 96
range = limited
matrix = bt709

[ref.full_color]
valid = yes
path = media/haze_free_target.ppm
format = ppm
width = 96
height = 64
frames = 1

[roi.haze_region]
x = 4
y = 4
width = 52
height = 32
role = primary

[roi.detail_guard]
x = 4
y = 40
width = 52
height = 20
role = guard
```

构造建议（合成样本对齐约定）：

- 无雾目标（`ref.full_color`）：含可分辨亮度层次与彩色块/条的清晰图（目标 `haze_region` 内 luma 标准差与极差
  远大于退化阈值 2.0/8.0），与 A/B 独立生成，禁止直接复制 A 或 B 的原始输出充当目标。
- 正例：A 在 `haze_region` 呈低对比/亮度抬升/色度压扁的有雾输出；B 相对目标恢复层次与颜色（合成中可令 B 等于
  目标编码输出）；`detail_guard` 已是清晰区，A/B 在 guard 保持与目标一致 → 预期 `improved`/`clean`。
- 反例：B 仅拉高对比（超过目标）、盲目提亮、盲目加饱和或参考换成不匹配/不同场景目标 → 不得 `improved`；
  相同 A/B（A 有雾）→ `no_significant_change`/`clean`；参考为常数/低对比图或复制自 A → `unverified`。
- 代价例：`haze_region` 改善但 `detail_guard` 引入噪声、边缘过冲/光晕、色偏或高光/暗部截断 → 预期
  `improved_with_cost`/`cost`，对应 note 触发项；缺 `detail_guard`/角色错/过小/无 detail 证据 → `unverified`。
- 边界：padded `stride_y/stride_uv`（含 UV 行填充）、ROI 贴右/下边界与奇尺寸 ROI；填充字节用不同哨兵验证不参与
  指标。所有合成结果保持 `provenance = synthetic_selfcheck` 与冻结 `data_note`，不得表述为真实去雾收益。

---

## 7. 联调建议与集成边界

- **公共层无需改动**：`include/isp_eval/analysis.h` 已声明 `isp_eval_eval_dehaze`、在
  `types.h` 注册 `ISP_EVAL_MODULE_DEHAZE`/`dehaze` token、在 `src/core/types.c` 建表、顶层 `CMakeLists.txt` 已把
  `dehaze` 列入 `ISP_EVAL_MODULE_STREAMS` 并自动发现 `src/dehaze`、`tests/dehaze`，`src/cli` 模块表已接入
  `isp_eval_eval_dehaze`/`isp_eval_dehaze`。v0.4 九模块均已合入并可经 CLI 调度；局部裁剪构建若缺少某可选
  模块库，CLI 仍按契约诚实报不可用（退出 3、不写报告），不影响其他可用模块。
- **CLI 清单要点**：`arm_a`/`arm_b` 为相同宽高/帧数/range/matrix 的单帧 NV12，`ref.full_color` 为 `valid = yes`
  的同宽高 PPM 单帧；`[roi.haze_region] role = primary`、`[roi.detail_guard] role = guard`；`frame_count = 1` 且
  `warmup_frames = 0`；`switch_confirmed = yes` 必须如实表示已确认两臂开关生效。
- **真实数据联调**：真实设备素材需由同一源 RAW/同一时序经外部 ISP 得到 OFF/ON 两臂 NV12 输出，并另附独立生成的
  无雾目标 PPM（同宽高）；不得用 A/B 自身或空数据替代目标参考。`provenance = real_device` 仅登记来源，本模块
  只评估输出域目标符合度，不认证 RAW 内部去雾算法/透射率估计/寄存器/参数，也不涉及设备闭环。
- **指标口径沟通**：报告/看板应将 3 项目标指标视为“相对无雾目标的误差”（越低越好），不要将
  `contrast_error` 解读为“对比越高越好”；`detail_guard_halo`/`detail_guard_noise` 是输出域光晕/噪声代理，
  不是物理光晕率或噪声方差标定；`detail_guard_clip_pct` 为 RGB 任一通道 0/255 的像素占比。
- **阈值复核**：本文阈值均为项目经验值（不是行业标准、真机验收门限或物理模型参数）。若真实素材的噪声/压缩/
  色度抽样分布导致误判，应同时更新 `src/dehaze/dehaze.c` 常量、`docs/dehaze.md` 与 `tests/dehaze/` 断言，
  保留反例与 A==B 断言，不得按单次结果挑帧或放宽阈值凑 `improved`。

---

## 8. 复杂度、内存与已知限制

- **时间复杂度**：`O(haze_region 像素数 + 2 × detail_guard 像素数)`；每行按 ROI 宽度调用 core
  `isp_eval_frame_to_rgb8` 做冻结 NV12→RGB8 换算，不遍历 ROI 外像素。模块内置 Newton 开方，不调用 libm。
- **内存**：无堆结构体成员；`haze_region` 与 guard 第一遍各临时分配 3 行 RGB 缓冲（`9 × ROI宽度` 字节），guard
  第二遍临时分配 1 行 RGB 缓冲（`3 × 宽度` 字节）与 9 行 luma 缓冲（`72 × 宽度` 字节）；全部在对应 ROI 统计结束
  或函数返回前释放，内存与 ROI 宽度成正比、与帧高/总帧数无关。分配失败返回 `ISP_EVAL_ERR_NO_MEMORY`。
- **限制**：
  1. 仅支持单帧 NV12 + 同宽高 PPM 目标参考；多帧、PPM 臂、缺/无效/退化目标、缺/过小/无证据 ROI 均 `UNVERIFIED`。
  2. 目标参考决定评估语义：若参考本身不是无雾目标或与场景不匹配，所有目标误差只表示“与声明目标的距离”，
     不代表真实去雾收益。本模块不做语义场景匹配；除共享的整帧自证检查（参考与 A 计分帧整帧逐像素相同）外，
     还在 `haze_region` 内按 RGB MAE、luma MAE、contrast error、chroma error 四项平均误差均 `<= 0.25 code8`
     判定“无雾场景/参考复制自 A”（`scene_not_triggered:arm_a_matches_target_reference`），因此 `haze_region`
     局部与 A 相同、仅差 1 像素/通道或近似相同的参考也会被判 `UNVERIFIED`（全部指标无效、`side_effect=unmeasured`）；
     整帧与 A 逐像素相同时本模块也优先返回该原因，而不是公共原因 `reference_equals_input:*`。该局部阈值与公共
     “整帧逐像素相同”规则的差异见 `docs/contract.md` §12.2.1。
  3. 4:2:0 NV12 色度最近邻换算与目标 PPM 4:4:4 的差异会计入色度误差；测试场景使用 2px 对齐色块以隔离该影响，
     真实素材需知悉色度抽样导致的基线误差。
  4. `detail_guard` 的 halo/noise 掩码由参考梯度阈值（12 / 2 code8/px）确定；guard 若既无边缘也无平坦像素则无法
     给出 detail 证据（副作用 `unmeasured`），纯平坦或 1px 棋盘 guard 仅能测其中一项（note 会标明）。
  5. 阈值与掩码为项目经验值；合成自检只验证指标/判定链路，真机效果需真实同源素材与独立无雾目标另行验收。
