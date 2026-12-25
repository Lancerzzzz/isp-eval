# W7｜Demosaic 效果评估（`isp_eval_demosaic`）

本文件冻结 W7 评估器的输入前提、掩码定义、指标公式、量纲、经验阈值、判定规则、可证明范围与联调约定。
实现位于 `src/demosaic/demosaic.c`，目标 `isp_eval_demosaic`（STATIC，只依赖 `isp_eval_core`）；
测试位于 `tests/demosaic/test_demosaic.c`，CTest 名 `demosaic.eval`。
公共契约仍以 `docs/contract.md` 与 `include/isp_eval/*.h` 为准；本文只补充 Demosaic 模块自身定义。

---

## 1. 定位与最小输入约定

- **评估器不是 ISP**：不读取 RAW/Bayer、不重写或模拟 demosaic、不调用设备 SDK、不联网。
  它比较同一源 RAW 经外部 ISP 得到的 A 臂（基线插值输出）与 B 臂（候选输出）两幅单帧 PPM P6 RGB8，
  以及同一全色参考 `ref.full_color`（PPM P6 RGB8 单帧）；**不是拿 Bayer 直接比 RGB**。
- 输入最低约定（对应 `docs/contract.md` §3）：
  - A/B：`format = ppm`（RGB24，8-bit sRGB 编码码值），单帧；A/B 格式、宽高、帧数、range/matrix 必须一致。
  - 必需参考：`[ref.full_color]` 存在、`valid = yes`、已由 CLI 打开（`input.refs[ISP_EVAL_REF_FULL_COLOR] != NULL`），
    且为单帧 PPM，宽高必须与 A/B 一致。
  - 必需 ROI：至少 1 个 `primary`（目标假色/边缘误差区域，如 `edges`）。
  - 副作用 ROI：至少 1 个 `guard`（细线/清晰度区域，如 `fine_lines`）；缺 `guard` 时目标仍可测，
    但副作用为 `UNMEASURED`，目标改善时最终只能得到 `UNVERIFIED`（`side_effect_not_measured`）。
- 首版仅支持单帧：要求 `manifest->frame_count == 1`。PPM 源自身 `frames = 1`，因此
  `start_frame = 0, warmup_frames = 0`（pair reader 仍会跳过可能存在的预热对，只取计分帧）。
  收到多帧（`frame_count != 1`）返回 `UNVERIFIED`，原因 `unsupported_sequence: demosaic requires frame_count=1`。
- 模块不打开/不关闭任何源，不持有帧视图；只通过 `isp_eval_pair_reader` 与 `isp_eval_source_*` 读取。
  实现**无堆分配、无文件 I/O、无线程、无随机、无 libm**，只做确定性浮点累加。

### 1.1 失败语义与原因优先级

除 API 误用（`out == NULL` 或 `input == NULL` 返回 `ISP_EVAL_ERR_INVALID_ARG`）和内部追加指标失败
（`ISP_EVAL_ERR_INTERNAL`）外，所有缺失/不成立/不对齐情况都返回 `ISP_EVAL_OK` + `UNVERIFIED` 结果，
并在 `verdict_reason`、无效目标指标 `invalid_reason`、`side_effect_note` 保留原因。检查顺序与原因前缀：

1. `isp_eval_pair_reader_open`：`missing_manifest`、`missing_source:arm_a|arm_b`、`switch_not_confirmed`、
   `ab_mismatch: format|dimensions|frame_count|range|matrix ...`、`sequence_invalid: ...`、
   `sequence_out_of_range: ...`、`missing_roi`、`invalid_roi: ...`、`missing_primary_roi` 等（原样写入原因）。
2. A/B 源信息格式：必须为 RGB24/PPM，否则 `unsupported_format: demosaic requires ppm/rgb24 arms`。
3. 比较帧数：`manifest->frame_count != 1` → `unsupported_sequence: demosaic requires frame_count=1`。
4. 参考可用性（`isp_eval_ref_available`）：`missing_reference:full_color`、
   `invalid_reference:full_color:<reason>`、`reference_not_opened:full_color`。
