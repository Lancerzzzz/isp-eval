# OBC 输出效果评估（`isp_eval_eval_obc`）— 黑位偏置与暗阶保护

本文档冻结 `src/obc` 中 `isp_eval_eval_obc` 的输入约定、指标定义、方向、经验阈值、判定规则、测试夹具与联调边界。
实现位于 `src/obc/obc.c`，测试位于 `tests/obc/test_obc.c`，构建目标为 `isp_eval_obc`。本模块遵循
`docs/contract.md`（contract = 1 / manifest schema = 1），只写入自己的独占路径
`src/obc/**`、`tests/obc/**`、`docs/obc.md`。

**边界声明（重要）**：本模块是**输出帧评估器，不是 ISP，也不是 RAW 标定工具**。它只读取同源单帧 NV12 的
A/B **输出** Y/UV 码值，比较暗场输出的 Y 黑位相对**声明量程标称黑位**的偏差及暗阶副作用。它不读取 RAW、
不推断或测量传感器 RAW 通道黑位/偏置（R/G/B 独立 black offset），不评价内部 OBC 寄存器、标定表或增益；
本文中的“黑位”“偏置”“黑位校正”均只描述**输出 NV12 的 Y 码表现**。`provenance` 由清单/报告区分
`real_device` 与 `synthetic_selfcheck`，本模块不修改；合成样本仅用于工具链路自检，不代表真机画质。

当前集成状态：实现使用公共符号 `ISP_EVAL_MODULE_OBC` 与 `isp_eval_eval_obc`
（与 `isp_eval_eval_luma_nr` 同签名）；公共枚举/类型映射/原型/顶层模块表/CLI 调度
已登记，`tests/obc` 与 `tests/qa_optics` 已纳入全量构建与验收。

---

## 1. 输入约定与前置校验

