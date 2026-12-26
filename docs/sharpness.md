# Sharpness 评估器（`isp_eval_eval_sharpness`）冻结分析定义

本文档冻结 `src/sharpness` 中 `isp_eval_eval_sharpness` 的分析域、指标定义、聚合方式、经验阈值、副作用检查、ROI 选择与适用限制。实现位于 `src/sharpness/sharpness.c`，测试位于 `tests/sharpness/test_sharpness.c`；公共入口原型与模块枚举由公共基线 `9dfd40c` 冻结在 `include/isp_eval/analysis.h` / `include/isp_eval/types.h`（`ISP_EVAL_MODULE_SHARPNESS = 9`），本模块未自行修改任何公共文件，也不保留临时兼容层。入口签名沿用现有分析器（`isp_eval_status fn(const isp_eval_eval_input *, isp_eval_module_result *, isp_eval_error *)`），目标/测试/CTest 命名沿用 `<stream>` 规则替换为 `sharpness`。

> 本文档只描述**项目内部冻结约定**。所有阈值均为**项目经验值，不是行业标准或规范**。本版的 10–90 过渡宽度是空域边缘清晰度指标，**不是标准 MTF / SFR / ISO 12233 测量**，不得在报告或对外表述中称为 MTF。

---

## 1. 输入范围、接口与前置条件

| 项 | 约定 |
|---|---|
| 入口函数 | `isp_eval_status isp_eval_eval_sharpness(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)`（声明见公共头 `include/isp_eval/analysis.h`，公共基线 `9dfd40c`；CLI 通过 `ISP_EVAL_MODULE_STREAMS` 与模块表分派） |
| 库/测试目标 | 静态库 `isp_eval_sharpness`（依赖 `isp_eval_core`，非 Windows 平台链接 `m`）；测试可执行 `isp_eval_test_sharpness`；CTest 名称 `sharpness.analysis` |
| 结果 `module` 字段 | `ISP_EVAL_MODULE_SHARPNESS`（公共枚举值 `9`，`include/isp_eval/types.h`，公共基线 `9dfd40c`）。本模块以该真实枚举初始化 `result.module`，`isp_eval_module_name()` 返回 `"sharpness"`；不再使用本地占位枚举或重复原型声明 |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 仅支持单帧比较：`manifest->frame_count == 1`。其它值 → `UNVERIFIED`，原因 `unsupported_frame_count:<n>`。`warmup_frames > 0` 允许：预热帧由 `pair_reader` 返回后跳过，只分析首个 `is_warmup == false` 计分帧（`frame_index` 必须等于 `manifest->start_frame`） |
| 必需 ROI | ≥1 个 `primary`（清晰黑白过渡边缘区域）；由 `isp_eval_pair_reader_open` 统一校验，缺失/越界 → `UNVERIFIED` 并保留 `err.message`（如 `missing_primary_roi`、`invalid_roi: ...`） |
| 副作用 ROI | `guard`（平坦噪声区）。缺失不阻止目标指标计算，但 `guard_noise_sigma` 无效（`missing_roi:guard`），副作用状态为 `UNMEASURED`；目标改善时会由 core `finalize` 拦为 `UNVERIFIED`（`side_effect_not_measured`） |
| 必需参考 | 无（不依赖任何 `ref.*`） |
| 分析域 | **仅 Y 亮度原始 8-bit 码值（0..255）**，不按 `range` 展开、不做 RGB 转换；A/B 的 `format/width/height/frame_count/range/matrix` 已由 pair reader 校验一致。UV 平面完全不读取 |
| 流式约束 | 仅通过 `isp_eval_pair_reader` 读取到首个计分帧；不保留帧视图、不修改/释放源与像素、不关闭源；只读取 ROI 内的 Y 像素（按各自帧的 `stride[0]` 步进），不读取 ROI 外、行填充或 UV 字节 |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、序列越界、ROI 缺失/越界、源截断/读取失败、非 NV12、多帧、缺有效边/证据）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；仅 API 误用（`input/out == NULL`）与内存分配失败等硬错误返回非 OK 错误码 |

`isp_eval_pair_reader_open` 返回的错误文本（如 `switch_not_confirmed`、`ab_mismatch: ...`、`sequence_out_of_range: ...`、`missing_primary_roi`、`invalid_roi: ...`）会原样写入 `verdict_reason` 与所有指标的 `invalid_reason`。

---

## 2. 指标总表（固定 6 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 含义 | A/B 取值与有效性 |
|---|---|---|---|---|---|---|
| 1 | `edge_width_10_90` | `target` | `lower_is_better` | `px` | 所有 primary ROI 中有效配对边缘的 **10–90% 归一化过渡宽度**均值（按扫描线像素距离计） | `A = width_A`、`B = width_B`，单位为像素；越小越锐。有效条件见 §4.1；否则无效并写清原因 |
| 2 | `edge_contrast` | `side_effect` | `none` | `Y code` | 同一边缘集合上局部平台对比度 `H - L` 的均值（亮平台中位数 − 暗平台中位数） | 有效时 A/B 均为对应臂的平台对比度；用于诊断对比度拉伸/压缩，不单独触发代价 |
| 3 | `edge_overshoot` | `side_effect` | `lower_is_better` | `ratio` | 边缘邻域内**亮侧过冲**相对局部对比度的比例：`max(0, maxY - H) / (H - L)` 的边缘均值 | A/B 均为对应臂的归一化过冲比例；无有效边时无效 |
| 4 | `edge_undershoot` | `side_effect` | `lower_is_better` | `ratio` | 边缘邻域内**暗侧下冲**相对局部对比度的比例：`max(0, L - minY) / (H - L)` 的边缘均值 | A/B 均为对应臂的归一化下冲比例；无有效边时无效 |
| 5 | `primary_clip_fraction` | `side_effect` | `lower_is_better` | `fraction` | 所有 primary ROI 内原始 Y 码值等于 0 或 255 的像素占比 | A/B 各自占比；只要 primary 像素数 >0 即有效（即使没有有效边，仍会计算） |
| 6 | `guard_noise_sigma` | `side_effect` | `lower_is_better` | `Y code` | 所有 guard ROI 内由邻接差估计的**平坦区噪声 sigma**（见 §3.5） | 有 guard 且至少有 1 对相邻像素时有效；否则无效（`missing_roi:guard` 或 `no_guard_noise_samples`） |

