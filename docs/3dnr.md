# 3DNR 评估器（W3 / `isp_eval_eval_3dnr`）冻结分析定义

本文档冻结 `src/3dnr` 中 `isp_eval_eval_3dnr` 的分析域、指标定义、聚合方式、阈值、副作用检查与防误判规则。实现位于 `src/3dnr/3dnr.c`，测试位于 `tests/3dnr/test_3dnr.c`。公共头、顶层 CMake、合成样本生成器与契约均未改动；接口遵循 `docs/contract.md` 与 `include/isp_eval/*.h`。本文档只描述**项目内部冻结约定**；所有阈值均为**项目经验值，不是行业标准或规范**，不得解读为通用 ISP 质量门限。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 模块 | `isp_eval_eval_3dnr`，结果 `module = ISP_EVAL_MODULE_3DNR` |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 最低支持且仅接受 `manifest->frame_count >= 2`；`frame_count < 2` → `UNVERIFIED`，原因 `insufficient_frames:frame_count=<n><2`（不报虚假收益） |
| 必需 ROI | ≥1 个 `primary`（平坦目标区域）；由 `isp_eval_pair_reader_open` 统一校验，缺失/越界转 `UNVERIFIED` 并保留 `err.message` |
| 副作用 ROI | `guard`（运动/文字/纹理区域）。缺失不阻止目标指标计算，但副作用状态为 `UNMEASURED`（原因 `missing_roi:guard`），不得声称无拖影 |
| 必需参考 | 无（3DNR 不依赖 `ref.*`） |
| 分析域 | **仅 Y 亮度原始 8-bit 码值（0..255）**，不按 `range` 展开、不做 RGB 转换；A/B 的 `format/width/height/frame_count/range/matrix` 已由 pair reader 校验一致。色度 UV 不参与本版分析 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 逐帧读取；不保留帧视图、不修改/释放源与像素、不关闭源。逐像素只保留累加器与 guard 的上一计分帧 A 臂 Y（见 §7） |
| 预热帧 | `pair_reader` 返回的 `is_warmup == true` 帧全部跳过：不进入累加器、不作为帧间比较的上一帧、不计 detail/ghost/lag；从首个 `is_warmup == false` 帧开始计分。若预热帧/计分帧次序或绝对 `frame_index` 不符（预期 `start_frame - warmup_frames` 起连续编号，且预热全在计分前），返回 `UNVERIFIED`（`sequence_order_invalid:...`） |
| 计分帧数核对 | 读到 EOF 后必须恰好消费 `warmup_frames` 个预热帧与 `frame_count` 个计分帧，否则 `UNVERIFIED`（`insufficient_scoring_frames:...`）；中途 EOF/读取错误保留 pair reader 错误信息（如 `source_eof_before_expected_frame:...`），所有指标置无效，绝不用部分帧出结论 |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、序列越界、ROI 缺失/越界、缺帧、不支持格式）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；仅 API 误用（`input/out == NULL`）与内存分配失败等硬错误返回非 OK 错误码 |

`isp_eval_pair_reader_open` 返回的错误文本（例如 `switch_not_confirmed`、`ab_mismatch: ...`、`sequence_out_of_range: ...`、`missing_primary_roi`、`invalid_roi: ...`）会原样作为 `verdict_reason`、所有指标的 `invalid_reason` 与副作用 note 的 `not_measured:` 内容写入结果。

---

## 2. 指标总表（固定 8 项，ID/单位/方向冻结）

| # | 指标 ID | role | direction | unit | 含义 | 备注 |
|---|---|---|---|---|---|---|
| 1 | `temporal_std` | `target` | `lower_is_better` | `Y code` | primary ROI 内逐像素跨计分帧时域总体标准差的像素平均值 | 唯一 TARGET 指标；绝对量（不乘百分比） |
| 2 | `primary_spatial_texture` | `side_effect` | `none` | `Y code` | primary ROI 内时域均值图像的平均绝对邻域梯度（诊断项） | 用于区分静态空间纹理与时域噪声 |
| 3 | `primary_mean_luma` | `side_effect` | `none` | `Y code` | primary ROI 计分帧平均亮度 | 用于均值压暗/漂移防误判；`delta = B - A` |
| 4 | `guard_temporal_std` | `side_effect` | `none` | `Y code` | guard ROI 内逐像素跨计分帧时域标准差均值（A/B 各值） | 运动证据与 B 冻结判断的依据；不单独作为收益 |
| 5 | `guard_ghost_ratio` | `side_effect` | `lower_is_better` | `ratio` | 运动边缘掩码上 `sum|B_t - A_t| / sum|A_t - A_{t-1}|` 的**运动区绝对差异代理** | **不是鬼影率/拖影率**，也不单独作为副作用代价触发；保留用于诊断/兼容；A=0、B=代理比值（见 §3.3、§4.4） |
| 6 | `guard_detail_gradient` | `side_effect` | `higher_is_better` | `Y code` | guard ROI 每计分帧邻域差的均方根（RMS neighbour gradient，A/B 各值） | 检测过度模糊/细节退化；对模糊敏感 |
| 7 | `guard_freeze_fraction` | `side_effect` | `none` | `fraction` | guard ROI 内跨计分帧方差 ≤ 1e-9（数值常数）的像素占比（A/B 各值） | 与 `guard_temporal_std` 联合判断 B 冻结 |
| 8 | `guard_lag_residual_coeff` | `side_effect` | `lower_is_better` | `ratio` | 腾空运动像素上 `(B-A)` 有符号残差（去除静态亮度基线与空间平滑nuisance后）对前帧对比 `A_{t-1}-A_t` 的最小二乘投影系数 `α` | **有物理依据的滞后残差投影系数，不是直接鬼影率**；用于拖影副作用代价判定；A=0、B=α（见 §3.4、§4.5） |

