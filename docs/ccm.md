# W6：CCM 色卡 A/B 评估（`isp_eval_eval_ccm`）

本文档冻结 W6 的 CCM 评估定义、色彩数学、指标单位、判定门限（**经验门限，非行业标准**）、未验证原因与已知局限。
公共契约见 [`contract.md`](contract.md) 第 3–4 节；本模块不修改公共头/顶层构建/契约，仅使用已冻结接口。

- 目标文件：`src/ccm/ccm.c`（求值器）、`src/ccm/color.c` + `ccm_color.h`（内部色彩数学）
- 构建目标：`isp_eval_ccm`（STATIC，只依赖 `isp_eval_core`）
- 测试：`tests/ccm/test_ccm_color.c`、`tests/ccm/test_ccm_eval.c`（CTest 名 `ccm.color_math`、`ccm.evaluation`）
- 独占路径：`src/ccm/**`、`tests/ccm/**`、`docs/ccm.md`

## 1. 定位与输入约定

CCM 评估器比较**同一色卡场景**下 A 臂（OFF/基线）与 B 臂（ON/候选）相对给定色卡参考的偏色误差；它是评估器，不实现 CCM，也不按图拟合颜色。

契约要求（`docs/contract.md` §3）：

| 项 | 要求 | 缺失/不满足时 |
|---|---|---|
| A/B 输入 | NV12 或 PPM 单帧；A/B 格式/宽高/帧数/range/matrix 必须一致 | 由 `isp_eval_pair_reader_open` 拒绝，转 `UNVERIFIED`（`ab_mismatch:*` 等） |
| 必需 ROI | 名为 `chart` 的 `primary` ROI（臂帧上色卡外接框） | `missing_roi:chart` 或 `invalid_roi:chart_not_primary` |
| 必需参考 | `ref.color_chart` 声明 `valid=yes` 且源已打开：PPM RGB8 单帧 + `chart_cols/chart_rows/chart_inset` | `missing_reference:color_chart` / `invalid_reference:color_chart:<原因>` / `reference_not_opened:color_chart`，或运行时参考格式/帧数/网格校验失败 |
| 序列边界 | 首版只评估单帧（`manifest->frame_count == 1`） | 多帧返回 `UNVERIFIED`，原因 `unsupported_frame_count:<n>`；`warmup_frames` 可大于 0，求值器通过 pair reader 跳过预热帧，只取首个计分帧 |
| 开关确认 | `switch_confirmed=yes` | pair reader 返回 `switch_not_confirmed` → `UNVERIFIED` |

实现顺序（`src/ccm/ccm.c`）：

1. 初始化 `isp_eval_module_result` 为 `ISP_EVAL_MODULE_CCM`；空 `out`/`input` 是 API 误用，返回 `ISP_EVAL_ERR_INVALID_ARG`。
2. `isp_eval_pair_reader_open`（校验开关、A/B 对齐、序列边界、ROI 合法且至少一个 primary；重置臂源）。
3. 查找名为 `chart` 的 ROI 且必须为 `primary`。
4. `isp_eval_ref_available` 检查 `ref.color_chart` 声明/有效性/是否已打开，原因原样写入结果。
5. 检查 `frame_count == 1`。
6. 校验参考源本身：`RGB24`（PPM）、`frame_count == 1`、`FULL + RGB`、帧视图合法、首帧可读；并按参考整图与 `chart` ROI 分别校验网格采样框非空。
7. 读参考首帧（`reset` + `next`；求值器不拥有、不关闭参考源），再通过 pair reader 迭代到首个 `!is_warmup` 的计分帧（跳过预热帧）。
8. 逐色块采样、换算、计算指标；按经验门限设定 `target_outcome` 与副作用状态，**始终调用 `isp_eval_module_result_finalize`** 生成最终结论。

> 参考源由 CLI 按契约打开并放入 `input.refs[ISP_EVAL_REF_COLOR_CHART]`；求值器只使用 source 包装函数，不打开/关闭/释放任何源。帧视图只在处理当前对时借用，不跨 `pair_reader_next` 保存。