约束：`unit` 为 `Y code` 表示原始 8-bit Y 码值单位；`ratio`/`fraction` 为无量纲量；`px` 为图像像素间距。所有有效指标值均为有限 `double`；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告；CSV 只输出绝对差，不输出百分比。

---

## 3. 冻结的流式分析算法

A 为 OFF/基线臂，B 为 ON/候选臂，均为同一场景对齐的单帧 NV12。对每个 `primary` ROI 先统计裁剪像素占比，再分别按**行扫描线（水平方向相邻像素，检测纵向边缘）**和**列扫描线（垂直方向相邻像素，检测横向边缘）**检测与测量边缘；对每个 `guard` ROI 统计邻接差。

### 3.1 边缘事件检测（A/B 各自独立检测）

对长度为 `L` 的一条 ROI 内扫描线（`Y[0..L-1]`，只含 ROI 内像素）：

1. **活跃梯度**：对 `i = 0..L-2`，`g[i] = Y[i+1] - Y[i]`；仅 `|g[i]| > SHARP_GRAD_EPS (0.5)` 的梯度计为活跃（整数 Y 下等价于相邻像素不相等）。
2. **合并为过渡事件**：按索引递增把活跃梯度合并成连续区间 `[s, e]`；若当前活跃索引 `i` 与上一区间末尾 `e` 之间间隔的零梯度数 `i - e - 1 <= SHARP_RUN_MERGE_GAP (2)`，则并入同一事件，**不区分梯度符号**。这使整数舍入导致的浅斜率零梯度间隙、以及紧贴边缘的过冲/下冲振铃（符号翻转但无平台间隔）合并为同一个过渡事件，避免振铃被误当成独立边缘或截断主边缘的平台窗口。
3. **候选过滤（第一遍）**：对每个原始事件，用相邻原始事件界定其两侧平台区域后采样平台中位数（见第 4 步），若两侧平台中位数之差 `< SHARP_MIN_EDGE_CONTRAST (32 Y code)` 则丢弃该候选。这样低对比噪声/小振铃不会截断真实边缘的平台窗口。
4. **平台与窗口（第二遍，使用过滤后事件）**：对有效事件 `k`（过渡事件 `[s, e]`，受影响像素跨度 `[s, e+1]`）：
   - 左平台区域 = `[gap_left, s]`，其中 `gap_left = 0`（首个有效事件）或上一有效事件 `e_prev + 1`；
   - 右平台区域 = `[e+1, gap_right]`，其中 `gap_right = L-1`（最后一个有效事件）或下一有效事件 `s_next`；
   - 左平台中位数 `left_med` 取左平台区域内**紧邻过渡**的最多 `SHARP_PLATEAU_TAIL = 12` 个像素的中位数；右平台中位数 `right_med` 取右平台区域内紧邻过渡的最多 12 个像素的中位数（偶数个样本取中间两值平均）；平台区域不足时使用全部可用像素。
   - 若 `left_med == right_med` 或 `|right_med - left_med| < 32 (Y code)` 则丢弃；方向 `rising = right_med > left_med`（暗→亮为上升边，亮→暗为下降边）。
   - 定义 `L = min(left_med, right_med)`、`H = max(left_med, right_med)`、对比度 `C = H - L`。
5. **归一化 10–50–90% 交点与宽度**：令归一化剖面 `u(x) = (Y(x) - L) / C`。对上升边从 `gap_left` 向 `gap_right` 扫描，对下降边从 `gap_right` 向 `gap_left` 反向扫描（使暗平台 → 亮平台总为递增方向），在相邻样本间对 `u` 线性插值求首次上穿 `0.10`、`0.50`、`0.90` 的位置 `x10`、`x50`、`x90`（以扫描线像素为单位）。要求 `x10 <= x50 <= x90`：
   - **宽度** `width = x90 - x10`（`px`）；理想单像素阶跃宽度为 `0.8 px`（`u` 在 0→1 相邻样本间线性插值得到 `0.9 - 0.1 = 0.8`），线性斜坡跨越 `k` 个像素间隔时宽度为 `0.8k`。
   - **边缘中心** `center = x50`（映射回原始扫描线坐标）用于 A/B 配对。
6. **过冲/下冲**：在过渡两侧紧邻平台采样窗口 `[left_sample_start, right_sample_end]`（左右各最多 12 个平台/过渡像素）内取实际最小、最大 Y 值：
   - `overshoot = max(0, maxY - H) / C`（亮侧超出亮平台的比例）；
   - `undershoot = max(0, L - minY) / C`（暗侧低于暗平台的比例）。
7. 每个有效事件记录 `(center, width, contrast=C, overshoot, undershoot, sign)`；`sign = +1`（暗→亮）或 `-1`（亮→暗）。

### 3.2 A/B 边缘配对与目标池化

- A 臂锚定边缘集合：对同一扫描线，先检测 A 的有效事件集合，再检测 B 的有效事件集合；对每个 A 边缘，在同扫描线、同极性（`sign` 相同）且未匹配的 B 边缘中选择**中心距离最小且 `<= SHARP_EDGE_MATCH_TOL (2.0 px)`** 的一个配对（贪心，确定性）。
- 只有 A 有的边缘记为 `b_failed`；只有 B 有的边缘被忽略（因此 B 新增/拉对比产生的边缘不能进入目标集合）。
- **有效性（保守，缺证据不判提升）**：
  - A 有效边缘总数 `a_edges == 0` → 目标指标无效，原因 `no_valid_edges`；
  - 任意 A 边缘找不到 B 配对（`b_failed > 0`）→ 目标指标无效，原因 `b_edge_transition_lost`（B 严重模糊/抹平/几何错位时不判改善，转 `UNVERIFIED`）；
  - 配对边缘数 `paired_edges < SHARP_MIN_EDGES (4)` → 目标指标无效，原因 `insufficient_valid_edges`；
  - 否则目标及边缘类指标有效，所有配对边缘**等权平均**。
- 配对边缘统计量：
  - `edge_width_10_90(A/B) = mean(width_A/B)`；
  - `edge_contrast(A/B) = mean(C_A/B)`；
  - `edge_overshoot(A/B) = mean(overshoot_A/B)`；
  - `edge_undershoot(A/B) = mean(undershoot_A/B)`。