约束：`unit` 为 `Y code` 时表示原始 8-bit Y 码值单位（0..255 码值域，未做 limited→full 缩放）；`ratio` 与 `fraction` 为无量纲 `[0,1]` 或非负比值。所有有效指标值均为有限 `double`；无效指标必填 `invalid_reason`。`delta` 由 core 统一按 `b - a` 报告；CSV 只输出绝对差，不输出百分比。

---

## 3. 冻结的流式分析算法

设一次求值中通过校验的计分帧数为 `N = manifest->frame_count`（`N >= 2`，且等于实际消费的 `is_warmup == false` 帧数）。帧绝对索引从 `manifest->start_frame` 开始连续，预热帧位于其前。A 为 OFF/基线臂，B 为 ON/候选臂。

### 3.1 ROIs 布局与像素聚合

- 遍历 manifest 中所有 ROI（最多 `ISP_EVAL_MAX_ROIS`）。`role == primary` 的像素集合记为 `P`（各 ROI 面积之和），`role == guard` 的像素集合记为 `G`。
- **同一 ROI 内**逐像素/逐邻域做计算；不同 ROI 之间不混合像素的时域样本（§3.4 的背景中位数/基线按 guard ROI 分别计算），只在得到每像素/每边/每样本统计后按像素或边数等权池化：
  - `temporal_std`、`primary_mean_luma`、`guard_temporal_std`、`guard_freeze_fraction`：对 P 或 G 内**所有像素等权平均**（等价于按 ROI 面积加权；多 primary ROI 时按像素数加权）。
  - `primary_spatial_texture`：对每个 primary ROI 内时域均值图像的可用水平+垂直邻接边求平均绝对差，再按所有 primary ROI 的可用边数加权平均；单像素/无边 ROI 贡献 0 边；总边数为 0 时指标值取 `0.0`（有效）。
  - `guard_detail_gradient`：对每个 guard ROI 每个计分帧的原始 Y 图求水平+垂直邻接差平方之和，对所有 guard ROIs 与所有计分帧按边数等权平均后开方（RMS 邻域梯度）；无边时取 `0.0`（有效）。

### 3.2 逐像素时域累加与标准差

对 primary/guard 的每个像素 `p`，用 `uint64_t` 精确累加计分帧 Y 码值：

```
S1(p) = Σ_t Y_t(p),  S2(p) = Σ_t Y_t(p)^2,  t = 0..N-1（仅 is_warmup == false）
μ(p)  = S1(p) / N
σ²(p) = max(0, S2(p) / N - μ(p)^2)     （总体方差，分母为 N）
σ(p)  = sqrt(σ²(p))
```

- 本版使用**总体标准差（population std，除以 N）**而非样本标准差（N-1），因为计分帧是给定序列而非抽样。
- `temporal_std(A) = (1/|P|) Σ_{p∈P} σ_A(p)`，`temporal_std(B)` 同理。`Y code` 单位。
- 逐像素先减去各自时域均值，**静态空间纹理不会贡献到 `temporal_std`**；空间纹理另行用 `primary_spatial_texture` 报告，不参与目标判定。
- `guard_temporal_std(A/B) = (1/|G|) Σ_{p∈G} σ(p)`。
- `primary_mean_luma(A/B) = (1/(|P|·N)) Σ_{p∈P} Σ_t Y_t(p)`。
- 常数像素判定：`σ²(p) <= 1e-9`（容忍整数累加转 double 的舍入误差；真实整数序列若非常数，最小非零总体方差 ≥ 0.25（N=2 差 1 码值时），不会误判）。`guard_freeze_fraction = 常数像素数 / |G|`。

### 3.3 运动区绝对差异代理与细节梯度

- **上一计分帧**：仅保存上一计分帧 guard ROI 的 A 臂 Y（`prev_a`，按 guard 像素顺序）；首个计分帧只初始化 `prev_a`，不产生帧间样本。预热帧不初始化、不参与。B 臂不需要上一帧副本。
- **`guard_ghost_ratio`（仅诊断代理，不是鬼影率）**：对每个计分帧转移 `t = 1..N-1` 与每个 guard 像素 `p`：
  - 运动掩码：`|A_t(p) - A_{t-1}(p)| >= 8.0 (Y code)` 的像素计为运动边缘像素。
  - 对该掩码内像素累加分母 `D += |A_t(p) - A_{t-1}(p)|`，分子 `E += |B_t(p) - A_t(p)|`。
  - 若 `D > 0`，`guard_ghost_ratio_B = E / D`；`guard_ghost_ratio_A = 0.0`（A 与自身比较恒 0）。
  - 该比值是运动区**绝对差异代理**：它既响应真实拖影，也响应静态噪声去噪差异、全区域亮度变化或空间平滑，因此**不得称为鬼影率**，且不作为副作用代价的唯一/直接触发量（见 §4.2）；它保留用于报告诊断和兼容旧结果。