| 项 | 约定 |
|---|---|
| 模块 | 清单 `module = obc`（`ISP_EVAL_MODULE_OBC`）；结果 `module = ISP_EVAL_MODULE_OBC`，不采用被错标的清单字段 |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。PPM/RGB24 等非 NV12 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 仅支持**单计分帧**：`frame_count == 1` 且 `warmup_frames == 0`；其他序列 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_sequence:frame_count=<n>:warmup_frames=<n>:obc_evaluates_single_scoring_frame`。`start_frame` 可为任意合法绝对帧号（`start_frame + 1 <= source.frame_count`），由 pair reader 负责跳过前序帧 |
| 必需 ROI | 精确名称 `black`，角色必须为 `primary`（暗场目标区）。缺该 ROI → `missing_roi:black`；存在但角色非 `primary` → `roi_role_invalid:black:expected_primary`；均全部指标无效 + `UNVERIFIED` |
| 保护 ROI | 精确名称 `shadows`，角色必须为 `guard`（临近黑位的可分辨阶梯目标）。缺失/角色错误/无相邻边/基线无可分辨台阶时：`black` 目标指标仍有效，`shadows` 三项指标无效且副作用 `unmeasured`；目标若改善，最终由 core `finalize` 判 `UNVERIFIED`（`side_effect_not_measured`），不得判提升 |
| 必需参考 | 无，不读取任何 `ref.*` |
| 数值域 | **原生 Y 码 0..255**（不展开 limited→full）；标称黑位 `nominal_black = 16`（limited）或 `0`（full）。UV 色度使用原生 8-bit 码，中性 128（limited/full 均以 128 为中性，与契约 §1.3 换算一致） |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读一个计分帧视图；只读取 ROI 内有效像素与行 stride 内字节，不读取行填充/ROI 外像素；不保留帧视图、不修改/释放源或像素、不关闭源、模块自身零堆分配 |
| 失败语义 | 比较不可成立（开关未确认、A/B 不匹配、源缺失/截断、序列越界、ROI 越界、缺必需 ROI、格式/序列不支持、暗场无效、视图不匹配）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；仅 API 误用（`out/input == NULL`）与内部加指标失败返回非 OK 错误码 |

`black` 暗场有效性：A、B 两臂 `black` ROI 平均 Y 必须满足
`meanY <= nominal_black + 48.0`（limited 上限 64.0，full 上限 48.0），否则全部指标无效 +
`UNVERIFIED`，原因 `black_roi_not_dark:arm_a|arm_b:mean=<v>:max=<limit>`。该检查防止把普通亮场/灰场
误当暗场评估，也拒绝把亮场景整体压暗来冒充黑位校正。

`shadows` 阶梯证据：在角色正确且有相邻像素边（宽或高至少一侧 `>= 2`）后，还要求 A 臂阶梯
`obc_shadow_detail_gradient >= 0.5 Y code`，否则记 `no_shadow_evidence:shadow_detail_below_threshold:...`，
三项 guard 指标无效、副作用 `unmeasured`。不能仅凭一个平坦 guard（没有可分辨台阶）声称保护检查通过。

`isp_eval_pair_reader_open` 的错误文本（`switch_not_confirmed`、`ab_mismatch:...`、`missing_manifest`、
`missing_source:arm_a|arm_b`、`sequence_invalid`、`sequence_out_of_range:...`、`missing_primary_roi`、
`invalid_roi:...`、`source_info_invalid:...`、`invalid_frame_view:...` 等）会原样写入 `verdict_reason`、
全部指标 `invalid_reason` 与副作用 note 的 `not_measured:` 内容。读帧错误（如
`source_eof_before_expected_frame:...`）和帧视图与源信息不一致
（`frame_view_mismatch:...`）同样转全部指标无效 + `UNVERIFIED`，不使用部分统计。

---

## 2. 数值定义（输出 NV12 码域）

- **标称黑位**：`nominal_black = 16.0`（`limited`）或 `0.0`（`full`）。
- **黑场 primary 统计**（`black` ROI 全部像素）：
  - `meanY_black`：ROI 内输出 Y 的算术平均（原生 Y 码）。
  - `meanU_black` / `meanV_black`：对 ROI 内每个亮度像素 `(x,y)`，按契约 §1.1 最近邻取色度样点
    `(x/2, y/2)` 的 U/V 码（`uv[0]=U, uv[1]=V`）后对 ROI 全部像素求平均。
  - **偏色** `color_cast = max(|meanU_black - 128|, |meanV_black - 128|)`（chroma code）。
- **暗阶 guard 统计**（`shadows` ROI 全部像素）：
  - `meanY_shadow`：ROI 内输出 Y 的算术平均。
  - **黑位截断像素占比** `clip_pct`：`limited` 时 `Y <= 16` 的像素百分比；`full` 时 `Y == 0` 的像素百分比。
  - **可分辨台阶梯度** `detail_rms = sqrt( sum_edges (Y_p - Y_q)^2 / edge_count )`，其中边为 ROI 内
    水平/垂直相邻像素对（`edge_count > 0` 由证据检查保证）。该值对小台阶对比压缩/整图变暗敏感；
    不使用 libm（模块内置 Newton sqrt）。
- 所有统计为有限 `double`；`delta = b_value - a_value` 由 core/报告统一计算；关侧为 0 时不报百分比。

---

## 3. 指标（固定 7 项）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `obc_black_bias_code` | `target` | `lower_is_better` | `Y code` | `abs(meanY_black - nominal_black)`；黑位偏置幅度。主目标指标 |
| 2 | `obc_black_mean_luma` | `side_effect` | `none` | `Y code` | `black` ROI 平均输出 Y（信息向，防隐藏压暗/提亮） |
| 3 | `obc_black_undershoot` | `side_effect` | `lower_is_better` | `Y code` | `max(0, nominal_black - meanY_black)`；暗场均值低于标称黑位的过校正/截黑量（`full` 恒 0，因码值不能低于 0） |
| 4 | `obc_black_color_cast` | `side_effect` | `lower_is_better` | `chroma code` | `black` ROI 相对中性 128 的最大 U/V 偏移（§2） |
| 5 | `obc_shadow_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | `shadows` guard 中黑位截断像素百分比（limited `Y<=16`，full `Y==0`） |
| 6 | `obc_shadow_detail_gradient` | `side_effect` | `higher_is_better` | `Y code` | `shadows` guard 邻域差 RMS（§2），检测暗层台阶丢失/整图压黑 |
| 7 | `obc_shadow_mean_luma` | `side_effect` | `none` | `Y code` | `shadows` guard 平均输出 Y（信息向，用于与黑位位移比较识别乘性压暗） |