5. 已打开参考源信息：格式非 RGB24 或 `frame_count != 1` →
   `unsupported_format: full_color reference must be ppm single frame`；
   尺寸与 A/B 不一致 → `ab_mismatch: reference dimensions arm=WxH reference=WrxHr`。
6. 参考源 `reset/next/frame_validate` 失败：`reference_reset_failed: ...`、`reference_read_failed: ...`、
   `invalid_reference_frame: ...`；参考帧视图尺寸/格式不符 → `ab_mismatch: reference frame dimensions ...`。
7. 读取计分 A/B 帧：pair reader 错误原样写入；EOF 前无计分帧 → `no_compared_frame`；
   帧格式/尺寸与源信息不一致 → `unsupported_format: ...` / `source_info_mismatch: ...`。
8. 有效参考边缘不足：`no_valid_edge_pixels` 或 `insufficient_edge_pixels`（见 §3、§4）。

早于第 7 步失败的路径会写入一个无效目标指标 `neutral_false_color`（`invalid_reason` 同原因），
并设 `side_effect = unmeasured`（note 为原因文本）。通过全部输入检查但无有效边缘时，
写入无效的 `neutral_false_color` / `neutral_edge_error`，同时仍记录 guard 侧的指标（可测则 `clean/cost`，
不可测则 `unmeasured`），最终因目标指标无效而 `UNVERIFIED`。

---

## 2. 掩码、ROI 一致性与中性/真实彩色分离

所有掩码只由**全色参考帧**与 manifest ROI 决定，因此 A/B 两臂永远使用完全相同的像素集合与计数：

- **ROI 掩码**：`manifest->rois` 中每个 `primary` ROI 进入目标统计，每个 `guard` ROI 进入副作用统计；
  ROI 为半开区间 `[x, x+width) × [y, y+height)`，左上角原点，坐标与全分辨率 RGB 像素一致。
  实现按 manifest 中的 ROI 顺序、逐行扫描累加；重叠 ROI 重叠计数，不合并去重。
- **色彩分离（真实彩色 vs 中性）**：实现内部把 RGB8 码值转为 BT.601 全范围 Y/Cb/Cr（Cb/Cr 居中，单位 `code8`）：
  - `Y  = 0.299*R + 0.587*G + 0.114*B`
  - `Cb = -0.168736*R - 0.331264*G + 0.500*B`
  - `Cr = 0.5*R - 0.418688*G - 0.081312*B`
  - **中性参考像素**：`max(|Cb_ref|, |Cr_ref|) <= 8.0 code8`
  - **真实彩色参考像素**：`max(|Cb_ref|, |Cr_ref|) > 8.0 code8`
  中性伪色指标只用“参考为中性”的像素；真实彩色指标只用“参考为真实彩色”的像素，两者不混算。
  注：这里的 RGB→YCbCr 是评估器内部假色/误差度量变换，与 core `frame.h` 的 NV12→RGB 显示换算无关；
  A/B 均为 RGB24，不经过 NV12 色彩换算。
- **边缘掩码（ROI 局部）**：对参考帧每个像素计算 ROI 内 L1 亮度梯度：
  - `g(x,y) = |dx| + |dy|`，单位 `code8/px`；
  - ROI 内部：`dx = (Y(x+1,y) - Y(x-1,y)) / 2`，`dy = (Y(x,y+1) - Y(x,y-1)) / 2`；
  - ROI 边界：只用 ROI 内可用邻居的**单边差分**（如 `x == x0` 时 `dx = Y(x0+1,y) - Y(x0,y)`；
    `x == x1-1` 时 `dx = Y(x1-1,y) - Y(x1-2,y)`）；ROI 宽或高为 1 时对应轴差分为 0；
  - 梯度只在当前 ROI 内取邻居，**不跨 ROI 采样**，因此 primary/guard 互不渗漏，两臂梯度输入也仅来自各自帧；
  - **边缘像素**：`g(x,y) >= 12.0 code8/px`。