- **细节梯度（RMS 邻域梯度）**：每个计分帧 `t`、每个 guard ROI：
  - `H2_t = Σ_{dy=0..h-1, dx=0..w-2} (Y_t(x+dx+1,y+dy) - Y_t(x+dx,y+dy))^2`
  - `V2_t = Σ_{dy=0..h-2, dx=0..w-1} (Y_t(x+dx,y+dy+1) - Y_t(x+dx,y+dy))^2`
  - `guard_detail_gradient = sqrt( Σ_t Σ_ROI (H2_t+V2_t) / Σ_t Σ_ROI ((w-1)h + w(h-1)) )`（分别对 A、B 计算）。
  - 采用均方根而非平均绝对差，是因为平均绝对差（总变差）对单调的阶跃模糊近似不敏感；RMS 能反映模糊造成的梯度峰值下降（3×3 盒式模糊在测试图上约下降 50%）。
  - 该指标在原始帧上逐帧计算，因此运动边缘与静态纹理都能反映空间清晰度；对 1x1 ROI 边数为 0，指标为 0。

### 3.4 腾空区域的运动滞后残差投影（`guard_lag_residual_coeff`）

目标：直接刻画“运动边/前景离开后，已腾空的背景区域内 B 相对当前 A 的有符号残差中，与前一帧对比同向的滞后贡献”，同时剔除静态噪声、空间平滑和全局明暗变化。

对每个计分帧转移 `t = 1..N-1`，**分别对每个 guard ROI** 处理（记当前帧 A/B 为 `A_t/B_t`，上一计分帧 A 为 `A_{t-1}`）：

1. **静态控制像素与背景水平**：
   - 控制像素条件：`|A_t(p) - A_{t-1}(p)| < 8.0 (Y code)`（与运动门槛互补）。
   - 对该 ROI 内控制像素的 `A_t` 做 256-bin 直方图，取**下中位数** `a_bg`：累计计数首次达到 `(n_ctrl + 1) / 2`（整数除法）的码值。控制像素数 `n_ctrl == 0` 时标记本 ROI 本转移缺少静态控制证据。
2. **静态亮度残差基线**：在控制像素中取 `|A_t(p) - a_bg| <= 24.0 (Y code)` 的子集，计算
   `r_bg = mean(B_t(p) - A_t(p))`。
   该子集为空同样标记缺少静态控制证据。`r_bg` 吸收了全局加性/乘性明暗变化在背景水平上的残差；因为只用静态背景水平样本估计，不会像全图仿射拟合那样把运动区的滞后残差吸收为对比度变化。
3. **已腾空运动像素（vacated）**：满足
   - `|A_t(p) - A_{t-1}(p)| >= 8.0 (Y code)`（运动），且
   - `|A_t(p) - a_bg| < |A_{t-1}(p) - a_bg|`（当前像素处于更接近背景水平的一侧，即前一帧的边/前景已离开）。
   新被前景覆盖的像素（当前远离背景水平）不进入本投影，避免全局增益/对比度变化在盖住侧造成虚假同向残差。
4. **回归特征**：对每个腾空像素 `p`：
   - `d = A_{t-1}(p) - A_t(p)`（前帧到当前帧的有符号对比；暗物体/亮物体、任意运动方向均自动同号）。
   - `r = B_t(p) - A_t(p)`（B 相对当前 A 的有符号残差）。
   - `e = r - r_bg`（去除静态/全局亮度基线后的残差）。
   - `s = M3x3(A_t; ROI)(p) - A_t(p)`，其中 `M3x3` 是在**同一 guard ROI 内**截断的 3×3 均值（包含中心；边界用可用邻域）。`s` 作为空间平滑 nuisance 特征，吸收盒式/类盒式空域平滑引起的边缘扩散残差。
5. **跨转移、跨 guard ROI 累加并求解**：
   ```
   S_dd += d*d;  S_ds += d*s;  S_ss += s*s;
   S_ed += e*d;  S_es += e*s;  N_vacated += 1
   ```
   令 `det = S_dd*S_ss - S_ds*S_ds`，`scale = S_dd*S_ss`：
   - 若 `scale > 1e-12` 且 `det > 1e-12 * scale`：
     `α = (S_ed*S_ss - S_es*S_ds) / det`；
   - 否则退化为单特征解：`α = S_ed / S_dd`。
   - `guard_lag_residual_coeff_B = α`；`guard_lag_residual_coeff_A = 0.0`（A 对自身残差恒 0）。
   - 物理含义：`α` 是去除静态/全局亮度基线和空间平滑项后，残差 `e` 在“前帧对比”方向上的最小二乘投影权重（无截距）。纯跨帧混合 `B_t = (1-α)A_t + αA_{t-1}` 在无噪声/无平滑时给出理论值 `α`；与前帧对比反向的残差得到负值（不判为拖影代价）。它是一个**估计的滞后投影系数，不是直接鬼影率/拖影率**。
6. **有效性**（`guard_lag_residual_coeff`）：
   - 缺 guard → 无效，`missing_roi:guard`；
   - `motion_evidence == false` → 无效，`no_motion_evidence`；
   - 任一 guard ROI 在任一计分转移缺少控制像素或背景带控制样本 → 无效，`insufficient_static_control`；
   - 全部转移/ROI 的 `N_vacated == 0` 或 `S_dd <= 0` → 无效，`insufficient_vacated_motion_evidence`；
   - 解非有限 → 无效，`invalid_lag_solution`；
   - 其余为有效（A=0，B=α）。

### 3.5 预热与序列顺序