有效性规则：

- 暗场检查通过后，指标 1–4 有效。
- `shadows` 证据有效时，指标 5–7 有效；否则 5–7 均无效，`invalid_reason` 分别为
  `missing_roi:shadows`、`roi_role_invalid:shadows:expected_guard`、`no_shadow_evidence:guard_too_small` 或
  `no_shadow_evidence:shadow_detail_below_threshold:...`，同时副作用状态必须为 `unmeasured`（不得写 `clean`）。
- 任一整体 `UNVERIFIED` 路径把全部 7 项写为无效并带同一原因；副作用 `unmeasured`，note 为 `not_measured: <原因>`。

---

## 4. 经验阈值（项目经验值，不是行业标准）

以下常量冻结于 `src/obc/obc.c` 顶部；调整必须同步修改本文件与 `tests/obc/` 断言。

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `OBC_DARK_FIELD_MAX_ABOVE_BLACK` | `48.0` | Y code | `black` 均值相对标称黑位的暗场上限（超过则 `black_roi_not_dark`） |
| `OBC_ZERO_BASELINE_BIAS` | `0.5` | Y code | A 侧偏置视为零基线的上限；零基线时 A 不能判 `improved` |
| `OBC_TARGET_MIN_ABS_DELTA` | `1.0` | Y code | 目标显著变化的最小绝对差（改善/退化共用） |
| `OBC_TARGET_MIN_REL_DELTA` | `0.10` | ratio | 非零基线时目标显著变化的最小相对差（10%） |
| `OBC_UNDERSHOOT_COST_ABS` | `1.0` | Y code | B 侧低于标称黑位的绝对门限 |
| `OBC_UNDERSHOOT_COST_DELTA` | `0.5` | Y code | B 相对 A 新增/加深 undershoot 的最小增量 |
| `OBC_SHADOW_CLIP_INCREASE_PP` | `3.0` | 百分点 | 暗阶 guard 截断像素占比相对 A 的增加门限 |
| `OBC_COLOR_CAST_COST_DELTA` | `1.5` | chroma code | `black` 色偏相对 A 的增加门限 |
| `OBC_SHADOW_MIN_DETAIL` | `0.5` | Y code | A 臂 guard 视为“有可分辨台阶”的最小 detail RMS |
| `OBC_SHADOW_DETAIL_COST_ABS` | `0.10` | Y code | 台阶梯度损失的绝对门限（成本） |
| `OBC_SHADOW_DETAIL_COST_REL` | `0.10` | ratio | 台阶梯度损失的相对门限（成本，10%） |
| `OBC_SHADOW_DETAIL_WORSE_ABS` | `0.15` | Y code | 台阶梯度损失的绝对门限（反伪改善） |
| `OBC_SHADOW_DETAIL_WORSE_REL` | `0.20` | ratio | 台阶梯度损失的相对门限（反伪改善，20%） |
| `OBC_EXCESS_DARKEN_COST_CODE` | `1.5` | Y code | 暗阶比黑场多下降量的成本门限 |
| `OBC_EXCESS_DARKEN_WORSE_CODE` | `3.0` | Y code | 暗阶比黑场多下降量的反伪改善门限 |

---

## 5. 判定规则与防误判