## 2. 色卡采样冻结规则

严格按 `docs/contract.md` §3 的 CCM 冻结采样约定实现：

- 对 `ref.color_chart` **整图**（宽 `W_ref`、高 `H_ref`）和臂帧 `chart` ROI（宽 `W_roi`、高 `H_roi`）**各自独立**按 `chart_cols × chart_rows` 划分；不要求参考与 ROI 尺寸相同，也不把 ROI 单应映射到参考坐标，只按格子索引一一对应。
- 格子边界（整数向下取整）：`x0 = col*W/cols`、`x1 = (col+1)*W/cols`（`y` 同理，使用 `uint64` 乘除避免溢出）。
- 每格采样框半开区间：`[x0 + inset, x1 - inset) × [y0 + inset, y1 - inset)`，`inset = chart_inset` 同时作用于参考格与 ROI 格。
- 每格块值为采样框内 RGB 的算术均值（保留 `double`，不先量化回整数再转 Lab）。
- 网格非空条件：`floor(W/cols) > 2*inset` 且 `floor(H/rows) > 2*inset`（格子宽度只可能为 `floor(W/cols)` 或 `ceil(W/cols)`，因此该条件保证所有采样框非空）。参考或 ROI 任一不满足 → `UNVERIFIED`（`invalid_chart_grid:color_chart` 或 `invalid_chart_grid:chart_roi`）；`chart_cols/rows == 0` → `invalid_chart_grid:zero_grid_dimension`。
- 每个采样像素经 core 冻结换算 `isp_eval_frame_to_rgb8` 转为 RGB8（RGB24 原样复制；NV12 按帧 `range`/`matrix` 限幅、矩阵转换、夹到 0..255 四舍五入，色度最近邻）。采样按行转换，求值器只额外分配一条采样行缓冲与每色块 ΔE00 数组（无整帧拷贝）。

## 3. 色彩数学与固定色域白点

`src/ccm/color.c` 实现确定性双精度数学，**不链接 libm**（自实现 sqrt / x^2.4 / cbrt / exp / atan2 / sin/cos，保持零额外依赖与 MinGW `-static` 可链接）：

1. **传递函数（sRGB EOTF）**：输入 RGB8 按 sRGB 编码处理，`c = v/255`：
   - `c <= 0.04045`：`linear = c / 12.92`
   - `c > 0.04045`：`linear = ((c + 0.055) / 1.055) ^ 2.4`
2. **固定色域与白点（sRGB 基色 + D65）**：线性 RGB → CIE XYZ：
   ```
   X = 0.4124564 R + 0.3575761 G + 0.1804375 B
   Y = 0.2126729 R + 0.7151522 G + 0.0721750 B
   Z = 0.0193339 R + 0.1191920 G + 0.9503041 B
   ```
   固定白点 `Xn=0.95047, Yn=1.00000, Zn=1.08883`。
3. **CIE L\*a\*b\*（D65）**：
   - `f(t) = cbrt(t)` 若 `t > (6/29)^3`，否则 `f(t) = t/(3*(6/29)^2) + 4/29`
   - `L* = 116 f(Y/Yn) - 16`、`a* = 500(f(X/Xn) - f(Y/Yn))`、`b* = 200(f(Y/Yn) - f(Z/Zn))`
   - 色块彩度 `C*ab = sqrt(a*^2 + b*^2)`。
4. **CIEDE2000（ΔE00）**：按 Sharma, Wu & Dalal (2005) 标准公式，`kL = kC = kH = 1`，含 `G` 项、色相环绕、`T`、`Δθ`、`Rc`、`SL/SC/SH`、`RT` 修正；实现已用该文 20 组标准算例自检（见第 7 节）。
5. **不使用自适应拟合**：A 臂、B 臂与参考使用同一固定换算与同一白点；不做逐图白平衡、3×3 矩阵求解、归一化或按参考拟合去偏色，因此不会把真实偏色“拟合消失”。

说明：