- **最小样本数**：`8` 像素（`DEMOSAIC_MIN_EDGE_PIXELS / DEMOSAIC_MIN_COLOR_PIXELS`）：
  - 中性边缘像素 ≥8 才计算 `neutral_false_color` / `neutral_edge_error`；
  - 真实彩色边缘像素（`edge && !neutral`）≥8 才输出 `color_edge_error`；
  - guard 参考边缘像素 ≥8 才认为 guard 边缘可测（`guard_sharpness` / `guard_zipper` / `guard_edge_error`）；
  - guard 真实彩色像素（不要求是边缘）≥8 才认为 `guard_color_error` 可测。
- 无有效边缘（两类边缘像素均不足）不判改善：结果为 `UNVERIFIED`，原因 `no_valid_edge_pixels`（两类均为 0）
  或 `insufficient_edge_pixels`（至少一类非 0 但均未达 8）。

---

## 3. 指标定义（ID、角色、方向、量纲、公式）

单位约定：
- `code8`：8-bit 码值域的码值单位（0..255 RGB 通道及其线性推导的 Y/Cb/Cr 差值/误差/MAE）。
- `code8/px`：每 1 像素步长的亮度码值梯度幅度（`|dx| + |dy|`）。

所有指标均为 A/B 两臂对**同一参考帧**计算的绝对数值；绝对变化 `delta = b - a`（core `isp_eval_metric_delta`），
不输出百分比列。

| ID | 角色 | 方向 | 单位 | 公式（掩码仅由参考与 ROI 决定） | 有效性 |
|---|---|---|---|---|---|
| `neutral_false_color` | target | `lower_is_better` | `code8` | primary ROI 内参考边缘且中性像素上，`mean( 0.5*(|Cb_arm-Cb_ref| + |Cr_arm-Cr_ref|) )` | 中性边缘像素数 ≥8 |
| `neutral_edge_error` | target | `lower_is_better` | `code8` | 同一中性边缘掩码上，`mean( (|R_arm-R_ref|+|G_arm-G_ref|+|B_arm-B_ref|)/3 )` | 中性边缘像素数 ≥8 |
| `color_edge_error` | target | `lower_is_better` | `code8` | primary ROI 内参考边缘且真实彩色像素上，RGB MAE（同式） | 真实彩色边缘像素数 ≥8；否则为保持中性场景可判定，**不输出该指标**（不是无效目标） |
| `guard_sharpness` | side_effect | `higher_is_better` | `code8/px` | guard ROI 内参考边缘像素上，`mean( g_arm(x,y) )`（ROI 局部亮度梯度，与参考掩码同算子） | guard 边缘像素数 ≥8 |
| `guard_zipper` | side_effect | `lower_is_better` | `code8` | guard ROI 内每个参考边缘像素 `p` 与其**同 ROI 内**右邻/下邻 `q`：`|E_arm(p)-E_arm(q)|` 的均值，`E=Y_arm-Y_ref`；每对计一次 | guard 边缘像素数 ≥8 且邻接对 >0 |
| `guard_edge_error` | side_effect | `lower_is_better` | `code8` | guard ROI 内参考边缘像素上，`mean( RGB MAE )` | guard 边缘像素数 ≥8 |
| `guard_color_error` | side_effect | `lower_is_better` | `code8` | guard ROI 内**所有**真实彩色像素上，`mean( RGB MAE )` | guard 真实彩色像素数 ≥8 |

补充：
- 无有效目标边缘时输出 `neutral_false_color`、`neutral_edge_error` 为无效指标（`invalid_reason` 为
  `no_valid_edge_pixels` 或 `insufficient_edge_pixels`），`target_outcome = inconclusive`，最终 `UNVERIFIED`。