记 `B_A/B_B` 为 A/B 的 `obc_black_bias_code`（偏置幅度），`U_A/U_B` 为 undershoot，
`C_A/C_B` 为 color cast，`K_A/K_B` 为 shadow clip 百分比，`D_A/D_B` 为 shadow detail RMS，
`S_A/S_B` 为 shadow mean luma；`black_drop = meanY_black(A) - meanY_black(B)`，
`shadow_drop = S_A - S_B`，`excess_darkening = shadow_drop - black_drop`（仅当 `black_drop > 0` 时计入，
否则取 0）；`detail_loss_abs = D_A - D_B`，`detail_loss_rel = detail_loss_abs / D_A`（`D_A > 0`）。

### 5.1 目标结论（`target_outcome`）

**反伪改善守卫（优先于偏置幅度比较）**：任一条件成立即强制 `target_outcome = worse`：

1. **黑位过校正/截黑** `undershoot_cost = U_B >= 1.0 && U_B >= U_A + 0.5`；
2. **暗阶截黑** `clip_cost = K_B >= K_A + 3.0`（百分点，guard 证据有效时）；
3. **暗层台阶严重丢失** `detail_worse = D_A >= 0.5 && detail_loss_abs >= 0.15 && detail_loss_rel >= 0.20`
   （guard 证据有效时）；
4. **整图压黑/乘性压暗** `excess_worse = excess_darkening >= 3.0`（guard 有效且 `black_drop > 0`）。

正常偏置比较（无上述守卫时）：

```text
if B_A <= 0.5:                                  # A 已在标称黑位附近（零基线）
    if B_B - B_A >= 1.0: target = worse
    else:                target = no_significant_change
else:
    gain = B_A - B_B; loss = B_B - B_A
    if gain >= 1.0 and gain / B_A >= 0.10: target = improved
    elif loss >= 1.0 and loss / B_A >= 0.10: target = worse
    else:                                    target = no_significant_change
```

`A == B` 时所有差值为 0，绝不触发 `improved` 或任何相对成本条件；结果由 core `finalize` 判
`no_significant_change`（若 guard 缺失则副作用 `unmeasured`，仍不是改善）。

### 5.2 明显副作用（`side_effect_status` / `side_effect_note`）

成本触发项（均只在 B 相对 A 变差时触发；A==B 恒不触发）：

| 检查 | 成本条件 | 说明 |
|---|---|---|
| 黑位过校正 | `U_B >= 1.0 && U_B >= U_A + 0.5` | 同 §5.1，B 均值掉到标称黑位以下 |
| 暗阶截黑 | `K_B >= K_A + 3.0 pp` | `shadows` 中新增/增多的限幅黑像素 |
| 色偏 | `C_B >= C_A + 1.5 chroma code` | 暗场 U/V 偏离中性增大 |
| 暗阶细节压缩 | `detail_loss_abs >= 0.10 && detail_loss_rel >= 0.10` | 阶梯梯度下降（暗层丢失/整图压暗） |
| 多余暗阶变暗 | `excess_darkening >= 1.5 Y code` | 暗阶下降显著大于黑场下降（乘性压暗特征） |

状态与 note：

1. `shadows` 证据无效（缺失/角色错/1×1/平坦）→ 无论是否观察到黑场色偏/undershoot，副作用状态固定为
   `unmeasured`，note 以 `not_measured: <原因>; shadow clipping/detail not assessed (not clean)` 开头，并可附带
   `observed ...` 说明；目标若改善，core `finalize` 判 `UNVERIFIED`（`side_effect_not_measured`）。
2. guard 证据有效且任一成本条件成立 → `cost`，note 逐项列出
   `black_undershoot(...)`、`shadow_clip(...)`、`shadow_detail_loss(...)`、`excess_shadow_darkening(...)`、
   `black_color_cast(...)` 等触发项与数值。