- `isp_eval_pair_reader_next` 按 `[start_frame - warmup_frames, start_frame + frame_count)` 返回帧对，并给出绝对 `frame_index` 与 `is_warmup`。
- `is_warmup == true` 的帧对直接 `continue`：不更新 primary/guard 累加器、不更新 `prev_a`、不累加 detail/ghost/lag。
- 校验顺序：预热帧 `frame_index` 必须等于 `start_frame - warmup_frames + warmup_seen` 且 `scoring_seen == 0`；计分帧必须满足 `warmup_seen == warmup_frames`、`frame_index == start_frame + scoring_seen`；同时每帧的实际视图必须仍为 NV12 且宽高等于 `source_info`（防止源异常）。任何不符/中途失败 → 全部指标无效 + `UNVERIFIED`，不输出部分统计。
- 读到 EOF 后 `scoring_seen` 必须等于 `manifest->frame_count`，`warmup_seen` 必须等于 `manifest->warmup_frames`。

---

## 4. 运动证据、拖影/细节判定与防误判

### 4.1 运动证据（缺证据不假报“无拖影”）

```
guard_present  = (|G| > 0)
motion_evidence = guard_present
                  && guard_std_a >= 2.5 (Y code)
                  && ( primary_std_a <= 0.05
                       || guard_std_a >= 1.8 * primary_std_a )
```

- `guard_std_a = guard_temporal_std(A)`，`primary_std_a = temporal_std(A)`。
- 绝对门限 `2.5 Y code` 排除静态低噪声；相对条件 `1.8x` 排除“guard 与 primary 同等时域噪声但没有真实运动”的情况（静态同噪声两臂比值约 1）。
- `motion_evidence == false` 时：
  - `guard_ghost_ratio` 与 `guard_lag_residual_coeff` 均无效，`invalid_reason = no_motion_evidence`；
  - 副作用状态**不得为 `CLEAN`**：若无其他已测代价 → `UNMEASURED`，note 为 `no_motion_evidence: guard temporal activity below empirical threshold; ghosting not assessed (not clean)`；若细节退化或均值漂移已实测触发 → `COST`，note 同时含 `motion_not_observed:ghosting_unassessed`。
- `motion_evidence == true` 但缺少可量化拖影/滞后证据时：
  - 若运动掩码分母 `D == 0`：`guard_ghost_ratio` 无效 `insufficient_motion_edge_contrast`；此时 `guard_lag_residual_coeff` 通常也因无腾空像素无效 `insufficient_vacated_motion_evidence`；无数值代价 → `UNMEASURED`（note 明确 not clean），有 detail/mean 代价 → `COST`。
  - 若 guard 全像素持续运动导致无静态控制样本：`guard_lag_residual_coeff` 无效 `insufficient_static_control`；若无其他代价 → `UNMEASURED`，note 为 `insufficient_static_control: lag/ghost evidence incomplete; ghosting not fully assessed (not clean); detail checked`。
  - 若存在静态控制但没有任何腾空像素（只有“新覆盖”侧运动）：`guard_lag_residual_coeff` 无效 `insufficient_vacated_motion_evidence`；同样不得判 clean，无数值代价 → `UNMEASURED`。
- 缺失 guard ROI（`guard_present == false`）：全部 guard 指标无效（`invalid_reason = missing_roi:guard`）；副作用 `UNMEASURED`，note `missing_roi:guard; ghosting/detail not assessed`。目标有改善时 core `finalize` 会得到 `UNVERIFIED`（`side_effect_not_measured`），不会输出 `improved`。

### 4.2 单调的副作用代价判据

| 检查 | 触发条件（全部为经验阈值，见 §5） | 说明 |
|---|---|---|
| 滞后残差 `lag_cost` | `guard_lag_residual_coeff` 有效且 `guard_lag_residual_coeff_B >= 0.15` | 物理判据：腾空区残差与前一帧对比同向的投影系数达到项目经验门限；静态噪声/全局明暗/正常平滑测试下该系数接近 0 |
| 细节退化 `detail_cost` | `guard_detail_gradient(A) >= 1.0` 且 `Δ = A - B >= 0.5` 且 `Δ / A >= 20%` | 细节退化比对静态/运动 guard 都生效；无运动时也可测出过度模糊 |
| 冻结 `freeze` | `motion_evidence && ( guard_std_b <= 0.10 * guard_std_a || (guard_freeze_fraction_B >= 0.999 && guard_freeze_fraction_A < 0.5) )` | A 有运动而 B 的 guard 时域活动塌缩/全像素冻结 → 判 B 冻结；仅在 A 有运动证据时启用 |
| 均值漂移 `mean_shift` | `|primary_mean_luma(B) - primary_mean_luma(A)| > 2.0 (Y code)` | 覆盖压暗与提亮；注意 note 中 `darkened`/`brightened` |

`any_cost = lag_cost || detail_cost || freeze || mean_shift`。

说明：`guard_ghost_ratio` 仍作为诊断指标报告（有效时给出 A=0 与 B=代理比值），但**不再单独触发副作用代价**；拖影判定改由有物理定义的 `guard_lag_residual_coeff` 承担。`lag_cost` 不使用 `guard_ghost_ratio` 的旧阈值，旧阈值 `0.30` 已移除（不是“下调阈值”）；`guard_lag_residual_coeff` 的门限 `0.15` 是另一物理量的项目经验门限，见 §5。

副作用状态与 note：