- 多 primary ROI：所有 ROI 的行/列扫描线检测到的配对边缘统一等权平均（等价于每条有效扫描线边缘权重相同）；多个边缘在同一条扫描线上分别测量、分别配对。

### 3.3 对比度归一化与防“拉对比冒充锐化”

- 宽度计算使用**每臂自己的局部平台 `L/H` 归一化**，因此对同一线性过渡只做线性增益（不裁剪、平台不变）时，`u(x)` 完全不变，`10–90` 宽度保持不变；单纯提高对比度不会减小 `edge_width_10_90`。
- 但如果增益导致平台裁剪/平台中位数偏移，宽度可能出现表观下降；此时 `primary_clip_fraction` 会触发剪切代价，并且 §4.3 的 `contrast_inflation` 防误判会把原本的 `IMPROVED` 覆盖为 `UNVERIFIED`（原因 `anti_misjudgment:contrast_inflation`），不会输出 `improved` / `improved_with_cost`。
- `edge_contrast` 与 `edge_width_10_90` 联合报告，便于识别“对比度变化而非锐度变化”。

### 3.4 裁剪像素占比（`primary_clip_fraction`）

- 对每个 primary ROI 的每个像素（原始 Y 码值），若 `Y == 0` 或 `Y == 255` 计为裁剪像素；两臂分别计数，分母为所有 primary ROI 像素总数（A/B 相同）。只统计 primary ROI，不含 ROI 外像素、padding 或 UV；`limited` 标称范围 16..235 不单独视为裁剪（码值在 0/255 处才是硬裁剪；超出台阶的有限幅过冲由 `edge_overshoot/edge_undershoot` 相对局部平台衡量）。
- 分母为 0（理论上不会出现，pair reader 已保证 primary ROI 非空）时指标无效 `no_primary_pixels`。

### 3.5 平坦区噪声估计（`guard_noise_sigma`）

- 对每个 guard ROI 内所有**水平相邻对** `(x,y)-(x+1,y)` 与**垂直相邻对** `(x,y)-(x,y+1)` 累加差平方：
  ```
  sigma_arm = sqrt( Σ_pairs (Y(p2) - Y(p1))^2 / (2 · N_pairs) )
  ```
  对独立同分布平场噪声（方差 `σ²`），相邻差方差为 `2σ²`，因此该式是逐像素噪声标准差 `σ` 的一致估计；单位 `Y code`。
- 只使用 ROI 内相邻对；1×1 的 guard ROI 或多 ROI 总面积但没有任何相邻对时，`N_pairs == 0`，指标无效 `no_guard_noise_samples`。
- 若缺失全部 guard ROI，指标无效 `missing_roi:guard`。

---

## 4. 判定规则、副作用代价与防误判

### 4.1 目标判定（仅看 `edge_width_10_90`）

仅当边缘证据有效（`a_edges > 0 && b_failed == 0 && paired_edges >= 4`）时计算目标结论：

```
if width_A <= 0.05 (SHARP_WIDTH_ZERO_EPS):        # 退化零宽度基线保护
    if width_B - width_A >= 0.20: base = WORSE
    else:                         base = NO_SIGNIFICANT_CHANGE
else:
    gain = width_A - width_B
    loss = width_B - width_A
    if gain >= 0.20 (px) and gain / width_A >= 0.10: base = IMPROVED
    elif loss >= 0.20 (px) and loss / width_A >= 0.10: base = WORSE
    else:                                           base = NO_SIGNIFICANT_CHANGE
```

- 改善必须同时满足绝对变化 `>= 0.20 px` 和相对变化 `>= 10%`（相对基数为 A 的宽度）；退化同理。
- 没有有效边/证据（`no_valid_edges`、`insufficient_valid_edges`、`b_edge_transition_lost`）时，目标指标全部无效，`target_outcome` 保持 `INCONCLUSIVE`，结果 `UNVERIFIED`，原因即上述 token；**绝不判提升**。
- 目标结论仍由 core `isp_eval_module_result_finalize` 按契约表与副作用状态合成最终 `verdict`。

### 4.2 副作用代价（四类联合检查，任一触发 → `COST`）

全部为项目经验阈值（见 §5）：

| 检查 | 触发条件 | 说明 |
|---|---|---|
| 亮侧过冲 `overshoot_cost` | 边缘有效 且 `edge_overshoot(B) >= 0.08` 且 `edge_overshoot(B) - edge_overshoot(A) >= 0.02` | B 相对局部亮平台出现过冲，且比 A 增量明显；归一化到局部对比度，抗线性对比度拉伸 |
| 暗侧下冲 `undershoot_cost` | 边缘有效 且 `edge_undershoot(B) >= 0.08` 且 `edge_undershoot(B) - edge_undershoot(A) >= 0.02` | B 相对局部暗平台出现下冲，且比 A 增量明显 |
| 噪声放大 `noise_cost` | guard 噪声有效，且：<br>① `noise_A <= 0.5` 时 `noise_B - noise_A >= 1.5`；或<br>② `noise_A > 0.5` 时 `noise_B - noise_A >= 1.0` 且 `(noise_B - noise_A) / noise_A >= 0.25` | 零基线保护：A 近乎无噪声时只看绝对增量；否则要求同时满足绝对增量 `>= 1.0 Y code` 与相对放大 `>= 25%` |
| 剪切 `clip_cost` | `primary_clip_fraction(B) >= 0.001`（0.1%）且 `clip(B) - clip(A) >= 0.0005`（0.05 个百分点） | 相对 A 新增的硬裁剪像素占 primary ROI 比例超阈值；A 本身的既有裁剪不重复算作 B 的增量 |

`any_cost = overshoot_cost || undershoot_cost || noise_cost || clip_cost`。

### 4.3 防误判规则

