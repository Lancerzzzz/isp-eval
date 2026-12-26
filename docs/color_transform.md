# color_transform 评估器（`isp_eval_eval_color_transform`）冻结分析定义

本文档冻结 `src/color_transform` 中 `isp_eval_eval_color_transform` 的输入约定、目标证据规则、ROI 语义、指标定义、单位、经验阈值、防误判护栏与限制。实现位于 `src/color_transform/color_transform.c`，测试位于 `tests/color_transform/test_color_transform.c`，构建目标 `isp_eval_color_transform` / `isp_eval_test_color_transform`，CTest 名 `color_transform.analysis`。本模块只写入独占路径 `src/color_transform/**`、`tests/color_transform/**`、`docs/color_transform.md`。

> 所有阈值均为**项目内部经验值，不是行业标准或真机验收门限**。本模块是**输出域评估器，不是 ISP**：只读取同源单帧 NV12 输出的 A/B 码值与既有 `ref.full_color` PPM 目标 RGB8 参考，不认证 RAW 内部 R2Y/COLORTRANS 矩阵、寄存器、量程配置或标定；合成结果仅用于工具链路自检，不代表真机画质。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口函数 | `isp_eval_status isp_eval_eval_color_transform(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)`，结果 `module = ISP_EVAL_MODULE_COLOR_TRANSFORM`（清单 token `color_transform`） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）；非 NV12 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got_a=<format>:got_b=<format>` |
| 帧数 | 仅单计分帧：`manifest->frame_count == 1`，否则 `unsupported_frame_count:expected_1:got=<n>` → 全部指标无效 + `UNVERIFIED`。支持 `warmup_frames >= 0`：预热对跳过并校验帧序，只评估唯一计分帧（最低要求 `warmup_frames = 0`） |
| 必需主 ROI | 精确名称 `color_bars` 且 `role = primary`。缺失 → `missing_roi:color_bars`；角色错误 → `roi_role_invalid:color_bars:expected_primary`；像素数 `< 4` → `roi_too_small:color_bars:min_4_pixels`；越界 → `invalid_roi:...` |
| 必需保护 ROI | 精确名称 `range_guard` 且 `role = guard`。缺失/角色错误/过小/越界 → 全部指标无效 + `UNVERIFIED`（原因 `missing_roi:range_guard`、`roi_role_invalid:range_guard:expected_guard`、`roi_too_small:range_guard:...`、`invalid_roi:...`）；**缺保护 ROI 不允许判 `improved`、`no_significant_change` 或 `clean`** |
| 必需目标参考 | 必须有 `valid = yes` 且已打开的 `ref.full_color`：PPM 单帧（`RGB24`, `frame_count = 1`）、与 A/B 臂同宽高。缺失/无效/未打开沿用共享原因：`missing_reference:full_color` / `invalid_reference:full_color:<reason>` / `reference_not_opened:full_color`；格式或帧数不符 → `unsupported_reference:full_color:expected_ppm_single_frame:...`；尺寸不符 → `ab_mismatch:reference_dimensions:...`；读取/帧校验失败 → `reference_read_failed:...` / `invalid_reference_frame:...` / `ab_mismatch:reference_frame:...` |
| 目标内容证据 | 目标必须非退化且含可测彩条/端点：全图目标 luma 范围 `max-min >= 8.0 code8`（否则 `reference_degenerate:full_color:flat_target:...`）；主区 `color_bars` 目标必须有彩度证据：至少 1 个像素通道展宽 `>= 8.0`、平均展宽 `>= 2.0 code8`、彩色像素占比 `>= 1%`（否则 `reference_degenerate:full_color:no_target_chroma_evidence:...`）；`range_guard` 目标必须同时含暗端点（luma `<= 32.0`）、亮端点（luma `>= 223.0`）与中性像素（通道展宽 `<= 4.0`），各自计数 `>= max(1, ceil(0.1% * guard_pixels))`（否则 `guard_evidence_missing:range_guard:no_dark_endpoint|no_bright_endpoint|no_neutral_pixels`） |
| 数值域与色彩换算 | 臂帧正常路径统一通过共享冻结接口 `isp_eval_frame_to_rgb8()` 按帧自带声明 `range`/`matrix`（limited/full、bt601/bt709）转换为 RGB8；目标 PPM 为 full-range RGB8。**不做自由量程归一化、不猜测或重写矩阵、不做自动增益/白平衡/曝光拟合**。帧视图的 `range`/`matrix` 必须与源信息声明一致（否则 `frame_metadata_mismatch:...` → `UNVERIFIED`），A/B 的 `format/width/height/frame_count/range/matrix` 由 pair reader 校验一致 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读取计分帧；一次分配不超过最大 ROI 面积 ×3 字节的转换缓冲并在所有路径释放；不保留帧视图、不修改/释放源或像素、不关闭源；按各帧 `stride_y/stride_uv` 转换 ROI，行 padding 不参与统计 |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、帧元数据错位、序列越界/缺帧、ROI 缺失/越界/过小、非 NV12、多帧、参考缺失/无效/内容退化、读取/转换失败）→ `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；全部 13 项指标无效且带同一原因，副作用 `UNMEASURED`，note `not_measured: <原因>`；仅 API 误用（`out/input == NULL`）与内存/内部故障返回非 OK 错误码 |