1. `any_cost == true` → `ISP_EVAL_SIDE_EFFECT_COST`；note 以 `side_effect_cost:` 开头，列出所有触发项及数值/阈值（`guard_lag_residual_coeff=...>=0.15`、`guard_detail_loss=...`、`b_guard_frozen(...)`、`primary_mean_shift=...`）；若无运动证据或缺失 guard，同时注明 `motion_not_observed:ghosting_unassessed` / `missing_guard_roi:guard_statistics_unmeasured`；若 motion 存在但 lag 无效，附加 `lag_not_assessed:<reason>`。
2. 否则，`guard_present == false` → `UNMEASURED`（`missing_roi:guard; ghosting/detail not assessed`）。
3. 否则，`motion_evidence == false` → `UNMEASURED`（`no_motion_evidence: ...`，明确不是 clean）。
4. 否则，`!ghost_measurable` → `UNMEASURED`（`insufficient_motion_edge_contrast: ...`）。
5. 否则，`!lag_measurable` → `UNMEASURED`（`<reason>: lag/ghost evidence incomplete; ghosting not fully assessed (not clean); detail checked`）。
6. 否则 → `CLEAN`；note 以 `motion_present:` 开头并列出 `ghost_diff_proxy=...; lag_coeff=...(<0.15); detail_loss=...(<20%); no freeze; primary_mean_shift=...(<=2.0 Y code)`。

### 4.3 目标判定与防误判（零基线、压暗、冻结）

目标基础判定 `base_outcome` 只看 `temporal_std`（A/B 绝对 `Y code`）：

```
if primary_std_a <= 0.05:                          # 零基线 / 近似零基线
    if primary_std_b - primary_std_a >= 0.25: base = WORSE
    else:                                     base = NO_SIGNIFICANT_CHANGE
else:
    gain = primary_std_a - primary_std_b
    loss = primary_std_b - primary_std_a
    if gain >= 0.25 and gain / primary_std_a >= 0.10:      base = IMPROVED
    elif loss >= 0.25 and loss / primary_std_a >= 0.10:    base = WORSE
    else:                                                  base = NO_SIGNIFICANT_CHANGE
```

- **零基线保护**：当 A 的时域波动 `<= 0.05 Y code` 时，绝不报告 `IMPROVED`（即使 B 数值更小）；B 变差超过 `0.25` 绝对门限仍报 `WORSE`。相对变化只在基线高于 0.05 时使用；CSV/报告仍只输出绝对 `delta = b - a`。
- **防误判覆盖**：若 `base == IMPROVED` 且 `(mean_shift || freeze)`：
  - `target_outcome = INCONCLUSIVE`，通过 `isp_eval_module_result_set_unverified` 写入原因：
    - 仅均值漂移：`anti_misjudgment:primary_mean_shift`
    - 仅冻结：`anti_misjudgment:b_frozen_guard`
    - 两者兼有：`anti_misjudgment:primary_mean_shift+b_frozen_guard`
  - 副作用保持 `COST`；core `finalize` 得到 `UNVERIFIED`（保留上述原因），**不会把压暗/冻结造成的时域波动下降判为 improved 或 improved_with_cost**。
- 若 `base` 为 `NO_SIGNIFICANT_CHANGE` 或 `WORSE` 而存在 `mean_shift/freeze`：不覆盖 `base`；`mean_shift/freeze` 仍计为副作用 `COST`。由 core `finalize` 处理：`no_significant_change + cost` → `worse`（`side_effect_cost_without_target_improvement`）；`worse` 保持 `worse`。
- 若 `base == IMPROVED` 且无防误判触发：副作用 `CLEAN` → `improved`（`target_improved`）；副作用 `COST` → `improved_with_cost`（`target_improved_with_side_effect_cost`）；副作用 `UNMEASURED` → `unverified`（`side_effect_not_measured`）。最终判定完全由 core `isp_eval_module_result_finalize` 按契约表生成，模块不自行写“全面改善”。

### 4.4 关于 `guard_ghost_ratio` 的 A/B 值

该代理指标天然以 OFF 臂 A 为参考：`a_value = 0.0`（A 相对自身无差异），`b_value = E/D`（B 相对 A 的运动掩码绝对差异代理）。`direction = lower_is_better`，报告 `delta = b_value - a_value = b_value`。当指标无效时（缺 guard / 无运动证据 / 无运动边缘对比度），A/B 值均不报告（`valid=false` + `invalid_reason`）。该指标**不代表鬼影率**，且不参与 `any_cost` 判定。

### 4.5 关于 `guard_lag_residual_coeff` 的 A/B 值

该指标也以 OFF 臂 A 为参考：`a_value = 0.0`（A 相对自身残差为 0，投影系数为 0），`b_value = α`（§3.4 中 B 相对 A 的滞后残差投影系数）。`direction = lower_is_better`，`delta = α`。有效值可为负（残差方向与前帧对比相反，不计为拖影代价）或大于 1；无效时 A/B 不报告并必须给出 `invalid_reason`（`missing_roi:guard`、`no_motion_evidence`、`insufficient_static_control`、`insufficient_vacated_motion_evidence`、`invalid_lag_solution`）。**它是估计的滞后投影系数，不是直接鬼影率**。

---

## 5. 阈值清单（项目经验值，不是标准）