1. **无有效边/证据不判提升**：`no_valid_edges` / `insufficient_valid_edges` / `b_edge_transition_lost` 均使目标指标无效 → `UNVERIFIED`（即使噪声或裁剪测出无代价）。
2. **对比度膨胀防误判**：若目标基础结论为 `IMPROVED`，且 `edge_contrast` 同时满足 `C_B - C_A >= 12 Y code` 且 `(C_B - C_A) / C_A >= 25%`，则调用 `isp_eval_module_result_set_unverified(out, "anti_misjudgment:contrast_inflation")` 将目标覆盖为 `INCONCLUSIVE`，最终为 `UNVERIFIED`（保留副作用 `COST` 记录，如存在）。该规则用于防止裁剪/对比度拉伸造成的表观宽度下降被当作锐化。
3. **零基线保护**：宽度退化到 `<= 0.05 px` 时绝不报改善（只看是否显著变宽判 `WORSE`）；噪声零基线用绝对增量门限（§4.2）。
4. **副作用未测不算 clean**：缺 guard 或无相邻对 → `guard_noise_sigma` 无效且副作用 `UNMEASURED`；目标若为 `IMPROVED`，core `finalize` 输出 `UNVERIFIED`（`side_effect_not_measured`），绝不输出 `improved`。若边无效且无代价，副作用也为 `UNMEASURED`（边缘振铃/裁剪未评估，注明原因）；若已有噪声/裁剪代价则仍为 `COST`。
5. **A 与自身对照**：同一输入两臂 → 宽度/对比度/过冲/下冲/噪声/裁剪均相等 → `NO_SIGNIFICANT_CHANGE`，副作用 `CLEAN`（除非 A 本身已有基线裁剪/噪声放大…不会触发相对增量），绝不判改善。

### 4.4 副作用状态与 note

1. `any_cost == true` → `ISP_EVAL_SIDE_EFFECT_COST`；note 以 `cost:` 开头，列出所有触发项及数值/阈值（如 `overshoot=0.119(A=0.000)>=0.08`、`undershoot=...`、`noise=2.58->5.16`、`clip=0.5000(A=0.0000)>=0.0010`）；若边缘无效或噪声无效同时注明 `edges_unmeasured:<reason>` / `noise_unmeasured:<reason>`。
2. 否则，缺 guard → `UNMEASURED`，note 以 `unmeasured: missing_roi:guard; noise amplification not assessed`。
3. 否则，guard 无相邻对 → `UNMEASURED`，note 说明无相邻像素对。
4. 否则，边缘无效 → `UNMEASURED`，note 说明边缘振铃/裁剪未评估及原因（guard 噪声已检查）。
5. 否则 → `CLEAN`，note 以 `clean:` 开头，列出 `edges`、宽度 A→B、对比度 A→B、过冲/下冲 A→B（阈值 `<0.08`）、噪声 A→B（`<+25%`）、裁剪 A→B（`<0.1%`）。

---

## 5. 阈值清单（项目经验值，不是标准）

以下常量冻结于 `src/sharpness/sharpness.c` 顶部并在本文档登记。均为轻量工程经验门限，用于自检/对比，**不是行业标准、不是真机画质验收规范**；调整必须同步修改实现、文档与测试，并由集成方确认。

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `SHARP_GRAD_EPS` | `0.5` | Y code/px | 梯度被视为活跃的门限（整数 Y 下等价于相邻像素不相等） |
| `SHARP_RUN_MERGE_GAP` | `2` | 梯度采样数 | 过渡事件内允许并入同一事件的零梯度间隙（抗整数舍入浅斜率与紧邻振铃） |
| `SHARP_MIN_EDGE_CONTRAST` | `32.0` | Y code | 有效边缘的最小局部平台对比度 `H - L` |
| `SHARP_MIN_EDGES` | `4` | 条配对扫描线边缘 | 目标指标有效所需的最小配对边缘数 |
| `SHARP_PLATEAU_TAIL` | `12` | 像素 | 每侧平台中位数最多采样像素数；同时界定过冲/下冲扫描窗口 |
| `SHARP_EDGE_MATCH_TOL` | `2.0` | px | A/B 配对允许的最大边缘中心距离 |
| `SHARP_WIDTH_ABS_MIN` | `0.20` | px | 目标显著变化（改善/退化共用）的最小绝对宽度差 |
| `SHARP_WIDTH_REL_MIN` | `0.10` | ratio | 目标显著变化的最小相对宽度差（10% of A） |
| `SHARP_WIDTH_ZERO_EPS` | `0.05` | px | A 宽度视为退化零基线的上限 |
| `SHARP_CONTRAST_INFLATE_ABS` | `12.0` | Y code | 对比度膨胀防误判的最小绝对增量 |
| `SHARP_CONTRAST_INFLATE_RATIO` | `0.25` | ratio | 对比度膨胀防误判的最小相对增量（25%） |
| `SHARP_RING_RATIO_MAX` | `0.08` | ratio | B 过冲/下冲占局部对比度的代价门限（达到或超过触发） |
| `SHARP_RING_DELTA_MIN` | `0.02` | ratio | 触发振铃代价所需的 `B - A` 增量门限 |
| `SHARP_NOISE_ZERO_BASE` | `0.5` | Y code | A 噪声视为零基线的上限 |
| `SHARP_NOISE_ZERO_ABS` | `1.5` | Y code | A 噪声为零基线时 B - A 噪声代价绝对门限 |
| `SHARP_NOISE_ABS_MIN` | `1.0` | Y code | A 噪声非零时的最小绝对噪声增量 |
| `SHARP_NOISE_REL_MAX` | `0.25` | ratio | A 噪声非零时的最小相对噪声放大（25%） |
| `SHARP_CLIP_FRAC_MAX` | `0.001` | fraction | B 裁剪像素占比门限（0.1% of primary pixels） |
| `SHARP_CLIP_DELTA_MIN` | `0.0005` | fraction | 触发裁剪代价所需的 `B - A` 占比增量（0.05 个百分点） |

---

## 6. ROI 选择指南

### 6.1 Primary ROI（目标清晰度区域）