3. guard 证据有效且无成本项 → `clean`，note 写明 `black_bias`、`color_cast`、`shadow_clip`、
   `shadow_detail` 的 A/B 值。

**为何“全图压黑”不能冒充校正**：加法式黑位偏移校正会让黑场与暗阶近似等量平移（`excess_darkening ≈ 0`），
台阶梯度 `D` 基本保持；乘性压暗（如 B≈0.6×A）虽把 `black` 均值压低，但 `shadows` 下降更多、台阶梯度
显著缩小，触发 `shadow_detail_loss`/`excess_shadow_darkening`，严重时直接 `worse`；把暗阶压到限幅黑则
触发 `shadow_clip` 与截黑守卫。因此全图压黑不会被判为 clean `improved`，更不会被判为“全面改善”。
最终 `verdict` 只由 core `isp_eval_module_result_finalize` 按契约 §4.2 表生成：例如
`improved + cost → improved_with_cost`，`no_significant_change + cost → worse`，
`improved + unmeasured → unverified`，`worse + 任意 → worse`。

---

## 6. 测试与夹具（`tests/obc/`）

测试为纯 C11、内存 NV12/RGB24 源（实现 `isp_eval_source_ops`），不依赖 `src/io`、不写文件、不写项目外。
`tests/obc/CMakeLists.txt` 注册 4 个 CTest：`obc.positive`、`obc.guards`、`obc.stride`、`obc.abnormal`。

| 套件 | 覆盖场景与断言 |
|---|---|
| `obc.positive` | 改善且 clean（limited A black=26→B=16，steps 34/42/50/58→24/32/40/48；full A 8→B 1；检查精确指标/delta/角色/方向/单位）；A==B 无变化 clean；零基线 A=16、B=18 判 worse；回归 A black=20→B=28 判 worse；模块身份（token `obc` ↔ `ISP_EVAL_MODULE_OBC`、结果 `module` 不随清单错标变化、指标 ID 无 alsc/lsc 混淆） |
| `obc.guards` | 改善有代价：色偏（U/V 偏移 6/2）、轻中度台阶压缩（12.5% detail loss → `improved_with_cost`）；黑位过校正/undershoot（A 26→B 12：偏置 10→4 看似改善但守卫判 `worse`）；暗阶截断（B 最低台阶 16，clip 0→25% 判 `worse`）；全图乘性压暗（B≈0.6×A，偏置 10→0 但 detail/excess 守卫判 `worse`）；轻度乘性压暗（B≈0.9×A → `improved_with_cost`，绝非 clean）；色偏无目标改善（`side_effect_cost_without_target_improvement`）；缺 `shadows`/平坦 guard/1×1 guard → 目标有效但副作用 `unmeasured`、最终 `unverified`/`side_effect_not_measured` |
| `obc.stride` | 紧凑 stride 与 padded stride（80/88、72/96，填充全 0xA5 哨兵）指标逐项一致；A/B 不同 stride 一致；`black`/`shadows` ROI 贴右下边界正确读取；padding 字节不参与指标 |
| `obc.abnormal` | NULL 参数 `INVALID_ARG`；缺 manifest/arm 源、开关未确认、ROI 越界/无 primary、缺/错名/错角色 ROI、暗场不成立（`black_roi_not_dark:arm_b`）、`frame_count=0`、PPM 拒绝、多帧/warmup 拒绝（`obc_evaluates_single_scoring_frame`）、A/B 尺寸与格式不匹配、源截断（`source_eof_before_expected_frame`）、非法 stride 视图（`invalid_frame_view`）、帧视图尺寸不符（`frame_view_mismatch`） |

### 6.1 自测结果

项目工具链（C11 无扩展，`-Wall -Wextra -Wpedantic` 零告警）下：全量 CTest 中 `obc.*` 4 项通过，
直接运行 `isp_eval_test_obc.exe`：**745 checks / 0 failures**（positive 141、guards 146、stride 85、abnormal 373）；
`tests/qa_optics` 经真实 CLI 验收 4 个正常例（`synthetic_obc`、`synthetic_obc_sidefx`、
`synthetic_obc_nochange`、`synthetic_obc_crushed`）与 6 个负例，报告、CSV 与局部图核对通过。