- PPM `RGB8` 直接按 sRGB 编码解释；NV12 先经 contract §1.3 的冻结换算得到 RGB8，再按同一 sRGB 传输函数与固定 sRGB/D65 色域进入 Lab。求值器不读取 RAW/设备元数据，也不解析 ICC。
- 固定 sRGB/D65 是**假设**，不是对每个数据集实际显示色域/白点的测量；详见第 6 节绝对色准声明。

## 4. 指标定义（固定 ID / 角色 / 单位）

共 5 项指标（≤16 上限），每项有效时 A/B 为有限数，单位与方向如下：

| 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|
| `ccm_de00_median` | `target` | `lower_is_better` | `dE00` | 全部 `P = chart_cols × chart_rows` 个色块相对参考的 ΔE00 的**中位数**；`P` 为偶数时取排序后中间两项平均。**唯一目标指标，目标判定优先看它。** |
| `ccm_de00_max` | `side_effect` | `lower_is_better` | `dE00` | 全部色块 ΔE00 的最大值（最差色块/离群点，用于“极差/尾部”检查）。 |
| `ccm_de00_range` | `side_effect` | `none` | `dE00` | 全部色块 ΔE00 的极差 `max - min`（分布诊断，不单独触发代价）。 |
| `ccm_neutral_de00_max` | `side_effect` | `lower_is_better` | `dE00` | 参考中性块上的最大 ΔE00；**参考中性块**定义为参考块 Lab 彩度 `C*ab <= 8.0`（经验门限，Δab 单位）；用于测中性灰偏色。无中性块时该项 `valid=false`，原因 `no_neutral_patch`。 |
| `ccm_clip_fraction` | `side_effect` | `lower_is_better` | `fraction` | 臂帧 `chart` ROI 所有色块采样框内“任一 RGB 通道为 0 或 255”的像素数 ÷ 采样像素总数（像素只计一次；0..1）。两臂各自统计；用于测裁切/截断。 |

- 所有指标 A/B 值均为“相对参考”的误差量；`delta = b - a` 由公共 `isp_eval_metric_delta` 提供（不做百分比列）。
- 中性块判定**只看参考色**（`C*ab <= 8.0`），不根据臂图拟合或猜测色卡排布；因此同一参考下 A/B 使用完全相同的中性块集合。
- 极差 `ccm_de00_range` 仅作诊断：若整体误差下降而最小值降得更多，极差会变大但并非质量代价，因此不以极差单独判 `cost`；尾部风险由 `ccm_de00_max` 守护。
- 裁切统计基于转换后的 RGB8（NV12 经冻结换算夹到 0..255 后的结果）；参考自身被裁切不会改变本指标定义，相关局限见第 6 节。

## 5. 判定规则与经验门限

门限常量集中在 `src/ccm/ccm.c` 顶部（全部为**经验门限**，用于让判定确定、可复现、可审查；不是行业标准，后续如需调参只改常量并同步本文档/测试）：

```c
CCM_MEDIAN_ABS_MIN   0.5    /* ΔE00，约半个人眼 JND */
CCM_MEDIAN_REL_FRAC  0.10   /* 相对 A 臂 10% 护栏 */
CCM_NEUTRAL_CHROMA_MAX 8.0  /* 参考块 C*ab <= 8 视为近中性 */
CCM_SIDE_ABS_MIN     1.0    /* ΔE00，约 1 个 JND */
CCM_SIDE_REL_FRAC    0.10   /* 相对 A 臂 10% 护栏 */
CCM_CLIP_ABS_MIN     0.01   /* 采样像素的 1% */
CCM_CLIP_REL_FRAC    0.10   /* 裁切比例相对增加 10% */
```

### 5.1 `target_outcome`（优先 ΔE00 中位数）

记 `A_med = ccm_de00_median.a`、`B_med = ccm_de00_median.b`，目标容差
`T_med = max(0.5, 0.10 × A_med)`（单位 ΔE00）：