- **内容**：放置清晰的黑白/高对比**阶跃边缘**（暗→亮或亮→暗均可；纵向或横向均可；本版按 ROI 内行/列扫描线方向测量）。场景需在 A/B 两臂同帧对齐（同一场景经外部 ISP 得到的 OFF/ON）。
- **平台**：每条过渡两侧应有足够平坦的平台，推荐每侧至少 `12 px`（与 `SHARP_PLATEAU_TAIL` 一致），至少也应保证有效平台存在；若同一扫描线上有多条边缘，边缘之间的平台建议 ≥12 px（硬性下限：过渡之间应有 >2 个零梯度，即平台像素 ≥4，否则会被 `SHARP_RUN_MERGE_GAP` 合并为同一事件）。
- **对比度**：黑白平台差建议远高于 `32 Y code`（如 limited 16..235 或 full 0..255 的高对比目标），避免平台对比度不足被当作无效边；避免把平坦噪声区或缓慢渐变区作为 primary（会得到 `no_valid_edges`）。
- **边缘数量**：每条扫描线检测到的边缘是一条样本，全部有效配对边缘等权平均。建议 ROI 垂直于边缘方向的长度（例如垂直边缘的 ROI 高度）≥8 px，使配对边缘数 comfortably `>=4`；短于 4 条扫描线的单边缘 ROI 可能得到 `insufficient_valid_edges`。
- **边界**：ROI 应尽量位于帧内部，给边缘两侧留平台；本实现不读取 ROI 外像素，边缘紧贴 ROI 边界且缺少平台时会被跳过或不可测；`stride_y > width` 的行填充、ROI 外有效像素、UV 平面均不影响结果（测试已验证）。
- **多 ROI**：允许配置多个 primary ROI（如多条不同位置/极性的边缘），指标按配对边缘数等权池化；但请保持各 ROI 内平台干净。
- **同场景一致性**：A/B 必须来自同一光源/场景/帧对齐；若锐化伴随几何位移 > `2 px`，边缘配对会失败（`b_edge_transition_lost`）。

### 6.2 Guard ROI（副作用平坦噪声区）

- 放置**平坦、低纹理、无强边缘**的区域（如均匀灰卡/散焦平场），用于测锐化是否放大噪声；避免把文字、细线、边缘放入 guard，否则空间纹理本身会抬高邻接差噪声估计。
- 推荐尺寸至少 `4×4`（更大更好；越大噪声估计越稳定）；至少需要 1 对相邻像素，1×1 ROI 会使 `guard_noise_sigma` 无效并令副作用 `UNMEASURED`。
- 背景亮度避免接近 0/255，以免噪声被硬裁剪压缩；建议基数在中间范围（如 100–150）。
- 若 guard 不含噪声（A/B 都恒定），`sigma` 仍为有效值 0；B 引入噪声会走零基线绝对门限被判 `COST`。
- 缺少 guard 时模块仍可测目标，但副作用 `UNMEASURED`，目标改善会被 core 拦为 `UNVERIFIED`（不会输出“全面改善”）。

---

## 7. 适用限制（务必与结果一起解读）

1. **不是标准 MTF/SFR**：本版没有斜边 ESF/LSF 拟合、没有频率响应/MTF50/MTF10 计算，也不遵循 ISO 12233 等标准；`edge_width_10_90` 只是空域归一化过渡宽度（单位 `px`），仅用于同一场景 OFF/ON 相对比较。报告与对外表述不得称为 MTF 或标准清晰度分数。
2. **仅行/列扫描线方向**：只沿 ROI 内水平行和垂直列扫描；斜边/曲线边缘会按 x 或 y 方向投影测量（斜边在行、列扫描上会被重复计入并各自按投影宽度平均），不计算法向宽度；强纹理/多条相邻边缘会互相干扰。
3. **依赖清晰平台与整数平台中位数**：平台对比度 <32 Y code、ROI 过小、边缘紧贴无平台边界、或纹理边缘导致平台中位数不稳时，边缘可能被丢弃（`no_valid_edges` / `insufficient_valid_edges`）而不是给出猜测值。平台窗口每侧最多取邻近 12 px，若振铃/模糊展宽超过窗口或平台很短，中位数与过冲/下冲测量会受影响。
4. **配对严格**：A 锚定边缘；B 丢失任意一条 A 边缘即判 `b_edge_transition_lost`（保守 `UNVERIFIED`，不判改善）；B 新增的边缘不计入。A/B 几何位移超过 `2 px` 或 ROI 坐标未对齐会导致配对失败。
5. **对比度/色调交互**：宽度按每臂局部平台中位数归一化，纯线性对比度拉伸（无裁剪）不改变宽度；但非线性色调曲线、裁剪、强过冲改变平台中位数时会改变测得宽度。已用 `contrast_inflation` 防误判与 `clip_cost` 联合拦截，但真实 ISP 若同时做强对比度/色调调整，需把 `edge_contrast` 与 `primary_clip_fraction` 一起看，不能把全部宽度变化都归因于锐化。振铃代价基于归一化比例与 B-A 增量；若 A 基线本身已有较强振铃且 B 不变，不会触发增量代价（但指标数值仍如实报告）。
6. **裁剪定义限于硬裁剪 0/255**：`limited` 标称 16..235 之外的码值不单独算裁剪；有限幅的过冲/下冲由 `edge_overshoot/edge_undershoot` 相对局部平台反映。
7. **噪声估计仅空域、仅平坦区**：`guard_noise_sigma` 由邻接差估计（假设 guard 平坦、噪声近似空间独立）；guard 内纹理/边缘/亮度梯度会抬高估计值；不测时域噪声、色度噪声或频率相关噪声；噪声放大门限对 A 噪声很小时走绝对门限，对高噪声依赖 25% 相对门限。
8. **仅单帧**：本版不支持多帧序列（`frame_count != 1` → `UNVERIFIED`），不做时域去噪记忆/帧间一致性评估；预热帧仅跳过不分析。
9. **公共基线依赖**：入口原型与 `ISP_EVAL_MODULE_SHARPNESS = 9` 由公共基线 `9dfd40c` 冻结；本模块直接编译于该公共头（无本地兼容层）。若未来公共枚举/原型变更，由公共接口维护者统一升级并同步本模块少量引用（`ISP_EVAL_MODULE_SHARPNESS` 与函数原型）。
10. **阈值经验性**：所有门限为项目合成自检与轻量工程经验值，未在真机全场景标定；真机数据上复核/调整阈值必须同步更新本文档与测试。

---

## 8. 测试覆盖、接口集成与自测复现

### 8.1 自测覆盖（`tests/sharpness/test_sharpness.c`）

测试完全用**内存 NV12 源**（实现 `isp_eval_source_ops`，支持自定义 `stride_y/stride_uv`、多帧预热、行填充哨兵、UV 填垃圾、故障注入），不依赖 `src/io` / 文件源，不写项目外文件。CTest 名 `sharpness.analysis`。当前测试共 **327 项断言检查全部通过**，覆盖：