### 6.2 建议清单/样本

清单只用既有 schema 1，`module = obc`，A/B 使用同一源同帧输出：

```ini
[manifest]
schema = 1
provenance = synthetic_selfcheck
case_id = sample_obc_limited

[case]
module = obc
scene = dark_field_and_shadows
source_id = synth/obc_v1
source_frames = frame 0
exposure_group = single
arm_a_config = obc=off
arm_b_config = obc=on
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
range = limited
matrix = bt709

[arm_b]
path = on.nv12
format = nv12
width = 64
height = 48
frames = 1
stride_y = 64
stride_uv = 64
range = limited
matrix = bt709

[roi.black]
x = 4
y = 4
width = 24
height = 16
role = primary

[roi.shadows]
x = 32
y = 4
width = 32
height = 24
role = guard
```

构造建议：

- 64×48（或更大偶数宽高）单帧 NV12，`black` 为内部均匀暗场区，`shadows` 为含 3–4 个可分辨阶梯的临近黑位区域
  （建议竖向/横向条带，每个台阶宽度/高度足够大、至少包含边界；例如 32×24 分 4 条 8px 宽竖带，台阶差 ≥4–8 码值）。
- limited 正例：A 黑位偏置 +10（Y=26），`shadows` 台阶 34/42/50/58；B 偏置 0（Y=16），台阶 24/32/40/48（整体偏移 -10，
  不触发限幅黑 `<=16`）。full 正例：A 黑位 Y=8、台阶 24/32/40/48；B 黑位 Y=1、台阶 16/24/32/40。
- 校正后最低台阶应仍高于截黑限（limited >16、full >0）；若构造的台阶本身低于真实黑位，B 校正后触底是合理截黑，
  会按设计判 `cost/worse` 或 `unverified`。避免把背景/台阶设为 `near black` 以外的饱和值。
- 反例建议分别构造：B 黑位低于 nominal（undershoot）、B 压暗/削掉最低台阶（clip）、B 加 U/V 色偏（cast）、
  B 整体乘 0.6/0.9（乘性压暗）、缺 `shadows` 或平坦 `shadows`（证据不足）。A/B 必须同源同帧；只改 B 的场景构图
  不是有效 OBC 证据。合成样本仅为自检，真机阈值需真实暗场/阶梯素材复核。

---

## 7. 联调边界、内存与已知限制

- **独占路径与集成**：本模块实现仅修改 `src/obc/**`、`tests/obc/**`、`docs/obc.md`；公共枚举
  `ISP_EVAL_MODULE_OBC`、`isp_eval_eval_obc` 原型、token `obc`、顶层 `ISP_EVAL_MODULE_STREAMS`
  与 CLI 模块表项已登记，`src/obc`/`tests/obc` 自动纳入全量构建与验收。
- **复杂度与内存**：时间 `O(black_pixels + shadow_pixels)`；模块零 `malloc`/零堆成员；固定栈上统计结构；
  只读当前帧视图、下一次 `next()` 前完成全部计算；不读 UV 区域之外像素/行填充；不修改/释放源内存。
- **限制**：本模块只评价输出 NV12 表现，不能推断 RAW 通道黑位/偏置；`obc_black_color_cast` 只测
  `black` primary 的 U/V 偏移；暗阶保护依赖 `shadows` 中确实存在可分辨台阶且 A 侧梯度 `>=0.5`；
  `obc_shadow_detail_gradient` 对条纹方向/台阶宽度敏感，强噪声/纹理 guard 会抬高或掩盖变化，建议使用
  干净阶梯靶。阈值均为项目经验值；若真实数据分布需要调整，必须同步本文档与测试断言，不得按单次结果挑帧或临时调参。