- guard 指标总是输出 4 项（`guard_sharpness`、`guard_zipper`、`guard_edge_error`、`guard_color_error`）；
  不可测时 `invalid_reason` 为：`missing_guard_roi`、`no_valid_guard_edge_pixels`、
  `insufficient_guard_edge_pixels`、`no_adjacent_guard_edge_pairs`、
  `no_real_color_pixels_in_guard_roi`、`insufficient_real_color_pixels_in_guard_roi`。
  副作用的 `guard_color_error` 是否计入 `cost` 仅当它有效。
- 所有有效指标数值必须有限；实现中不会出现 NaN/Inf（见 §5）。
- 同输入 A/B（A 与自身对照）所有 delta 为 0，目标 `no_significant_change`，不会判改善。

---

## 4. 经验阈值与判定规则

### 4.1 经验阈值（冻结于当前评估器版本）

常量定义在 `src/demosaic/demosaic.c` 顶部，均为基于 8-bit 码值域的经验值，**不是**通用 ISP 质量标准：

| 常量 | 值 | 含义/取值依据（经验） |
|---|---|---|
| `DEMOSAIC_NEUTRAL_CHROMA_MAX` | `8.0 code8` | 参考 `max(\|Cb\|,\|Cr\|)` 中性/真实彩色分界；约 3% 满幅色度，容忍轻微灰偏，排除明显彩色 |
| `DEMOSAIC_EDGE_GRAD_MIN` | `12.0 code8/px` | 参考亮度梯度边缘阈值；滤除平坦区/小幅噪声，保留阶跃、斜边、细线 |
| `DEMOSAIC_MIN_EDGE_PIXELS` | `8` 像素 | 目标边缘统计最小样本数，防止 1–2 像素偶然改善 |
| `DEMOSAIC_MIN_COLOR_PIXELS` | `8` 像素 | guard 真实彩色统计/目标真实彩色边缘最小样本数 |
| `DEMOSAIC_ABS_DELTA_MIN` | `0.5 code8` 或 `0.5 code8/px` | 显著变化的最小绝对差；约 0.2% 满幅，高于 8-bit 量化/舍入噪声 |
| `DEMOSAIC_REL_DELTA_MIN` | `0.05`（5%） | 相对 A 值的最小变化比例；与绝对阈值取大者，抑制小基数上的微小波动影响 |

变化判定（每个指标独立）：`threshold(a) = max(0.5, 0.05 * |a|)`。
- `lower_is_better`：`a - b >= threshold(a)` → improved；`b - a >= threshold(a)` → worse；否则 unchanged。
- `higher_is_better`：`b - a >= threshold(a)` → improved；`a - b >= threshold(a)` → worse；否则 unchanged。
- 比较使用 `>=` 与 IEEE-754 double；若输入恰好落在阈值附近约 `1e-9` 内，结论可能受浮点舍入影响（见 §5），
  不应把样本调到阈值边界来制造改善/变差。
- 这些阈值需在 `provenance = real_device` 数据上另行校准并随契约/评估器版本更新；当前实现不为单个样本调参。

### 4.2 目标聚合

1. 若无有效目标指标（中性边缘与真实彩色边缘均未达最小样本数）→ 无效目标指标 + `UNVERIFIED`
   （原因 `no_valid_edge_pixels` / `insufficient_edge_pixels`），`target_outcome = inconclusive`。
2. 否则若任一有效目标指标判定为 **worse** → `target_outcome = worse`（保守：任一目标维度退化即视为变差）。
3. 否则若任一有效目标指标判定为 **improved** → `target_outcome = improved`。
4. 否则 → `target_outcome = no_significant_change`。

### 4.3 副作用聚合（guard）

- 无 guard ROI → `side_effect_status = unmeasured`，note `missing_guard_roi`。
- 有 guard ROI 但参考边缘像素为 0 / 不足 8 → `unmeasured`，note `no_valid_guard_edge_pixels` /
  `insufficient_guard_edge_pixels`。