- `B_med <= A_med - T_med` → `target_outcome = improved`
- `B_med >= A_med + T_med` → `target_outcome = worse`
- 其余 → `target_outcome = no_significant_change`

解释：CIEDE2000 约 1.0 为常用“刚好可察觉差异（JND）”经验值；绝对门限取 0.5（约半个 JND）避免把舍入/微小数值噪声当改善，同时要求相对 A 臂至少 10% 的降幅，防止高基线（例如 A 中位数 50 → B 49.2）把 1% 的微小变化判成显著改善。A 与自身对比（A/B 完全相同）中位数差为 0，必落入 `no_significant_change`。

### 5.2 副作用检查（`clean` / `cost`）

完成采样后副作用**必然已测量**（`ccm_de00_max` 与 `ccm_clip_fraction` 恒有效；中性块可选），满足“必须有一项明显副作用检查”，不会把完成的评估置为 `unmeasured`。以下任一项成立则 `side_effect_status = cost`，否则 `clean`：

1. **中性灰偏色**（仅当存在参考中性块，`ccm_neutral_de00_max` 有效）：
   `B_neutral >= A_neutral + max(1.0, 0.10 × A_neutral)`。
   即中性块最大误差至少恶化约 1 个 ΔE00（1 JND）且相对增加 ≥10%，用于捕捉“整体彩块变好但灰/白平衡变差”的偏色退化。
2. **裁切/截断**：
   `B_clip - A_clip >= 0.01`（采样像素的 1 个百分点）且（`A_clip == 0` 时 `B_clip > 0`；否则 `B_clip >= 1.10 × A_clip`）。
   即裁切像素比例绝对增加至少 1 个百分点且相对增加至少 10%，避免高裁切基线上的微小波动误报。
3. **最差色块/尾部退化**：
   `B_max >= A_max + max(1.0, 0.10 × A_max)`。
   即最差色块误差至少恶化约 1 个 ΔE00 且相对增加 ≥10%，捕捉中位数改善但个别色块明显变差（离群/尾部）的代价。

无中性块时 `ccm_neutral_de00_max` 标为无效（`no_neutral_patch`），该项不触发 `cost`；裁切与最差色块仍正常测量。副作用说明 `side_effect_note`（≤255 字节，超长截断）以 `clean: ...` 或 `COST[触发项...]: ...` 开头，列出中性块 A/B/容差（或 `unmeasured(no_neutral_patch)`）、裁切 A/B/容差、最差块 A/B/容差、极差 A/B，明确写出了检查了什么以及阈值。

### 5.3 最终结论

求值器只设置 `target_outcome`、副作用状态与指标，最终 `verdict`/`verdict_reason` 一律由 core 的 `isp_eval_module_result_finalize` 按 contract §4.2 冻结规则生成：

- `improved` + `clean` → `improved`（`target_improved`）
- `improved` + `cost` → `improved_with_cost`（`target_improved_with_side_effect_cost`）
- `no_significant_change` + `cost` → `worse`（`side_effect_cost_without_target_improvement`）
- `worse`（任意副作用）→ `worse`（`target_outcome_worse`）
- `improved` + `unmeasured` → `unverified`（`side_effect_not_measured`；正常求值路径不会出现，只有提前未验证时）
- 目标指标无效/`inconclusive` → `unverified`（保留求值器显式原因，如 `missing_reference:color_chart`）

### 5.4 未验证（`UNVERIFIED`）原因清单

提前失败时返回 `ISP_EVAL_OK`，结果 `verdict=unverified`、`target_outcome=inconclusive`、`side_effect=unmeasured`，并追加 5 项无效指标（`invalid_reason` 与原因一致）：