ROI 名称 `color_bars` / `range_guard` 与角色按契约固定；额外 ROI 被忽略。

---

## 2. 指标总表（固定 13 项，ID / role / direction / unit 冻结）

通用定义：`out_rgb` 为臂帧经共享换算的 RGB8；`ref_rgb` 为目标 PPM 的 RGB8；`luma = 0.299R + 0.587G + 0.114B`（code8）；`spread = max(R,G,B) - min(R,G,B)`。像素 RGB 误差 `e = (|ΔR|+|ΔG|+|ΔB|)/3`。

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `target_rgb_error` | `target` | `lower_is_better` | `code8` | 主 ROI `color_bars` 内像素 RGB MAE 对目标均值：`(1/N)Σ e`；唯一 `TARGET` 指标 |
| 2 | `primary_rgb_max_error` | `side_effect` | `lower_is_better` | `code8` | 主 ROI 内单像素最大 RGB MAE（最坏色块/通道偏差） |
| 3 | `primary_channel_bias_max` | `side_effect` | `lower_is_better` | `code8` | 主 ROI 三通道平均有符号偏差 `mean(out_c - target_c)` 绝对值的最大者（矩阵/量程偏置） |
| 4 | `primary_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | 主 ROI 相对目标的非预期截断像素百分比（§3.3） |
| 5 | `uv_order_margin` | `side_effect` | `higher_is_better` | `code8` | 主区+保护区中目标彩色像素（通道展宽 `>= 8.0`）上 `mean(MAE_swapped - MAE_normal)`；使用相同声明 range/matrix 仅交换 U/V 输入作诊断反事实；负值表示输出色度顺序相对目标疑似 U/V 互换（§3.4） |
| 6 | `guard_gray_error` | `side_effect` | `lower_is_better` | `code8` | 保护 ROI `range_guard` 全像素 RGB MAE 对目标 |
| 7 | `guard_luma_error` | `side_effect` | `lower_is_better` | `code8` | 保护 ROI 输出 luma 对目标 luma 的平均绝对误差 |
| 8 | `guard_dark_endpoint_error` | `side_effect` | `lower_is_better` | `code8` | 保护 ROI 中目标 luma `<= 32.0` 的暗端点像素上 RGB MAE 对目标均值 |
| 9 | `guard_bright_endpoint_error` | `side_effect` | `lower_is_better` | `code8` | 保护 ROI 中目标 luma `>= 223.0` 的亮端点像素上 RGB MAE 对目标均值 |
| 10 | `guard_black_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | 保护 ROI 中相对目标非预期压黑（任一输出通道为 0 且目标通道 `> 4.0`）像素百分比 |
| 11 | `guard_white_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | 保护 ROI 中相对目标非预期拉白（任一输出通道为 255 且目标通道 `< 251.0`）像素百分比 |
| 12 | `guard_neutral_cast` | `side_effect` | `lower_is_better` | `code8` | 保护 ROI 中目标中性像素（目标通道展宽 `<= 4.0`）上的输出平均通道展宽（中性偏色） |
| 13 | `guard_mean_luma` | `side_effect` | `none` | `code8` | 保护 ROI 输出平均 luma（信息向） |

`code8` = 8-bit 0..255 码值差；`% pixels` = 0..100 像素百分比。所有有效指标为有限 `double`；`delta = b - a` 由 core/报告统一生成，CSV 不输出百分比列。

---

## 3. 冻结算法

### 3.1 目标与 ROI 证据

1. 读取 `ref.full_color` 源信息与唯一帧：必须是 `RGB24`/单帧/与臂帧同宽高，帧校验通过；目标按 RGB24 原样读取。
2. 全图统计目标 luma 最小/最大值；主区统计目标通道展宽和与彩色像素（展宽 `>= 8.0`）计数；保护区统计暗端点、亮端点与中性像素计数。按 §1 证据门槛拒绝平坦/无彩度/缺端点或中性像素的目标。
3. ROI 尺寸/边界按源信息宽高校验；像素数 `< 4` 拒绝。

### 3.2 正常统计

对 A/B 各臂分别用 `isp_eval_frame_to_rgb8()` 按声明 `range`/`matrix` 将 `color_bars` 与 `range_guard` 转为 RGB8 缓冲（按各自 stride，padding 不读取），逐像素对目标计算 RGB MAE、最大像素误差、通道偏差、luma 误差、截断、端点误差与中性展宽；相邻/邻域不跨 ROI。

### 3.3 非预期截断定义

主区截断统计任一通道输出 `<= 0` 且目标 `> 4.0`，或输出 `>= 255` 且目标 `< 251.0`；guard 分别统计压黑（输出 0 且目标 >4）与拉白（输出 255 且目标 <251）像素。目标为真正的黑/白端点且输出匹配时不记截断；只有相对目标“剪掉”才有代价。

### 3.4 U/V 互换诊断（`uv_order_margin`）

对主区与保护区内每个目标彩色像素（目标通道展宽 `>= 8.0`）：

- `MAE_normal` = 正常冻结换算输出与目标的 RGB MAE；
- `MAE_swapped` = 保持同一帧声明 `range`/`matrix` 与同一 Y、只把该像素最近邻色度样点的 U/V 字节对调后代入**同一公式**得到的 RGB 与目标的 RGB MAE（纯诊断反事实，不修改源像素、不改变正常指标）；
- 像素余量 `MAE_swapped - MAE_normal`；两 ROI 汇总为按彩色像素数加权的 `uv_order_margin`。

若输出色度顺序与目标一致，正常误差小、反事实误差大 → 余量为正；若输出 U/V 互换而目标顺序正确，正常误差大、反事实误差接近 0 → 余量为显著负值。目标无彩色像素时证据不足（主区彩度证据已先行拒绝）。

### 3.5 目标变化判定

令 `E_A/E_B` 为 `target_rgb_error`：

```
threshold = max(0.5 code8, 0.05 * E_A)
if E_A - E_B >= threshold: base_outcome = IMPROVED
elif E_B - E_A >= threshold: base_outcome = WORSE
else: base_outcome = NO_SIGNIFICANT_CHANGE
```

A 与 B 完全相同 → 全部指标 A/B 值相同、delta=0、`NO_SIGNIFICANT_CHANGE`。

---

## 4. 副作用代价、防误判与结果生成

### 4.1 代价（`side_effect_status = COST`）触发条件（相对 A 且方向为正）

| 代价项 | 触发条件（项目经验阈值） |
|---|---|
| `guard_gray_error_increase` | `guard_gray_error` 增加 `>= max(0.5, 0.05*A)` |
| `guard_luma_error_increase` | `guard_luma_error` 增加 `>= max(0.5, 0.05*A)` |
| `guard_dark_endpoint_error_increase` | `guard_dark_endpoint_error` 增加 `>= max(1.0, 0.10*A)` |
| `guard_bright_endpoint_error_increase` | `guard_bright_endpoint_error` 增加 `>= max(1.0, 0.10*A)` |
| `guard_black_clip_increase_pp` | `guard_black_clip_pct` 增加 `>= 1.0` 百分点 |
| `guard_white_clip_increase_pp` | `guard_white_clip_pct` 增加 `>= 1.0` 百分点 |
| `guard_neutral_cast_increase` | `guard_neutral_cast` 增加 `>= max(1.5, 0.10*A)` |
| `primary_clip_increase_pp` | `primary_clip_pct` 增加 `>= 1.0` 百分点 |
| `uv_order_margin_drop` | `uv_order_margin` 下降 `>= max(2.0, 0.05*|A|)` |

任一触发 → side effect `COST`，note 以 `side_effect_cost:` 开头列出各项增量/降幅；否则 `CLEAN`，note 以 `range_guard_measured:` 开头列出 guard 误差、端点误差、黑白截断、中性偏色与 UV 余量。

### 4.2 反误判（目标改善但 UV 顺序仍错）

基础 `target_outcome == IMPROVED` 且 `uv_order_margin(B) < -2.0 code8`（输出仍显著表现为 U/V 互换）→ `set_unverified("anti_misjudgment:uv_order_swapped")`，`target_outcome = INCONCLUSIVE`，最终 `UNVERIFIED` 并保留该原因，绝不判干净 `improved`。

其余组合交给 core `finalize`：目标改善 + 代价 → `improved_with_cost`；目标无变化 + 代价 → `worse`（`side_effect_cost_without_target_improvement`）；目标改善 + 无代价 → `improved`；目标变差 → `worse`；无效目标最终 `UNVERIFIED`。

**防误判说明**：

- **U/V 互换**：正常换算误差大且 `uv_order_margin` 为负/大幅下降；若相对 A 误差表面下降，由 `anti_misjudgment:uv_order_swapped` 拦为 `UNVERIFIED`；若 A 正确则直接 `WORSE` + `uv_order_margin_drop` 代价；
- **量程/黑白位错**：由 `guard_dark_endpoint_error`/`guard_bright_endpoint_error`、黑白非预期截断百分比与端点 luma 误差捕捉；声明 range/matrix 固定按共享换算解释，错误声明不会被自动归一化掩盖；
- **剪切**：主区/保护区非预期截断增加触发 `COST`；
- **单纯拉亮/压暗**：若偏离目标使主区 RGB 误差上升则判 `WORSE`；若表面误差下降但 guard 端点/截断/中性偏色/UV 余量退化则付 `COST`，不会成为干净 `improved`；
- **中性偏色**：guard 目标中性像素上的输出平均展宽增加触发 `guard_neutral_cast_increase`。

---

## 5. 阈值清单（项目经验值，不是标准）

常量冻结于 `src/color_transform/color_transform.c` 顶部：

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `CT_MIN_ROI_PIXELS` | `4` | pixel | `color_bars`/`range_guard` 最小像素数 |
| `CT_TARGET_MIN_LUMA_RANGE` | `8.0` | code8 | 目标全图最小 luma 动态范围（防平坦退化） |
| `CT_TARGET_CHROMA_PIXEL_MIN` | `8.0` | code8 | 目标彩色像素判定展宽下限 |
| `CT_TARGET_MEAN_CHROMA_MIN` | `2.0` | code8 | 主区目标平均展宽下限（彩条证据） |
| `CT_TARGET_CHROMA_FRACTION_MIN` | `0.01` | ratio | 主区目标彩色像素最低占比（1%） |
| `CT_GUARD_DARK_MAX_LUMA` | `32.0` | code8 | 暗端点目标 luma 上限 |
| `CT_GUARD_BRIGHT_MIN_LUMA` | `223.0` | code8 | 亮端点目标 luma 下限 |
| `CT_GUARD_NEUTRAL_SPREAD_MAX` | `4.0` | code8 | 目标中性像素展宽上限 |
| `CT_GUARD_EVIDENCE_FRACTION_MIN` | `0.001` | ratio | guard 暗/亮/中性证据最低占比（0.1%，且至少 1 像素） |
| `CT_UV_CHROMA_MIN` | `8.0` | code8 | UV 余量统计的目标彩色像素展宽下限 |
| `CT_TARGET_ABS_MIN` | `0.5` | code8 | 目标显著变化最小绝对差 |
| `CT_TARGET_REL_MIN` | `0.05` | ratio | 目标显著变化最小相对差（5%） |
| `CT_GUARD_ERROR_ABS` / `_REL` | `0.5` / `0.05` | code8 / ratio | guard 灰度误差与 luma 误差代价门限 |
| `CT_ENDPOINT_ERROR_ABS` / `_REL` | `1.0` / `0.10` | code8 / ratio | 暗/亮端点误差代价门限 |
| `CT_CLIP_TARGET_MARGIN` | `4.0` | code8 | 相对目标非预期截断的目标安全边距 |
| `CT_CLIP_INCREASE_PP` | `1.0` | 百分点 | 截断像素占比增加代价门限 |
| `CT_CAST_INCREASE_ABS` / `_REL` | `1.5` / `0.10` | code8 / ratio | guard 中性偏色增加代价门限 |
| `CT_UV_MARGIN_DROP_ABS` / `_REL` | `2.0` / `0.05` | code8 / ratio | UV 余量下降代价门限 |
| `CT_UV_SWAP_NEGATIVE` | `-2.0` | code8 | 输出仍显著 U/V 互换的反误判负余量门限 |

---

## 6. 限制与边界

1. **仅输出域**：只评估 NV12 输出与目标 RGB8 的差异及 guard 副作用，不能认证 RAW 内部 R2Y/COLORTRANS 矩阵系数、寄存器、量程配置或标定；设备闭环不在离线范围。
2. **目标参考独立且显式**：目标必须由清单 `ref.full_color` 提供并显式 `valid = yes`；不从 A/B 反推、不使用未声明默认值。目标须非平坦、主区有彩度、guard 有暗/亮端点与中性像素；否则 `UNVERIFIED`。若目标恰好等于 B 输出属于理想匹配（`target_rgb_error(B)=0`）；若 A 已等于目标则 B 无法改善，按实际误差判 `no_significant_change` 或 `worse`。
3. **声明元数据解释而非自由归一化**：limited/full 与 bt601/bt709 严格按帧/源声明经共享 `isp_eval_frame_to_rgb8` 换算，UV 余量反事实也只交换 U/V 字节并沿用同一声明公式；不重新选择矩阵、不拉伸量程、不拟合增益/白平衡。源信息与帧视图元数据不一致或 A/B 声明不一致均 `UNVERIFIED`。
4. **UV 余量是诊断性指标**：在目标彩色像素上比较正常误差与 U/V 互换反事实误差；对低彩度或色相接近的色块区分能力较弱（因此有目标彩度证据门槛）；它不能替代对真实矩阵系数的标定。
5. **阈值经验性**：所有阈值均为项目自检经验值，真机素材需重新标定并同步实现/文档/测试；不按结果挑帧、不使用占位常数或硬编码成功。

---

## 7. 测试覆盖与自测

`tests/color_transform/test_color_transform.c` 只使用内存 NV12/RGB24 源，不依赖 `src/io`、不写文件，覆盖：

- **改善**：32×16 limited BT.709，`color_bars` 彩条目标 + `range_guard` 灰阶端点（0/64/192/255）；A 为错误互补色、B 精确匹配目标 → `improved`/`clean`，校验 13 项指标角色/方向/单位、全部有效、`target_rgb_error` 由 >40 降至 0、`uv_order_margin` 为正；
- **无变化**：A=B 相同错误彩条 → `no_significant_change`/`clean`，所有指标 A/B 相等、delta=0；**反向**：A=目标、B=错误彩条 → `worse`；
- **代价**：主区改善但 guard 压黑/拉白（`guard_black_clip_increase_pp`、`guard_white_clip_increase_pp`）、guard 端点整体偏移（`guard_dark_endpoint_error_increase`）、guard 加中性偏色（`guard_neutral_cast_increase`）→ 均 `improved_with_cost`/`cost`；
- **UV 互换与拉亮防误判**：A 正确、B U/V 互换 → `worse` + `uv_order_margin_drop` 代价且 `uv_order_margin(B)<-10`；A 为互补色大误差、B U/V 互换使均值误差表面下降 → `anti_misjudgment:uv_order_swapped`/`unverified`；A 压暗、B 单纯拉亮过冲 → `worse`；
- **声明量程/矩阵**：limited/full × bt601/bt709 四种声明组合逐一验证 B 精确匹配（`target_rgb_error(B)=0`）；同一 B 像素字节改声明为 limited BT.709 而目标仍为 full BT.601 时 `target_rgb_error(B)>5`，证明严格按声明换算、无自由归一化；
- **参考失效/证据不足**：缺参考、`valid=no`、未打开、参考格式/帧数/尺寸不符、读取失败、参考帧无效/维度不符、平坦目标、主区无彩度证据、guard 缺暗端点/亮端点/中性像素 → 全部 13 项无效 + `UNVERIFIED` + 原因；
- **错位/ROI/API**：`switch_confirmed=no`、A/B range/matrix/尺寸不匹配、多帧、非 NV12、缺/错名/错角色 ROI、ROI 过小、ROI 越界、帧视图尺寸/元数据错位、源帧不足、缺 arm_a、`out/input == NULL`；
- **边界与 stride**：紧凑 stride 与 A(44/40)/B(40/36) padded stride + 哨兵 padding（0xFF/0x00）全部指标逐项一致（`1e-12`）；右下角边界 ROI、奇数原点/尺寸 ROI；最小 2×2（4 像素）ROI；`warmup_frames=1` 垃圾预热帧跳过且计分结果一致。

**全量验收**：干净构建（`scripts/build.ps1 -Clean`）零告警，CTest 168/168 通过、0 skipped；直接运行 `isp_eval_test_color_transform` 输出 `color_transform test: 1336 checks passed`；`tests/qa_render` 已覆盖 27 个正常例与 94 个负例的真实 CLI 验收。

---

## 8. 样本与 QA 建议

1. **正例**：`color_bars` 主区为饱和彩条，`range_guard` 含多级灰阶端点（含接近黑/白的端点与中性灰）；A 为错误矩阵/错误范围/UV 顺序错误的输出，B 为按目标正确转换的输出（或 B 匹配目标 RGB8）；`ref.full_color` 为目标 RGB8 PPM，同宽高、`valid = yes`；期望 `improved`/`clean` 且 `target_rgb_error` 明显下降、`uv_order_margin` 非负。
2. **反例**：U/V 互换（A 正确或 A 误差更大两种）、声明 range/matrix 与目标不一致、黑白端点压黑/拉白、端点偏移、中性偏色、单纯拉亮/压暗、A=A 无变化、多帧、缺/错名/错角色 ROI、缺参考/`valid=no`/参考尺寸或格式不符/平坦目标或 guard 缺端点/中性像素；均不得判干净 `improved`，并给出明确原因或代价。
3. 真机数据另行采集同源 OFF/ON 输出与独立目标参考；当前所有验证仅为合成自检与单元测试，不代表真实 ISP 或真机画质。