- 有 guard 参考边缘像素 ≥8 → 测得的副作用指标参与判定：
  - `guard_sharpness` 变差（B 低于 A 超过阈值）→ cost（边缘变糊/细节损失）；
  - `guard_zipper` 变差（B 高于 A 超过阈值）→ cost（拉链/震荡伪影加重）；
  - `guard_edge_error` 变差（B 高于 A 超过阈值）→ cost（guard 边缘误差增大）；
  - `guard_color_error` 有效且变差 → cost（真实彩色损失/抹色；如 guard 无真实彩色像素则该项无效、不计）；
  - 任一 cost → `side_effect_status = cost`，note 以 `cost:` 开头并列出项名
    （`guard_sharpness_drop` / `guard_zipper_increase` / `guard_edge_error_increase` / `guard_color_error_increase`）；
  - 否则 `clean`，note 说明已测 guard 参考边缘像素且各项在阈值内。
- 若 `guard_zipper` 无邻接对而无效，其余 guard 边缘指标仍参与 clean/cost 判定（正常 ≥8 边缘像素的 ROI 必有邻接对）。

### 4.4 最终结论

交给 core `isp_eval_module_result_finalize` 按契约 §4.2 冻结表生成，模块不自写“全面改善”：

| target_outcome | side_effect | verdict | verdict_reason |
|---|---|---|---|
| `worse` | 任意 | `worse` | `target_outcome_worse` |
| `no_significant_change` | `clean`/`unmeasured` | `no_significant_change` | `target_no_significant_change` |
| `no_significant_change` | `cost` | `worse` | `side_effect_cost_without_target_improvement` |
| `improved` | `clean` | `improved` | `target_improved` |
| `improved` | `cost` | `improved_with_cost` | `target_improved_with_side_effect_cost` |
| `improved` | `unmeasured` | `unverified` | `side_effect_not_measured` |
| 任一目标指标无效 | 任意 | `unverified` | 保留显式原因（缺失参考/无有效边缘/错位等） |

因此：缺参考、参考无效、参考未打开、A/B 或参考错位、无有效边缘、缺 guard（目标改善时）都不会输出
`improved`/`improved_with_cost`。

---

## 5. 量纲、可证明范围与数值边界

- **定义域**：PPM P6 RGB8 三通道码值 `0..255`；三帧（A/B/参考）同尺寸且已通过 `isp_eval_frame_validate`
  与尺寸一致性检查；非 8-bit、NV12、错尺寸/错格式由前置检查转为 `UNVERIFIED`，不进入数值计算。
- **有限值与可证明界**（所有运算为 double，无开方/三角函数/libm）：
  - `Y ∈ [0,255]`；`Cb, Cr ∈ [-127.5, 127.5]`；`0.5*(|ΔCb|+|ΔCr|) ∈ [0,127.5]`；RGB MAE `∈ [0,255]`。
  - ROI 局部梯度：内部中心差分每轴 `≤127.5`，ROI 边界单边差分每轴 `≤255`，故
    `g ∈ [0,510]`，`guard_sharpness ∈ [0,510] code8/px`。
  - `E = Y_arm - Y_ref ∈ [-255,255]`，相邻误差差 `|E(p)-E(q)| ∈ [0,510]`，
    故 `guard_zipper ∈ [0,510] code8`。
  - 所有计数用 `uint64_t`，均值分母为实际样本数（均 ≥8，不会除 0）；因此所有有效指标必为有限非负实数，
    落在上述范围内。
- **累加精度**：对可行帧缓冲（ROI 面积 `≤ 2^31` 像素），单项累加和上界 `≤ 2^31 * 510 < 2^41`，
  远小于 IEEE-754 binary64 的精确整数上限 `2^53`；二进制小数的舍入误差相对阈值（最小 0.5）可忽略。
  唯一需注意的是指标差值恰好落在 `threshold(a)` 的 `~1e-9` 邻域时可能因平台/舍入方向改变分类；
  实际判定应远离阈值边界。