| 原因（`verdict_reason`） | 触发条件 |
|---|---|
| pair reader 错误消息：`missing_manifest`、`missing_source:arm_a`/`arm_b`、`switch_not_confirmed`、`source_info_invalid:*`、`ab_mismatch:*`、`sequence_invalid:*`、`sequence_out_of_range:*`、`missing_roi`、`invalid_roi_count`、`invalid_roi:*`、`missing_primary_roi` | `isp_eval_pair_reader_open` 校验失败（原因取 core 的 `err.message`） |
| `missing_roi:chart` | 没有名为 `chart` 的 ROI（但可能存在其他 primary） |
| `invalid_roi:chart_not_primary` | 存在 `chart` ROI 但 `role != primary` |
| `missing_reference:color_chart` / `invalid_reference:color_chart:<reason>` / `reference_not_opened:color_chart` | `isp_eval_ref_available` 返回不可用（清单未提供 / `valid=no` 带原因 / 声明有效但 CLI 未打开） |
| `unsupported_frame_count:<n>` | `manifest->frame_count != 1`（首版单帧模块） |
| `invalid_chart_grid:zero_grid_dimension` / `invalid_chart_grid:chart_roi` / `invalid_chart_grid:color_chart` / `invalid_chart_grid:empty_sample` | 网格行列数为 0 或采样框为空 |
| `invalid_reference:color_chart:unsupported_format_expected_ppm` / `:not_single_frame` / `:not_rgb_full_range` / `:frame_info_mismatch` / `:no_frame` / `:info:*` / `:reset:*` / `:next:*` / `:frame:*` | 参考源实际格式/帧数/range/matrix/帧视图或读取失败（即使清单声明 `valid=yes`，运行时仍复核） |
| `missing_compared_frame` | pair reader 未返回计分帧即 EOF |
| `sample_failed:<detail>` / `unsupported_sample_width` | core 行转换失败或采样宽度溢出（正常输入不会触发） |
| `no_memory` | 内部数组/行缓冲分配失败（返回硬错误 `ISP_EVAL_ERR_NO_MEMORY`，同时尽量保留 `UNVERIFIED` 结果） |

API 误用（`input == NULL`、`out == NULL`）返回硬错误 `ISP_EVAL_ERR_INVALID_ARG` 并写 `err`；其余输入不可用一律按契约转 `UNVERIFIED`，不丢弃原因、不默认通过。

## 6. 可靠性、绝对色准声明与已知局限

- **相对评估，不证明绝对色准**：本模块只回答“在给定参考色卡与固定 sRGB/D65 假设下，B 臂相对 A 臂是否更接近参考”。清单不携带 ICC/色域/白点/照度/色卡光谱/测量不确定度等元数据；若参考色卡本身不可靠、拍摄色域/白点/传递函数未知或与 sRGB/D65 不符、参考被裁切/过曝/欠曝，或 NV12 的 range/matrix 元数据有误，结果都**不能**作为绝对色准或设备色彩认证结论。
- **参考可靠性**：清单 `valid=no`、缺参考、未打开参考 → 直接 `UNVERIFIED`；声明 `valid=yes` 但运行时参考不是 PPM RGB24 单帧、读帧失败或网格采样框为空 → `UNVERIFIED`。参考图内部的高光/暗部裁切或超出 sRGB 色域无法恢复，此时只能依赖其与臂图的一致性；文档/报告不得据此宣称绝对色准。
- **固定色域**：所有三路（参考、A、B）都按 sRGB 基色与 D65 白点换算；若实际数据是广色域/其他白点，绝对 Lab 坐标会有系统偏差，但同一假设下 A/B 的**相对排序**仍用于本工具判定；需要绝对色准时必须补充可靠色彩表征与独立测量。
- **不拟合去偏色**：没有按图求解白平衡/CCM/归一化；因此不会掩盖真实偏色，也不会把“参考与臂图共有的色彩偏移”当成已校正。
- **单帧首版**：只评估首个计分帧（`frame_count=1`）；`warmup_frames` 仅被跳过，不参与统计；多帧返回 `UNVERIFIED`。不支持时序稳定性、照度变化、局部非均匀性的额外建模（只按格子均值比较）。
- **中位数鲁棒性与尾部**：目标优先中位数，少数离群块不会主导目标改善；尾部/离群通过 `ccm_de00_max`、`ccm_de00_range` 与最差块副作用门限显式暴露，避免“平均好看但局部崩坏”被隐藏。
- **裁切定义**：按采样框内转换后 RGB8 任一通道恰为 0 或 255 的像素比例统计；不区分高光/暗部裁切，也不检测接近 255 的软裁切/压缩；参考自身裁切不纳入副作用比较。
- **中性块识别**：仅凭参考彩度 `C*ab <= 8.0` 判定，色卡若无近中性块则无法测灰偏（`no_neutral_patch`），此时仅裁切/最差块可参与副作用判定；文档/报告应保留该无效原因，不得静默当作“中性无偏色”。
- **门限经验性**：0.5/1.0 ΔE00、10%、1% 采样像素等门限是基于 JND 经验与本工具自检场景的经验值，不是普适标准；针对不同色卡/噪声/样本量可在评审后统一调整常量并同步本文档与测试。