- **改善且副作用 clean**：A 8 间隔线性斜坡（宽度 6.4 px）→ B 1 间隔阶跃（0.8 px），guard 同噪声 → `improved` / `clean`，并核对宽度、对比度、过冲/下冲、裁剪、噪声数值与单位/方向/角色。
- **无变化**：A/B 完全相同 → `no_significant_change` / `clean`；**纯对比度拉伸**（1.5×，无裁剪：宽度 4.0→4.0，contrast 100→150；暗→亮与亮→暗两种极性均验证）→ `no_significant_change`，不判改善；**裁剪的对比度拉伸**（3×，平台夹到 0）→ 触发 `COST` 且被 `anti_misjudgment:contrast_inflation` 覆盖为 `unverified`，不判改善。
- **`synthetic_sharpness_sidefx` ROI 几何回归**：复刻 edbd6a0 样本 primary ROI（宽 16px）：A 为 4px 低平台 72 + 8px 斜坡（79..177）+ 4px 高平台 184，B 为 8px 低平台 72 + 8px 高侧全部 220，guard 为衰减/±7 噪声；断言宽度 6.4→0.8、平台对比 112→148、过冲/下冲 0、guard 噪声 0→>1.5、`side_effect=cost`，目标被 `anti_misjudgment:contrast_inflation` 覆盖为 `unverified`，绝不判 `improved`/`improved_with_cost`（详见 §8.4）。
- **退化**：A 0.8 px → B 8.0 px 模糊 → `worse` / `target_outcome_worse`。
- **锐化过度有代价**：
  - A 4.0 px 斜坡 → B 5 点 unsharp mask（宽度 3.44 px，亮过冲与暗下冲约 0.119 对比度）→ 目标 `improved` + 副作用 `COST` → `improved_with_cost`；note 含 overshoot 与 undershoot；
  - 边缘不变、guard 噪声 2× → `no_significant_change + cost` → `worse`（`side_effect_cost_without_target_improvement`）；噪声零基线（A 平场、B 加噪）→ `worse`；
  - 边缘略变锐 + guard 噪声 2× → `improved_with_cost`；
  - B 亮平台夹到 255（clip_fraction≈0.5，无过冲）→ `improved_with_cost`，note 含 clip。
- **平面无效/缺证据**：A/B 全平坦 → `no_valid_edges` / `unverified`；A 平 B 有强边（B-only 边不入集）→ `no_valid_edges` / `unverified`；primary 仅噪声 → `no_valid_edges`；2×2 primary 只有 2 条配对边 → `insufficient_valid_edges`；B 抹平 A 的边缘 → `b_edge_transition_lost` / `unverified`；1×1 primary → `no_valid_edges`。
- **明暗方向与扫描方向**：暗→亮、亮→暗两种极性的宽度逐一相等且均可 `improved`；横向边缘（列扫描）与纵向边缘（行扫描）结果一致；单行双边缘（一升一降）正确配对并按边缘等权池化（4.8→3.2 px）。
- **边界与 padding stride**：A/B 使用不同 `stride_y/stride_uv`（64/64 vs 56/60）且行填充与 ROI 外有效像素填 0/255 哨兵时，宽度/噪声/裁剪与紧凑 stride 参考逐位一致；帧右下角 8×8 ROI 的边缘测量正确；1×1 guard → `no_guard_noise_samples`；缺 guard → `side_effect_not_measured`；缺 primary → `missing_primary_roi`。
- **失效与契约路径**：`switch_confirmed=no`、RGB24 `unsupported_format`、多帧 `unsupported_frame_count`、源截断 `source_eof_before_expected_frame`、注入读取错误、A/B 尺寸不匹配 `ab_mismatch`、缺 manifest `missing_manifest`、`input/out == NULL` 硬错误；`warmup_frames=1` 时跳过垃圾预热帧只用计分帧得到 `improved`；结果 `module == ISP_EVAL_MODULE_SHARPNESS`、`isp_eval_module_name() == "sharpness"` 且非 `UNKNOWN`、指标数 6 与元数据方向/单位/角色断言。

### 8.2 本机自测构建与运行

合入公共基线 `9dfd40c` 后，顶层 `CMakeLists.txt` 通过 `ISP_EVAL_MODULE_STREAMS` 自动发现已存在的 `src/sharpness` 与 `tests/sharpness`，因此可直接用真实公共头的仓库完整构建验证（本机工具链 CodeBlocks MinGW-w64 GCC 8.1.0 + VS 2022 自带 CMake/Ninja + CTest，C11 严格标准 `CMAKE_C_EXTENSIONS OFF` 即 `-std=c11`、`-Wall -Wextra -Wpedantic`）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Clean
# 或在项目内独立 build 目录：
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -BuildDir build/sharpness-next -Clean
# CTest 包含 sharpness.analysis；也可直接运行：
.\build\dev\tests\sharpness\isp_eval_test_sharpness.exe
# 输出：sharpness tests: 298 checks passed
```

本机在 `edbd6a0` 基线上完整仓库构建（`build/repro-edbd6a0`）Configure/Build 零告警，CTest **87/87 通过**（含 `contract_core`、`contract_next_modules`、`cli.next_modules`、`sharpness.analysis`、`synth_detail.*` 及既有模块/QA 全部用例）；直接运行 `isp_eval_test_sharpness.exe` 输出 `sharpness tests: 327 checks passed`。另用真实文件做 CLI 联调：在 `build/repro-detail` 用 `isp_eval_synth_detail --out` 生成 15 例，对 `synthetic_sharpness`（`improved`/clean）、`synthetic_sharpness_nochange`（`no_significant_change`/clean）、`synthetic_sharpness_sidefx`（`unverified` / `anti_misjudgment:contrast_inflation` / `cost: noise=0.00->3.93`）均以真实 `isp_eval run` 退出码 0 写出完整报告（详见 §8.4）。构建与临时产物均在 `build/` 下且被 `.gitignore` 忽略，不提交。

> 本模块独占文件只有：`src/sharpness/CMakeLists.txt`、`src/sharpness/sharpness.c`、`tests/sharpness/CMakeLists.txt`、`tests/sharpness/test_sharpness.c`、`docs/sharpness.md`。公共基线 `9dfd40c` 由本分支合并引入（commit 保留原属主与文件内容，本模块未修改其中任何公共文件）；未修改其它模块目录或私有文件。

### 8.3 公共基线 `9dfd40c` 的集成状态

合入公共基线 `9dfd40c` 后本模块已可直接被仓库完整构建与 CLI 发现，无需再改公共层：

1. 顶层 `CMakeLists.txt` 已用 `ISP_EVAL_MODULE_STREAMS` 自动把存在的 `src/sharpness`、`tests/sharpness` 加入 `ISP_EVAL_SUBDIRS`；本模块自带的两份目录级 `CMakeLists.txt` 链接 `isp_eval_core`、启用 `isp_eval_enable_warnings`、注册 CTest `sharpness.analysis`，目标名 `isp_eval_sharpness` / `isp_eval_test_sharpness` 与公共约定一致。
2. 公共头 `include/isp_eval/analysis.h` 已声明 `isp_eval_eval_sharpness`，`include/isp_eval/types.h` 已冻结 `ISP_EVAL_MODULE_SHARPNESS = 9`，`src/core/types.c` 已把 token `"sharpness"` 与枚举互转；`src/cli/cli_main.c` 模块表已把 `ISP_EVAL_MODULE_SHARPNESS` 分派到 `isp_eval_eval_sharpness` 并链接 `isp_eval_sharpness`。模块实现直接 `#include "isp_eval/analysis.h"`，无本地兼容头/占位宏。
3. 提交的独占文件清单：`src/sharpness/CMakeLists.txt`、`src/sharpness/sharpness.c`、`tests/sharpness/CMakeLists.txt`、`tests/sharpness/test_sharpness.c`、`docs/sharpness.md`（最初的本地占位头 `src/sharpness/sharpness.h` 已在合入真实公共头后删除，不保留临时兼容层）。