- **可证明行为范围**：
  - 掩码/ROI 对两臂严格一致（只依赖参考帧与 manifest ROI，不依赖任一臂结果大小）；
  - ROI 局部梯度与 guard zipper 邻居对限制在同一 ROI 内，ROI 之间不互相采样；
  - 无堆分配、无全局可变状态、无 I/O；同一输入在任意调用顺序下结果完全可复现（确定性行主序累加）；
  - 缺失参考/无效参考/未打开参考/格式或尺寸不一致/多帧/开关未确认/无 primary ROI/ROI 越界/无有效边缘
    均由结构或参考掩码触发 `UNVERIFIED`，不会默认通过或凭占位常数判改善。
- **不可证明/未覆盖的限制**：
  - 评估器假设 A/B 来自同一源 RAW（由 manifest `source_id`/`source_frames`/`provenance` 记录语义保证），
    自身无法验证 RAW 来源；同尺寸内容平移（错位）无法被结构检查发现，会表现为对参考误差增大；
    两臂相同且都相对参考错位时结果为 `no_significant_change`（不会误判改善，已测）；
  - 指标只统计 manifest ROI 内像素；ROI 未覆盖目标边缘或 guard 细线时结论不适用该区域外；
  - 阈值是经验值，不是真机画质标准；真机数据需要按 `real_device` 重新校准；
  - 不直接评估 Bayer 域、不替代 ISP 实现、不提供绝对色准结论（色准由 CCM/色卡模块负责）。

---

## 6. 测试覆盖与构建证据

测试为**纯 C11 内存源**（`mem_source` 实现 `isp_eval_source_ops`，不写文件、不依赖 `isp_eval_io`），
用 `malloc/calloc` 仅构造测试图像与期望场景；每次评估后校验指标结构、ID 唯一性、数值有限性、
无效原因非空、结果最终化与 verdict/reason。共 11 个案例组、1514 条断言，覆盖任务要求：

| 案例组 | 覆盖点 |
|---|---|
| `improved_neutral` | 目标提高：A 中性斜边假色幅度 20、B 等于参考 → `improved`/`clean`；断言 `neutral_false_color` A=`12.50048`、B=0，`neutral_edge_error` A=`13.3333`、B=0，guard 清晰度/zipper/edge_error 有效且无代价；无真实彩色时 `color_edge_error` 不输出，`guard_color_error` 无效原因 `no_real_color_pixels_in_guard_roi` |
| `same_input` | 相同输入：A=A（含假色）与 A=B=参考两种，均 `no_significant_change`、delta 为 0、不判改善 |
| `reverse_worse` | 反向变差：B 假色幅度 40 > A 20 → `worse`/`target_outcome_worse`，断言 A/B 数值 |
| `blur_improved_with_cost` / `blur_no_target_change_worse` | 边缘变糊/细节损失：guard 水平 3 抽头模糊 → `guard_sharpness` 下降、`guard_zipper`/`guard_edge_error` 上升；目标提高时 `improved_with_cost`，目标不变而副作用代价时 `worse`/`side_effect_cost_without_target_improvement` |
| `color_wash_primary` | 抹色：B 把 primary 真实彩色区去饱和为灰度以换取中性假色下降 → `color_edge_error` 变差使目标 `worse`；同时断言中性指标仅由中性区边缘计算（A=`12.50048`） |
| `color_wash_guard_cost` | guard 真实彩色被抹色：目标中性假色改善但 `guard_color_error`/`guard_edge_error` 变差 → `improved_with_cost`，note 含 `guard_color_error_increase` |
| `invalid_reference` | 无效参考：缺失/`valid=no`/未打开/参考为 NV12/参考读失败/参考 reset 失败/参考尺寸不符/参考多帧 → 全部 `UNVERIFIED` 且原因前缀正确、指标无效原因保留 |
| `misalignment_and_controls` | 错位与控制：`switch_confirmed=no`、缺 primary、ROI 越界、A/B 尺寸不符、A/B 格式不符、双 NV12 臂、多帧、参考内容同尺寸平移且两臂相同 → 均不误判改善 |
| `no_edges_and_boundaries` | 边界：全平坦参考无有效边缘、仅 4 个边缘像素不足、缺 guard（目标改善→`side_effect_not_measured`）、guard 平坦无边缘、单像素 primary ROI（ROI 局部梯度为 0→无有效边缘且 guard 独立可测） |
| `boundary_full_frame_and_minimal` | 边界：全帧 ROI（含首末行/列单边差分）仍正确判定 `improved`；1×1 最小帧/ROI 不越界崩溃 |