## 7. 测试覆盖与构建证据

测试仅使用**内存帧**与**可合法使用的公开数学已知值/自生成色块**，不下载、不复制受限素材，不写项目外文件。

### `tests/ccm/test_ccm_color.c`（`ccm.color_math`）

- sRGB EOTF：0/10/11/128/255 通道、0.04045 断点两侧线性/幂函数分支与端点。
- 固定 sRGB/D65 Lab：白/黑/红/绿/蓝/128 灰已知 Lab 值（容差 0.01）。
- `C*ab` 自检（3,4 → 5）。
- CIEDE2000：Sharma, Wu & Dalal (2005) 20 组已知算例（覆盖色相环绕、G 项、小彩度、大色差），容差 0.0002；同时校验 A/B 对称性与同色 ΔE00=0。
- 当前自检输出：`ccm color math test: 73 checks passed`。

### `tests/ccm/test_ccm_eval.c`（`ccm.evaluation`）

使用内存 RGB24/NV12 source（不依赖 `src/io` 文件源）与自生成 4×3 色卡（含 4 个中性灰块与 8 个彩色块，采样框外填充含 0/255 的哨兵色以验证内缩/边界排除）：

1. **改善**：A 加偏置、B 匹配参考 → 中位数/最差/极差/中性/裁切均与独立期望计算一致，`target_outcome=improved`、副作用 `clean`、`verdict=improved`。
2. **尾部退化代价**：B 中位数仍改善但单个彩色块严重偏离 → 最差块触发 `cost`，`verdict=improved_with_cost`，note 含 `worst_patch`。
3. **反向/变差**：A 匹配参考、B 加偏置 → `target_outcome=worse`、`verdict=worse`。
4. **不变**：A/B 相同退化、以及 A=B=参考 → 所有指标 A=B、`no_significant_change`、副作用 `clean`。
5. **中性退化（有目标改善）**：B 彩块改善但中性块偏色加重 → 中性门限触发 `cost`，`verdict=improved_with_cost`。
6. **中性退化（无目标改善）**：A/B 中位数相同但 B 中性块变差 → `no_significant_change + cost` 经 finalize 判 `worse`（`side_effect_cost_without_target_improvement`）。
7. **裁切**：B 一个色块所有采样像素为 `(255,0,0)` → 裁切比例精确为 `36/432`，触发 `cost`，`verdict=improved_with_cost`。
8. **低于门限的微小变化**：B 每通道 +1 → 中位数/最差值低于门限，无显著变化且副作用 `clean`。
9. **无中性块**：全彩色参考 → `ccm_neutral_de00_max` 无效原因 `no_neutral_patch`，裁切/尾部仍测，改善仍可判 `improved`（副作用 `clean`）。
10. **格子边界/内缩/ROI 偏移**：参考 14×11、ROI 偏移 (5,4) 且 20×16、非整除 4×3 网格 + inset=1，边界哨兵色被排除，A/B 与参考一致 → 全 0；另用参考 W=3/ROI W=5、cols=3、非整除边界 `0,1,3,5` 验证向下取整边界与格内均值（166/90 混合色块）与期望 ΔE00 一致。
11. **预热帧跳过**：源 2 帧，`start_frame=1, warmup_frames=1, frame_count=1`，第 0 帧为全 255 垃圾帧、第 1 帧正常 → 结果与正常计分帧一致。
12. **NV12 输入**：limited + BT.601（Y=140/128 → RGB 144/130）与 full + BT.709（Y=140/128 → RGB 140/128）两臂 NV12 对比 PPM 参考，验证 core 冻结换算、range/matrix 传递及指标一致。
13. **无效/缺失输入**：缺参考段（`missing_reference:color_chart`）、`valid=no`（`invalid_reference:color_chart:<reason>`）、参考未打开（`reference_not_opened:color_chart`）、参考格式 NV12、参考多帧、参考网格无效、ROI 网格无效、缺 `chart` ROI、`chart` 为 guard、`switch_confirmed=no`、A/B 尺寸不匹配、多帧（`unsupported_frame_count:2`）、缺臂源、缺 manifest，以及 `input/out == NULL` 返回 `INVALID_ARG`。
- 当前自检输出：`ccm evaluation test: 643 checks passed`。