以下常量冻结于 `src/3dnr/3dnr.c` 顶部，并在本文档登记。它们是轻量工程经验门限，用于自检/对比，**不是行业标准、不是真机画质验收规范**；如需调整必须同步修改文档与测试并经 W1 协调（公共契约不涉及这些内部阈值）。

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `DNR_ZERO_BASELINE_STD` | `0.05` | Y code | A 侧时域波动视为零基线的上限 |
| `DNR_TARGET_MIN_ABS_DELTA` | `0.25` | Y code | 目标显著变化的最小绝对差（改善/退化共用） |
| `DNR_TARGET_MIN_REL_DELTA` | `0.10` | ratio | 基线非零时目标显著变化的最小相对差（10%） |
| `DNR_PRIMARY_MEAN_SHIFT_MAX` | `2.0` | Y code | primary 均值漂移（压暗/提亮）防误判门限，严格大于触发 |
| `DNR_MOTION_MIN_STD` | `2.5` | Y code | guard 被视为有运动的最小 `guard_temporal_std(A)` |
| `DNR_MOTION_VS_PRIMARY_RATIO` | `1.8` | ratio | guard 时域活动相对 primary 噪声的最小倍数（排除静态同噪声） |
| `DNR_MOTION_PIXEL_DIFF_MIN` | `8.0` | Y code | 运动/静态控制像素的相邻计分帧 A 变化门限（`< 8` 为控制像素，`>= 8` 为运动像素；用于 `guard_ghost_ratio`、`guard_lag_residual_coeff` 腾空掩码） |
| `DNR_LAG_COEFF_COST` | `0.15` | ratio | `guard_lag_residual_coeff` 拖影/滞后代价门限（达到或超过触发）；项目经验值 |
| `DNR_BG_LEVEL_BAND` | `24.0` | Y code | 静态控制像素中用于估计背景亮度残差基线 `r_bg` 的 `|A_t - a_bg|` 带宽 |
| `DNR_DETAIL_MIN_BASE` | `1.0` | Y code | A 的 guard 细节梯度低于此值时不判细节损失（基线太弱） |
| `DNR_DETAIL_LOSS_REL` | `0.20` | ratio | 细节相对损失门限（20%） |
| `DNR_DETAIL_LOSS_ABS` | `0.5` | Y code | 细节绝对损失门限 |
| `DNR_FREEZE_COLLAPSE_RATIO` | `0.10` | ratio | B guard 时域标准差相对 A 塌缩到此比例以下判冻结 |
| `DNR_FREEZE_FRACTION_LEVEL` | `0.999` | fraction | B guard 常数像素占比达到此值且 A < 0.5 判冻结 |
| `DNR_CONST_VAR_EPS` | `1e-9` | Y code² | 常数像素方差数值容差 |

已移除：旧 `DNR_GHOST_RATIO_COST = 0.30` 不再作为拖影判定门限（`guard_ghost_ratio` 降级为诊断代理，不参与代价判定）。

已知局限（经验规则边界）：

- 无运动参考时，若 guard 与 primary 的噪声水平本身差异很大（例如 guard 噪声远高于 primary），仅靠时域活动/相对噪声可能误把高噪声当成运动；若 guard 噪声导致 `guard_lag_residual_coeff` 接近门限，结果需结合细节/真机复核。真机场景建议把 guard 放在实际运动/文字区域，或后续版本结合 `ref.motion`（目前契约中 3DNR 不要求参考，本版未使用它）。
- `guard_lag_residual_coeff` 需要每个 guard ROI 在每个计分转移都有静态控制像素（`|A_t-A_{t-1}| < 8`）以及可估计的背景带样本；如果 guard ROI 全区域持续运动、ROI 太小或背景像素占静态像素少数导致中位数落在前景水平，指标会无效（`insufficient_static_control`）或物理含义变弱。此时若无其他代价，副作用为 `UNMEASURED` 而不是假报 clean。
- 腾空判定使用每个 guard ROI 控制像素直方图下中位数 `a_bg` 与带宽 `24 Y code`；背景为强纹理/多亮度级或存在大幅空间亮度梯度时，背景中位数/基线可能只代表主导背景水平，属于本轻量实现的已知限制。全局明暗变化（常数偏移/全局增益）在测试中可被静态基线抵消，但随空间变化的色调映射不保证完全剔除；primary 均值漂移另有 `primary_mean_shift` 防误判。
- 空间平滑 nuisance 特征 `s = M3x3(A_t) - A_t` 针对盒式/类盒式平滑残差；强非线性滤波或很强的模糊可能仍给 `guard_lag_residual_coeff` 带来少量泄漏，但强模糊会先由 `guard_detail_gradient` 触发 `COST`。
- 慢速低对比运动若相邻帧差始终 `< 8` 码值，运动/腾空掩码为空，`guard_ghost_ratio` 与 `guard_lag_residual_coeff` 均因缺证据转 `UNMEASURED` 而不是假报 clean。
- `guard_lag_residual_coeff` 是回归投影系数，不是直接测得的鬼影率；报告和用户解读不得把它表述为“鬼影率/拖影率”。

---

## 6. 测试覆盖与联调复现

### 6.1 自测覆盖（`tests/3dnr/test_3dnr.c`）

测试完全用**内存 NV12/RGB24 源**（直接构造像素帧，实现 `isp_eval_source_ops`），不依赖 `src/io` / 文件源，不写项目外文件。CTest 名：`3dnr.analysis`。覆盖：