### 8.4 历史记录：`synthetic_sharpness_sidefx` 复现与结论（样本 ROI 对齐问题，已关闭）

> **历史状态说明**：本节保留早期基线上旧夹具的 ROI 污染诊断与修正建议用于追溯；后续 `tools/synth_detail` 夹具已按下方第 2 条“窄边过冲”方案修正，当前真实 CLI 对三个 sharpness 样本的结果见 [`synth_detail.md`](synth_detail.md) §4.3（`synthetic_sharpness_sidefx` 为 `improved_with_cost`/`cost`，而非本节记录的旧输出 `unverified`）。以下命令、数值与建议仅代表当时复现阶段。

在 `edbd6a0` 基线上按真实 CLI 复现（生成物与报告只写入 `build/repro-detail/`、`build/repro-fix/`，均为 gitignored）：

```powershell
.\build\repro-edbd6a0\tools\synth_detail\isp_eval_synth_detail.exe --out build\repro-detail
.\build\repro-edbd6a0\src\cli\isp_eval.exe run --manifest build\repro-detail\synthetic_sharpness_sidefx\manifest.ini --out build\repro-detail\synthetic_sharpness_sidefx_report
```

实际结果与任务描述一致：`verdict: unverified`、`verdict_reason: anti_misjudgment:contrast_inflation`、`side_effect: cost`、`side_effect_note: cost: noise=0.00->3.93`；指标 `edge_width_10_90` 6.4→0.8、`edge_contrast` 112→148、`edge_overshoot` 0→0、`edge_undershoot` 0→0、`primary_clip_fraction` 0→0、`guard_noise_sigma` 0→3.92953。同批 `synthetic_sharpness` 为 `improved`/clean（宽度 6.4→0.8、对比 112→112），`synthetic_sharpness_nochange` 为 `no_significant_change`/clean。

**像素剖面与平台宽度**（单帧 96×64，primary `edge`=(40,8,16,48) 即 x=40..55，guard `flat`=(56,8,32,48) 即 x=56..87；取 y=16，其余行相同结构）：

| 区域 | x 坐标 | A 臂 Y 码值 | B 臂 Y 码值 |
|---|---|---|---|
| primary 左半 | 40..43（A）/ 40..47（B） | 72,72,72,72 | 72×8 |
| primary 过渡 | 44..51 | 79,93,107,121,135,149,163,177 | 48..55 全为 220（8px 过冲平顶） |
| primary 右半 | 52..55（A）/ 48..55（B） | 184×4 | 220×8 |
| guard 前段 | 56..63 | 184×8 | 216,212,208,204,200,196,192,188（衰减） |
| guard 噪声段 | 64..87 | 184×24 | 184±7 哈希噪声 |

**取样定义核对**：本模块平台中位数只取**同一 primary ROI 内**过渡两侧最多 12 个相邻像素（`SHARP_PLATEAU_TAIL=12`，不读取 ROI 外）；A 在 ROI 内低/高平台各只有 4px，B 在 ROI 内左侧为 8px 低平台 72、右侧 8px 全部为 220 过冲，**B 的 primary ROI 内没有任何稳态高平台 184**（稳态 184 只出现在 x≥64，位于 primary ROI 之外；x=56..63 是 guard 内的衰减拖尾）。因此：

- A 的 ROI 内平台对比 = 184−72 = 112；B 的 ROI 内平台对比 = 220−72 = 148（Δ=+36，32.1%）；ROI 内过冲/下冲是相对 ROI 内平台 220/72 定义，故均为 0——这不是平台估计器把“ROI 内可取的稳态 184”误算成了局部过冲：ROI 内 8 个亮侧像素全为 220，即使采样整个 ROI 内平台区域中位数仍是 220；不读取 ROI 外就无法看到稳态 184。
- `edge_contrast` 在 ROI 内确实上升 36 码值（≥12 Y 且 ≥25% 相对），触发 `anti_misjudgment:contrast_inflation` 转 `unverified`，同时 guard 检测到噪声放大 `cost`（0→3.93）。该样本的目标区不满足 §6.1 的 ROI 选择前提（两侧需有平坦稳态平台，推荐 ≥12px；B 高侧 8px 全被过冲占据、A 高平台仅 4px），属于**夹具 ROI 与模块平台定义不对齐（样本污染）**，而非可通过阈值调整修复的误判。
- 结论（基于旧夹具）：保留现有规则（`anti_misjudgment:contrast_inflation` 与 guard 噪声代价均不改阈值、不按用例名特判），当时未修改 `tools/synth_detail/` 夹具；旧夹具的正确输出是 `unverified`+`cost`，不应放行成 `improved_with_cost`。该旧诊断/建议已按上文历史状态关闭。