构建方式（本机工具链，沿用 `scripts/build.ps1`，不改全局设置、不下载/安装）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

实测结果（GCC 8.1.0 MinGW-w64，VS bundled CMake 3.22.22040401 + Ninja，C11 无扩展，`-Wall -Wextra -Wpedantic`）：
- 零编译告警；生成 `libisp_eval_demosaic.a` 与 `isp_eval_test_demosaic.exe`。
- CTest `2/2` 通过：`contract_core`、`demosaic.eval`；`demosaic.eval` 直接运行输出
  `demosaic test: 1514 checks, 0 failures`。
- 所有构建/临时文件在项目内 `build/dev/`。

---

## 7. 样本与联调注意事项（W9 / W8 / W10 / W1）

- **W9 合成样本 `synthetic_demosaic`**：
  - `[arm_a]`、`[arm_b]`：`format = ppm`、`frames = 1`、相同宽高；`[ref.full_color]`：`valid = yes`、
    `format = ppm`、`frames = 1`、宽高与臂一致；`[case]` 中 `module = demosaic`、
    `start_frame = 0`、`frame_count = 1`、`warmup_frames = 0`、`switch_confirmed = yes`。
  - `primary` ROI（如 `edges`）内参考需包含至少 8 个满足边缘阈值的像素（中性斜边/纹理，或真实彩色边缘）；
    仅平坦区或边缘像素不足会按设计得到 `UNVERIFIED`（`no_valid_edge_pixels`/`insufficient_edge_pixels`）。
  - `guard` ROI（如 `fine_lines`）内参考需包含至少 8 个边缘像素（梯度 ≥12 code8/px），
    否则副作用 `unmeasured`，目标改善也只会是 `UNVERIFIED`（`side_effect_not_measured`）。
  - 推荐的合成方向：参考含中性斜边（用于假色）+ 中性细线（用于 guard 清晰度），可另含真实彩色边/块；
    A 臂模拟基线插值在中性斜边上的假色/拉链；B 臂改善假色且保持 guard 亮度梯度；若要演示副作用代价，
    可让 B 在 guard 模糊或对真实彩色去饱和，预期 `improved_with_cost`/`worse`。
  - 合成样本仅用于 `synthetic_selfcheck`，报告保留 `data_note`，不得表述为真机效果。
- **W8 报告**：直接使用本模块 `isp_eval_module_result` 的指标 ID/role/direction/unit 与 `side_effect_*`；
  无效指标 `invalid_reason` 已填；`delta = b - a` 绝对差，无百分比列；报告局部图仍由 W8 用 core 换算生成。
- **W2/IO 与 CLI**：本模块不依赖 `isp_eval_io` 即可单测；CLI 需按契约打开 `arm_a`/`arm_b` 与
  `valid=yes` 的 `ref.full_color` 放入 `input.refs[ISP_EVAL_REF_FULL_COLOR]`，并在结束后关闭；
  模块不打开/关闭源。PPM 源 `frames` 必须为 1，多帧/格式不符由评估器或清单/源检查转 `UNVERIFIED`。
- **W10 QA**：可重点复核原因字符串（§1.1）、缺 guard 的 `side_effect_not_measured`、
  无效/缺失参考、A/B 尺寸/格式错位、多帧、全帧边界与 1×1 边界；`docs/demosaic.md` 即模块阈值与单位冻结说明。
- **越界检查**：本路只写 `src/demosaic/**`、`tests/demosaic/**`、`docs/demosaic.md`，未改公共头、
  顶层 `CMakeLists.txt`、其他路目录或主工作区。