- 有改善且副作用 clean（`temporal_std` 下降、guard 运动保留、ghost 代理=0、lag 系数≈0、detail 不变、均值不变 → `improved`）。
- 不变（A 与自身对照 → `no_significant_change`，非改善）。
- 反向退化（B 时域波动更大 → `worse`）。
- 时间混合拖影（guard 时间混合 α=0.5 → `guard_lag_residual_coeff≥0.15`，`improved_with_cost`；旧 `guard_ghost_ratio` 仍报告为诊断代理值）。
- 过度模糊/细节退化（guard 3x3 模糊 → `guard_detail_gradient` 下降超阈值且 `guard_lag_residual_coeff < 0.15`，说明空域平滑不被误判为滞后拖影；有运动时 `improved_with_cost`，无运动静态纹理 guard 时仍报 `COST` 且注明运动未观测，不报 clean）。
- 拖影但目标无改善（`side_effect_cost_without_target_improvement` → `worse`）。
- 冻结防误判（B 全序列重复同一帧 → 目标指标原本下降但被 `anti_misjudgment:b_frozen_guard` 覆盖为 `unverified`）。
- 均值压暗防误判（B primary 均值下降且波动变小 → `anti_misjudgment:primary_mean_shift` → `unverified`）。
- 零基线（A/B 常数 → `no_significant_change`；A 零基线 B 引入波动 → `worse`，绝不 improved）。
- 预热跳过与精确指标核对（预热帧放极端内容，验证只累计计分帧且与测试独立计算的总体 std 一致到 1e-9）。
- 短序列/错序/异常（`frame_count=1`、序列越界、`warmup_frames > start_frame`、开关未确认、源截断中途 EOF、A/B 尺寸不匹配、缺 primary ROI、非 NV12 格式、API 空指针）。
- 缺 guard / guard 无运动证据（副作用 `UNMEASURED`、`guard_ghost_ratio` 与 `guard_lag_residual_coeff` 无效 `no_motion_evidence`、目标改善也被 `side_effect_not_measured` 拦为 `unverified`）。
- 空间纹理区分（静态高对比条纹给出高 `primary_spatial_texture`，但 `temporal_std≈0`）。
- stride 与边界（行填充/UV 填垃圾字节、A/B 不同 stride、右/下边界 ROI、1x1 primary、2x2 边界 guard、多 primary ROI 按像素数池化）。
- 最小支持帧数（`frame_count=2` 仍可计算总体 std、运动证据、拖影并给出 `improved`）。
- 指标单位/方向/角色与聚合值断言（如 `guard_ghost_ratio`/`guard_lag_residual_coeff` 的 A=0、多 ROI 池化均值/std 与独立计算一致）。
- **滞后残差物理判别矩阵**：右/左/上/下/斜向运动与 1/3/2 px/frame 不同速度、亮条与暗条两种对比极性、噪声幅度 0/5/9/15 码值；有拖尾均报 `COST`（`guard_lag_residual_coeff≥0.15`），无拖尾均 `CLEAN`（系数 <0.15）。
- **误报排除**：guard 全局偏移 +20、全局增益 0.9/1.1、轻度空间平滑（15% 3×3 混合，低于细节门限）、轻度时间平滑（α=0.10）均不触发 `guard_lag_residual_coeff` 代价且保持 `CLEAN`/`improved`。
- **失效场景**：guard 全像素逐帧变化（无静态控制 → `insufficient_static_control`）、只有新覆盖侧运动（无腾空像素 → `insufficient_vacated_motion_evidence`）均保持副作用 `UNMEASURED`（not clean）并把目标改善拦为 `unverified`（`side_effect_not_measured`）。

### 6.2 真实合成样本联调复现与修复证据（`1c0df98` 合入后）

生成器与样本未改动（`tools/synth/`、`samples/` 均只读）。检查 `tools/synth/synth_render.c` 的 `synthetic_3dnr_ghost` 构造：64×48 NV12 limited BT.709，6 帧；`moving` guard ROI 内亮条宽 6 px、y∈[6,42)，帧 0–5 相对 x 位置为 `[0,6,12,18,12,6]`；清单 `start_frame=1, frame_count=4, warmup_frames=1`，实际计分帧 1–4 位置依次为 `6→12→18→12`（先右移两步再左移一步）。A 臂背景为 `58±9` 独立帧噪声、亮条 200 无拖尾；B 臂 `_ghost` 当前亮条位置仍为 200，但前一帧亮条位置叠加 `Y≈129±1`、前两帧位置叠加 `Y≈89±1`，即真实存在两帧时域拖尾/残影（物理上是前帧对比 `C = A_{t-1}-A_t ≈ 142` 的 50%/约 22% 同向残差，且 vacated 区域当前背景 `A_t≈58`，B 残差 `r≈+71/+31`）。

改前（1c0df98，旧实现只有 `guard_ghost_ratio` 代理与 detail 阈值）与改后（本次提交）的 CLI 实测（`isp_eval_synth` 生成 + `isp_eval run`，三个 3DNR 案例全部 exit 0）：

| case_id | 改前 verdict / 关键证据 | 改后 verdict / 关键证据 |
|---|---|---|
| `synthetic_3dnr` | `improved` / clean；proxy=0.0398<0.30，detail_loss=3.3% | `improved` / clean；proxy=0.0398（诊断），**lag=-0.00644<0.15**，detail_loss=3.3% |
| `synthetic_3dnr_ghost` | `improved` / clean（误判）；proxy=0.283615<0.30，detail_loss=18.6%<20% | **`improved_with_cost`** / cost；proxy=0.283615（诊断，未改阈值），detail_loss=18.6%，**lag=0.454691≥0.15** |
| `synthetic_3dnr_nochange` | `no_significant_change` / clean；proxy=0 | `no_significant_change` / clean；proxy=0，lag=0 |

结论：`synthetic_3dnr_ghost` 的物理残影被 `guard_lag_residual_coeff` 以 0.455 的大裕度识别（门限 0.15），而正例和不变例的系数分别约 -0.006 与 0；原始样本与预期（`improved_with_cost`）保持不变；`guard_ghost_ratio` 仍是代理指标且未被称为鬼影率。