**样本修正建议（历史记录；后续夹具已按第 2 条落实；以下数值为当时在 `build/repro-fix/` 临时副本上的真实 CLI 验证）**：

1. **最小修正（保留原宽度 6.4→0.8 与对比 112→112，推荐）**：在 `synth_detail_render.c` 的 sharpness sidefx 分支中，让 B 的 primary 高侧保持稳态 184（x=48..55 改为 184），把过冲/衰减/噪声放入 guard（如 x=56=220 起衰减或保留现有 x=56..63 过冲/衰减、x=64..87 ±7 噪声）；这样 primary 对比保持 112、宽度 6.4→0.8，guard 噪声仍触发 `noise` cost。临时副本 `build/repro-fix/varA_clean_primary` 实测：CLI exit 0，`verdict: improved_with_cost`、`verdict_reason: target_improved_with_side_effect_cost`、`side_effect_note: cost: noise=0.00->3.93`、宽度 6.4→0.8、对比 112→112、过冲/下冲 0。
2. **若必须在 primary ROI 内体现过冲**：让过冲为紧贴边缘的窄光晕并保留足够稳态高平台，例如 B 仅 x=48=220、x=49..55=184（7px 稳态 184），guard 保持原衰减/噪声。临时副本 `build/repro-fix/varB_narrow_halo` 实测：CLI exit 0，`verdict: improved_with_cost`、`side_effect_note: cost: overshoot=0.321(A=0.000)>=0.08 noise=0.00->3.93`、`edge_overshoot` 0→0.321429、对比 112→112，但 `edge_width_10_90` 变为 6.4→0.605405（过冲会改变 10–90 交点；采用此方案需同步把样本文档中的 B 宽度预期从 0.8 更新为约 0.605）。不建议把 8px 平顶过冲铺满 ROI 亮半区后再在 ROI 外放稳态 184。
3. 若选择加宽 primary ROI 来包含稳态 184：需同时把衰减/噪声段移出 primary 或保证不引入对比度 ≥32 的额外衰减“边”（本样本 220→184=36≥32 会被检测成第二条有效边），并同步更新样本预期数值与 `docs/synth_detail.md`。

---

## 9. 合成样本建议（扩展参考）

当前 `tools/synth_detail` 已提供正例/副作用/无变化三个基础 sharpness 样例；以下为后续扩展案例建议，仍保持 `provenance = synthetic_selfcheck` 的单帧 NV12 约束（例如 64×48 limited BT.709，`frame_count = 1`，`warmup_frames = 0`；primary ROI 如 `[0,0,48,48]`，guard 平坦噪声区如 `[48,0,16,48]`；边缘纵向/横向均可，两侧平台 ≥12 px，黑 32 / 白 220 或 limited 16/235）：

- **正例 `synthetic_sharpness`**：A 边缘斜坡宽约 4–6 px，B 同中心更陡/阶跃（约 0.8–1.6 px）；guard 噪声 A/B 相同。预期 `improved` / `side_effect=clean`。
- **无变化 `synthetic_sharpness_nochange`**：A、B 完全相同。预期 `no_significant_change` / clean。
- **拉对比反例 `synthetic_sharpness_contrast`**：B 对 A 做线性对比度拉伸（如 1.5×，平台不裁剪）。预期 `no_significant_change`（不得 `improved`），`edge_contrast` 明显上升而宽度不变（≈相同）。可选裁剪版本（3×）预期 `unverified`（`anti_misjudgment:contrast_inflation`）且副作用 `cost`。
- **退化反例 `synthetic_sharpness_blur`**：A 清晰、B 模糊加宽（如 0.8→8.0 px）。预期 `worse`。
- **锐化过度反例 `synthetic_sharpness_oversharpen`**：A 中等模糊斜坡，B 强 unsharp mask 产生约 10–20% 对比度的过冲/下冲（平台不裁剪），guard 噪声不变。预期 `improved_with_cost`，note 含 overshoot/undershoot。
- **噪声放大反例 `synthetic_sharpness_noise`**：A/B 边缘相同或 B 略锐，B 的 guard 平坦噪声约为 A 的 2×（如 ±4→±8 或 ±3→±6，基数 128）。预期 `worse`（目标无变化 + cost）或 `improved_with_cost`（目标改善 + cost）。
- **裁剪反例 `synthetic_sharpness_clip`**：B 的亮/暗平台或过冲被硬夹到 255/0（`primary_clip_fraction` ≥0.1% 且高于 A）。预期 `improved_with_cost`（或与目标变化对应的 cost），note 含 clip。
- **无效平面反例 `synthetic_sharpness_flat`**：primary 为平坦灰/仅低噪声（无对比度 ≥32 的边）。预期 `unverified` / `no_valid_edges`，绝不 `improved`。
- **缺证据反例**：缺 guard ROI → 目标改善也被 core 拦为 `unverified` / `side_effect_not_measured`；缺 primary 或 ROI 越界 → `unverified`；B 抹平 A 边缘 → `unverified` / `b_edge_transition_lost`；`switch_confirmed=no`、多帧、非 NV12 等契约反例由 QA 复核。

样本仅用于工具链自检和判定规则回归，不代表真实 ISP 画质，报告必须保留 `provenance=synthetic_selfcheck` 与冻结的 `data_note`。真机样本建议：同源同帧 OFF/ON NV12，primary 选含清晰黑白/高对比边缘且两侧有平坦平台的区域（如标板边、文字粗边、建筑直边），guard 选平坦墙面/灰卡噪声区；ROI 坐标对齐、避免边缘紧贴帧/ROI 边界，按 §6–§7 解读并结合 `edge_contrast`/`primary_clip_fraction`/`guard_noise_sigma` 与 `overshoot/undershoot` 联合判断。

若合成 side-effect 样本要在 primary ROI 内同时体现边缘过冲/下冲（预期 `improved_with_cost`），必须保证过冲只是紧贴边缘的窄光晕、且 ROI 内两侧仍以**稳态平台**为主（推荐每侧 ≥12px，至少让稳态平台占据相邻平台采样像素的多数），不要把宽平顶过冲铺满整个 ROI 平台侧而把稳态平台留在 ROI 外；否则会触发 `anti_misjudgment:contrast_inflation` 转为 `unverified`，详见 §8.4 的数值与修正方案。