### 构建/CTest 记录（CodeBlocks MinGW GCC 8.1.0 + VS 2022 自带 CMake 3.22/Ninja）

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

- Configure/Build：`isp_eval_core` + `isp_eval_ccm` + `isp_eval_contract_test` + `isp_eval_test_ccm_color` + `isp_eval_test_ccm_eval`，C11 无扩展，`-Wall -Wextra -Wpedantic` **零告警**，无 libm/第三方库依赖，静态链接。
- CTest：`1/3 contract_core Passed`、`2/3 ccm.color_math Passed`、`3/3 ccm.evaluation Passed`，100% 通过。

## 8. 联调与样本注意事项（W1/W8/W9/W10）

- **清单**：`[ref.color_chart]` 必须 `valid=yes`、`format=ppm`、`frames=1`，并给出 `chart_cols >= 1`、`chart_rows >= 1`、`chart_inset >= 0`；需满足 `width/chart_cols > 2*chart_inset` 与 `height/chart_rows > 2*chart_inset`（W2 载入器校验，W6 求值器再次防御性校验）。
- **ROI**：必须存在名为 `chart` 的 `primary` ROI，框住臂帧色卡外接框；其尺寸可与参考图不同，但同样要满足每格采样框非空（`floor(W/cols) > 2*inset` 等），否则 `invalid_chart_grid:chart_roi`。ROI 越界/缺 primary 由 pair reader 先拦截为 `invalid_roi:*` / `missing_primary_roi`。
- **参考打开**：CLI 需按清单 `valid=yes` 打开 PPM 参考源并放入 `input.refs[ISP_EVAL_REF_COLOR_CHART]`；参考源应支持 `reset` 后 `next` 返回单帧。`valid=no` 时 CLI 不打开，求值器会返回 `invalid_reference:color_chart:<reason>`。
- **单帧/预热**：`frame_count=1`；`warmup_frames` 可 ≤ `start_frame`，求值器会消费并忽略预热帧后取首个计分帧；`frame_count>1` 目前返回 `UNVERIFIED`（`unsupported_frame_count:<n>`），W9 合成样本的 CCM 案例请用 `frame_count=1, warmup_frames=0`（或 1 帧预热）。
- **指标消费**：`ccm_de00_median` 是唯一 TARGET，其余 4 项为 SIDE_EFFECT；报告/CSV 直接按 `role/unit/direction` 输出即可。`ccm_neutral_de00_max` 可能为 `valid=false`（`no_neutral_patch`），属合法副作用指标无效，不导致整项 `UNVERIFIED`（目标有效且副作用其余项已测）。
- **合成样本**：若要同时展示“改善 + clean”，B 臂应整体更接近参考且不引入新的 0/255 裁切、不使最差色块/中性块显著变差；若要展示 `improved_with_cost`，可在改善主体后制造中性块偏色、裁切或单个离群块；A 与 B 完全相同时应得到 `no_significant_change`。