### 6.3 构建与运行

按仓库 `scripts/build.ps1`（VS bundled CMake/Ninja + CodeBlocks MinGW GCC 8.1.0，纯 C11，无外部运行依赖）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Clean
# 或指定内部构建目录：powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -BuildDir build/3dnr
```

`tests/3dnr/CMakeLists.txt` 挂载 `isp_eval_test_3dnr` 目标并注册 CTest `3dnr.analysis`；`src/3dnr/CMakeLists.txt` 构建静态库 `isp_eval_3dnr` 并链接 `isp_eval_core`。所有目标启用 `-Wall -Wextra -Wpedantic`，要求零告警。非 Windows 平台在 `src/3dnr/CMakeLists.txt` 中为 `sqrt` 追加 `m` 链接；MinGW 下 `-static` 直接链接运行库数学函数，无额外 DLL 依赖。

提交时本机验证结果（`scripts/build.ps1 -Clean`，full build）：Configure/Build 零告警，CTest `30/30` 通过；直接运行 `isp_eval_test_3dnr.exe` 输出 `457 checks passed`；真实 CLI 三个 3DNR 案例输出见 §6.2。

---

## 7. 内存与复杂度

- 时间复杂度：`O(N · (|P| + |G|))`；每个计分转移对 guard 额外做 2 遍扫描（控制直方图 + 残差/回归，含腾空像素的 3×3 局部均值常数次邻域读取），无整段帧缓存。
- 内存：primary/guard 每像素每臂 2 个 `uint64_t` 累加器（`sum`、`sumsq`），共每像素 32 字节（两臂）；guard 额外保存上一计分帧 **A 臂** Y 1 字节/像素（`prev_a`）；回归累计量、每转移 256-bin 直方图（1 KiB 栈）与其他标量为常数额外开销，无逐帧图像缓存。峰值与相机分辨率下的 ROI 面积成正比，与序列长度 `N` 无关。分配失败返回 `ISP_EVAL_ERR_NO_MEMORY` 硬错误并把结果置为全指标无效的 `UNVERIFIED`。
- 不使用 UV 平面，不读取 ROI 之外的 Y 像素或行填充/UV 填充字节（已用哨兵字节测试）；`guard_lag_residual_coeff` 的 3×3 局部均值仅在同一个 guard ROI 内取样并在 ROI 边界截断。

---

## 8. 合成样本建议（给 W9 / W10）

现有 `synthetic_3dnr`（正例）、`synthetic_3dnr_ghost`（拖尾反例）、`synthetic_3dnr_nochange`（无变化反例）已验证满足预期，**无需修改生成器或样本**。若后续扩展 3DNR 合成样本，建议：

- 尺寸偶数、`frame_count >= 3`（建议 4–6），`warmup_frames >= 1` 且预热帧内容与计分帧明显不同（验证跳过预热）；`start_frame >= warmup_frames`。
- primary 平坦 ROI（如 64×48 中 40×32 亮度基值 100）：A 臂加入确定性时域噪声（如 ±4~±6 码值均匀/伪随机），B 臂降低噪声幅度（如 ±1）或做跨帧平均，同时保持两臂平均亮度差 `<= 2` 码值、B 不整体压暗/提亮。
- guard 运动区域：放置高对比移动块/文字（如 80/200 码值），每帧位移 1–3 像素，使相邻帧边缘差远超 8 码值、`guard_temporal_std(A) >= 2.5` 且明显高于 primary 噪声；每个 guard ROI 应保留足够的静态背景像素（`|A_t-A_{t-1}| < 8`）以便估计 `a_bg/r_bg`；B 臂正例保留清晰运动边缘（lag 系数 <0.15，detail_loss <20%，不得重复同一帧）。
- 副作用反例（拖尾/残影）：让 B 在当前运动之外保留上一帧/前两帧位置残影（同向于前帧对比），使 `guard_lag_residual_coeff >= 0.15`；例如现有 `synthetic_3dnr_ghost` 的 prev Y≈129、prev2 Y≈89 结构。
- 覆盖 `unverified` 可缺 guard、给静态 guard、全运动无静态控制 guard 或仅新覆盖侧运动；文本/manifest 保持 `provenance = synthetic_selfcheck`。

## 9. 待联调项

- 本轮已合入本地 `1c0df98`（含 W2 io、W1 CLI/报告、W8 报告、W9 生成器等）并完成真实 CLI 三个 3DNR 案例验证；W3 独占路径（`src/3dnr/**`、`tests/3dnr/**`、`docs/3dnr.md`）之外未改任何文件（含 `README.md` 中 W1 的“已知联调问题”表仍记录旧的 `synthetic_3dnr_ghost` 结论，需由 W1 根据本结果更新 README）。
- 待 W10 独立 QA 验收时用更新的 `isp_eval_3dnr` 复核三个 3DNR 案例与报告指标列（现为 8 项，新增 `guard_lag_residual_coeff`；`guard_ghost_ratio` 标签更新为运动区差异代理）。
- 真机数据上复核经验阈值（运动证据、lag 0.15、detail loss、mean shift、freeze）并评估是否接入可选 `ref.motion`（当前契约未要求，本版未接入）；阈值调整须同步文档/测试。
- 报告侧（W8）展示 8 个指标时确认 `guard_ghost_ratio` 与 `guard_lag_residual_coeff` 的 A=0 定义、无效原因文本与“非直接鬼影率”说明可读；CSV 只输出 `delta=b-a`，不做百分比换算。
