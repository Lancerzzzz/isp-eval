# W10｜独立 QA 验收记录（19 例全链复核）

> **历史记录说明**：本文是 v0.1 基线 19 例的独立 QA 验收记录，保留当时的过程、失败项与未关闭状态用于追溯；其中 W10-F1（`synthetic_3dnr_ghost`）已在后续版本修复并关闭，当前交付状态、测试数量与 3DNR 结论见 [`README.md`](../README.md) 与 [`next.md`](next.md)（当前 v0.7.0 全量 CTest 273/273 通过）。

本文记录 W10 独立 QA 的冻结预期、测试证据、已知差异复核、QA 接入自查修正与未测项。不改写
`docs/contract.md` 或任何模块文档；新增/修正代码只位于 `tests/qa/`，文档只修改本文。

## 1. 工作分支、合并与边界

- Worktree：`eval-qa`（本机专用 QA worktree）。
- 首轮：从 `db05505` 新建干净分支 `Lancerzzzz/eval-qa-w10`，本地无冲突合入 W9 `3c775ce`（merge
  `7c8b9b8`）与 W2 `d674acb`（merge `2c6ac70`），QA 首提交 `b9254c6`（仅新增 `tests/qa/**` 与
  `docs/qa.md`）。
- 第二轮：核实分支干净且包含 `b9254c6` 后合入主线 `1c0df98`（merge `2310ff0`），修正 QA 接入
  检查并记录全链结果（QA 提交 `bbeea05`，仅 `tests/qa/qa_chain.c`、`docs/qa.md`）。
- 本轮：核实分支干净且包含 `bbeea05` 后本地无冲突合入 W9 修复提交 `bb5bf2f`（merge
  `db38d3c`）。未收到 W3 修复 hash，故 W3 相关代码保持现状；未修改主线、未 push、未改其他分支。
- 本轮仅在 `tests/qa/**` 与 `docs/qa.md` 追加/更新第 19 例 `synthetic_alsc_overcorr_saturated`
  的完整文件链、模块链与 CLI 检查及相应文档；未改产品代码、夹具/样本、公共头/顶层 CMake、契约
  或冻结预期；原 18 例结论与 13 个负例保持不变、未放宽。
- 构建/测试均在独立构建目录 `build/qa/`（gitignore）内；工具链沿用 README：VS 2022 bundled
  CMake 3.22.22040401 + Ninja + CodeBlocks MinGW-w64 GCC 8.1.0，纯 C11（`CMAKE_C_STANDARD 11`、
  `C_EXTENSIONS OFF`）、`-Wall -Wextra -Wpedantic`、`-static`、零告警、零外部运行依赖。

复现命令（项目根目录）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -BuildDir build\qa -Clean
ctest --test-dir build\qa --output-on-failure
```

## 2. 冻结的 19 例端到端预期

真值由 `docs/contract.md` §3/§4/§8.2 与 `docs/synth.md` §3–§4（含 W9 `bb5bf2f` 更新后的解析
定义）整理并冻结在 `tests/qa/qa_expected.c`（`qa.expected_table` 校验完整性/唯一性/分布）；
不从求值器/CLI 实际输出反推预期。W9 生成清单注释仅做一致性核对。已知未解决的 W10-F1 保持冻结预期。

| # | case_id | 模块 | 变体 | 预期结论 | 预期副作用 | 预期 verdict_reason |
|---|---|---|---|---|---|---|
| 1 | `synthetic_3dnr` | 3dnr | positive | `improved` | `clean` | `target_improved` |
| 2 | `synthetic_3dnr_ghost` | 3dnr | side_effect（拖尾/残影） | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| 3 | `synthetic_3dnr_nochange` | 3dnr | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |
| 4 | `synthetic_hdr` | hdr | positive | `improved` | `clean` | `target_improved` |
| 5 | `synthetic_hdr_sidefx` | hdr | side_effect（高光损失/噪声/光晕） | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| 6 | `synthetic_hdr_nochange` | hdr | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |
| 7 | `synthetic_wdr` | wdr | positive | `improved` | `clean` | `target_improved` |
| 8 | `synthetic_wdr_halo` | wdr | side_effect（光晕/暗部噪声） | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| 9 | `synthetic_wdr_nochange` | wdr | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |
| 10 | `synthetic_alsc` | alsc | positive | `improved` | `clean` | `target_improved` |
| 11 | `synthetic_alsc_overcorr` | alsc | side_effect（未饱和过补偿） | `worse` | `cost` | `target_outcome_worse` |
| 12 | `synthetic_alsc_overcorr_saturated` | alsc | negative_saturation_guard（原饱和数据） | `unverified` | `unmeasured` | `saturated_roi:corner_*:arm_b`（通配，来自 `docs/alsc.md` §1 饱和守卫原因格式） |
| 13 | `synthetic_alsc_nochange` | alsc | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |
| 14 | `synthetic_ccm` | ccm | positive | `improved` | `clean` | `target_improved` |
| 15 | `synthetic_ccm_neutral_cast` | ccm | side_effect（中性偏色/裁切） | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| 16 | `synthetic_ccm_nochange` | ccm | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |
| 17 | `synthetic_demosaic` | demosaic | positive | `improved` | `clean` | `target_improved` |
| 18 | `synthetic_demosaic_blur` | demosaic | side_effect（真实边缘模糊） | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| 19 | `synthetic_demosaic_nochange` | demosaic | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |

分布：6 × `improved`、5 × `improved_with_cost`、1 × `worse`、6 × `no_significant_change`、
1 × `unverified`（共 19；对照 `# expected_verdict:` 注释一致）。输入/ROI/参考：

| 模块 | 格式/尺寸/源帧 | start/frame_count/warmup | ROI（name: x,y,w,h,role） | 参考 |
|---|---|---|---|---|
| 3dnr ×3 | NV12 limited bt709 64×48×6，stride 64/64 | 1 / 4 / 1 | `wall`: 0,0,40,48,primary；`moving`: 40,0,24,48,guard | 无 |
| hdr ×3 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `bright`: 8,8,48,24,primary；`dark`: 8,36,80,22,primary；`halo`: 56,8,24,24,guard | 无 |
| wdr ×3 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `bright`: 8,6,56,24,primary；`dark`: 8,38,80,20,primary；`halo`: 64,6,24,24,guard | 无 |
| alsc ×4 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `center`: 40,26,16,12,primary；`corner_tl/tr/br/bl` 四角各 16×12 primary | 无 |
| ccm ×3 | PPM 96×64×1 | 0 / 1 / 0 | `chart`: 0,0,96,64,primary | `ref.color_chart` PPM 96×64 单帧，6×4，inset=2 |
| demosaic ×3 | PPM 96×64×1 | 0 / 1 / 0 | `edges`: 8,8,48,40,primary；`fine_lines`: 60,8,28,40,guard | `ref.full_color` PPM 96×64 单帧 |

## 3. 本轮实测结果（CTest 71 项）

`scripts/build.ps1 -BuildDir build/qa -Clean`：配置/编译**零告警**；CTest 共 71 项：
**69 passed / 2 failed / 0 skipped**。既有 30 项（contract 1、io 4、3dnr 1、hdrwdr 2、synth 7、
alsc 1、ccm 2、demosaic 1、report 7、cli 4）全部通过；QA 41 项中 39 项通过、2 项失败（均仅对应
未解决的已知 W10-F1：`qa.chain.3dnr` 与 `qa.e2e.synthetic_3dnr_ghost`）。

| 测试 | 结果 | 证据 |
|---|---|---|
| `qa.expected_table` | 通过 | `86 checks, 0 failures`（19 例唯一性、6/5/1/6/1 分布、ROI 边界、参考表、32 项 E2E 清单） |
| `qa.file_interface` | 通过 | `3396 checks, 0 failures`（19 例生成/4 cwd/真实文件源/参考/ROI/预热/内容复算） |
| `qa.file_interface_other_cwd` | 通过 | 独立进程 cwd 全套：`3396 checks, 0 failures` |
| `qa.chain.3dnr` | 失败（已知 W10-F1） | `173 checks, 3 failures`：仅 `synthetic_3dnr_ghost` 冻结期望断言失败 |
| `qa.chain.hdrwdr` | 通过 | `382 checks, 0 failures` |
| `qa.chain.alsc` | 通过 | `227 checks, 0 failures`（4 例 + 负例，含新饱和守卫负向例） |
| `qa.chain.ccm` | 通过 | `140 checks, 0 failures` |
| `qa.chain.demosaic` | 通过 | `145 checks, 0 failures`（正例恢复 `improved/clean`，blur 保持 `improved_with_cost`） |
| `qa.e2e.setup` | 通过 | fixture 生成 19 例成功 |
| `qa.e2e.synthetic_*` 19 项 | 18 通过 / 1 失败 | 仅 `synthetic_3dnr_ghost` 失败（214 checks/3）；其余 18 个正常例全项通过 |
| `qa.e2e.neg_*` 13 项 | 13/13 通过 | 原 13 个负例未改、未放宽，全部通过 |

失败测试名（2）：`qa.chain.3dnr`、`qa.e2e.synthetic_3dnr_ghost`；两者均因 W10-F1 冻结期望
`improved_with_cost/cost` 与实际 `improved/clean` 不符，详见 §5.1。未收到 W3 修复 hash，故本轮
未合入 W3 修复。

## 4. 生成器与真实文件链（19 例）

`qa.file_interface` 通过真实 `isp_eval_synth` 可执行生成全部 19 例并只用 W2 文件源/core
pair reader 验证：19 个用例目录、63 个文件、总字节 704,255（与 `docs/synth.md` 冻结值一致）；
每例文件数 3（NV12：manifest + off/on）或 4（PPM：+ 参考），媒体字节精确；清单首行生成器标记/
`variant`/`expected_verdict` 注释与 QA 冻结表一致（含新例 `# variant: negative_saturation_guard`、
`# expected_verdict: unverified`）；`provenance=synthetic_selfcheck`、`switch_confirmed=yes`、相对
路径、ROI 表、有效参考（CCM/Demosaic，其余不存在）、源格式/尺寸/stride/range/matrix、逐帧 EOF/
reset、pair reader 预热与绝对帧号/像素对齐逐项核对。每例从 4 个不同 cwd 加载 manifest 并实际打开
A/B 与有效参考读取首帧；`qa.file_interface_other_cwd` 另行在独立 cwd 运行全套。全部 3396 项通过。

### 4.1 ALSC 新样本独立内容核验（通过）

QA 按契约 §1.3 独立复制 limited BT.709 → RGB8 换算（`qa_nv12_limited_bt709_rgb`）计算输出
luma（Rec.709 权重）、高光截断像素（`max(R,G,B) >= 250`）与 ROI 均值：

- `synthetic_alsc_overcorr`（新未饱和过补偿）：全帧 `clip=0`、`max(R,G,B)<250`、`maxY<235`；
  中心/四角 ROI `clip=0`、平均 luma `<245`；四角 Y 均值 >200 且 <235（实测 Y≈213.45），
  U/V 均值中性 128；四角亮度显著高于中心（角比中心亮 >40 luma code）；按输出 luma 复算最差角偏差
  A≈41.2%（范围 35–48）、B≈46.2%（范围 42–50），且 `B_dev > A_dev + 1.0pp`（W5 显著差阈值）与
  `overcomp > 3.0%`、`overcomp > A_over + 1.0pp`（W5 过补偿 cost 阈值）均成立——**不饱和且真实变坏**。
- `synthetic_alsc_overcorr_saturated`（保留原饱和数据）：四角 raw Y 均值 215–235（≈224.35），
  四角均达到 Y=235 上限、`max(R,G,B)=255`、输出截断比例 `>=5%`（每角均有 >10% 像素 Y=235），
  平均 luma 225–245，反向色偏方向（TL/TR/BL/BR）与旧公式一致；全帧存在大量截断像素。
  独立确认该样本确实饱和，必须被 W5 饱和守卫拒绝为 `unverified`，不得判优/改善。

### 4.2 Demosaic 新样本独立内容核验（通过）

- `full_color` 解析参考逐像素验证（斜边中性 200/56、细线 2px 交替 225/45、底部 6 色条）。
- A 臂与参考差异**仅在 `edges` ROI 内**（ROI 外 0 像素差，ROI 内 >0）；A edges 色度误差约 5.17、
  强假色像素 ≥100；A `fine_lines` 梯度 ≈86.67 且与参考一致。
- 正例 B 与 `full_color` 参考**全帧逐像素逐字节相同**（0 像素差），edges 色度误差 0/强假色 0，
  `fine_lines` 梯度等于参考/A（≈86.67，`<1e-9` 误差）——**无损细线**已独立确认。
- `synthetic_demosaic_blur` B 与参考差异**仅在 `fine_lines` ROI 内**（ROI 外 0 像素差，ROI 内 >0），
  edges 已清除假色（色度误差 <0.25、强假色 0），`fine_lines` 梯度塌缩至约 10（<0.3×参考且 >3）
  ——模糊反例仍保留真实边缘退化代价。

### 4.3 其余 18 例内容复核

原有 3DNR（A 墙强时域噪声/B 去噪、`_ghost` guard 前一帧亮条位置 B 均值 >110 拖尾、bar 位置
[0,6,12,18,12,6]）、HDR/WDR（A 亮部裁切 235/暗部压暗 20、正例 B 纹理恢复且 halo 干净、反例
dark 噪声/halo 过冲、nochange 逐字节相同）、CCM（参考 24 块冻结色表、A 误差 ~11.33、正例 B 误差
<3 无裁切、`neutral_cast` 中性行极差与白块 G 裁切）、ALSC A 暗角/色偏/正例平坦/无变化相同等解析
场景检查均继续通过（所有 3396 项 0 失败）。

## 5. 已知差异复核与状态

### 5.1 W10-F1：`synthetic_3dnr_ghost`（仍未解决；未收到 W3 修复 hash）

- 冻结预期：`improved_with_cost` / `cost` / `target_improved_with_side_effect_cost`。
- 实际（`qa.chain.3dnr` 与 `qa.e2e.synthetic_3dnr_ghost` 一致）：`improved` / `clean` /
  `target_improved`，`target_outcome=improved`。
- 诊断：`side_effect_note=motion_present: ghost_ratio=0.284(<0.30); detail_loss=18.6%(<20%); no freeze;
  primary_mean_shift=0.13(<=2.0 Y code)`；`guard_ghost_ratio` A=0 B=0.283615（低于 0.30）；
  `guard_detail_gradient` A=26.9418 B=21.9175（损失 18.65%，低于 20%）。
- 独立内容检查仍确认样本 guard 存在拖尾；本轮未改 W3 阈值或样本，保持预期失败待 W3 修复。

### 5.2 ALSC 过补偿/饱和原差异（W9 `bb5bf2f` 后已关闭）

- `synthetic_alsc_overcorr` 由 W9 改为未饱和反向亮度过补偿（§4.1）；W5 实际输出（CLI/报告与
  模块链一致）：`verdict=worse`、`verdict_reason=target_outcome_worse`、`side_effect=cost`、
  `side_effect_note=overcompensation(b=46.2% vs a=0.0%)`；指标
  `alsc_worst_corner_dev_pct a=41.215 b=46.2152 delta=5.00023`、`alsc_worst_overcomp_pct a=0
  b=46.2152`、`alsc_highlight_clip_pct a=0 b=0`、`alsc_center_luma a=154.813 b=157.292`；
  `qa.chain.alsc` 与 E2E 均通过（E2E 241 checks/0 failures）。
- `synthetic_alsc_overcorr_saturated`（新第 19 例，保留旧饱和数据）：W5 实际输出
  `verdict=unverified`、`verdict_reason=saturated_roi:corner_tl:arm_b`、`side_effect=unmeasured`、
  `side_effect_note=not measured: saturated_roi:corner_tl:arm_b`；7 项指标全部 `valid=false`、
  `invalid_reason` 均为同一饱和原因、A/B/delta 不输出数值。报告复核（`verify_full_report` 扩展）：
  summary 第 18 冻结键含 `verdict: unverified`/`side_effect: unmeasured`/冻结合成 `data_note`；
  metrics 行均为 `n/a` + `valid=false` + 原因匹配 `saturated_roi:corner_*:arm_b`；`metrics.csv`
  对应 7 行 `valid=false`、数值列空、`invalid_reason` 与 summary 一致；20 个 ROI crop 文件
  （off/on/ab/diff）逐字节与期望一致且无 `crop_error`；`synthetic_selfcheck` 标识保留。
  `qa.chain.alsc`（含模块级负例 + 4 正/反例）227 checks/0 failures，E2E 242 checks/0 failures。
- 结论：W9 修复后原 ALSC 已知差异关闭，新饱和负向例按契约 `unverified` 正确拒绝，未误放行。

### 5.3 Demosaic 正例差异（W9 `bb5bf2f` 后已关闭）

- `synthetic_demosaic` 正例：W7 实际输出 `verdict=improved`、`verdict_reason=target_improved`、
  `side_effect=clean`、`side_effect_note=clean: guard reference-edge pixels measured; ...`；
  `neutral_false_color a=21.6102 b=0`、`neutral_edge_error a=23.05 b=0`、`guard_sharpness a=90 b=90`、
  `guard_zipper a=0 b=0`、`guard_edge_error a=0 b=0`；`guard_color_error` 因 guard 无真实彩色像素
  合法无效（`no_real_color_pixels_in_guard_roi`）。`qa.chain.demosaic` 与 E2E 均通过（E2E
  193 checks/0 failures）。
- `synthetic_demosaic_blur`：保持 `improved_with_cost`/`cost`/`target_improved_with_side_effect_cost`，
  `side_effect_note=cost: guard_sharpness_drop guard_zipper_increase guard_edge_error_increase`；
  `guard_sharpness 90→10`、`guard_zipper 0→40.5063`、`guard_edge_error 0→80`；E2E 通过。
- 结论：Demosaic 正例样本污染修复后恢复无损细线/clean 结论，blur 仍保留明显清晰度代价；
  原已知差异关闭。

### 5.4 三项已知差异以外的新缺陷

本轮 71 项测试中除 W10-F1（`qa.chain.3dnr`、`qa.e2e.synthetic_3dnr_ghost`）外全部通过；13 个
负例、真实文件源与报告检查均未发现三项已知差异之外的新产品缺陷。本轮沿用上轮 QA 接入修正
（§6.3），仅扩展第 19 例完整文件/链/CLI 检查，未改产品/样本/冻结结论。

## 6. 13 个负例、报告与 QA 接入说明

### 6.1 13 个 CLI 负例全部通过（CTest `qa.e2e.neg_*` 13/13 Passed）

| CTest 名（`qa.e2e.` 前缀） | 构造 | 实际结果 |
|---|---|---|
| `neg_3dnr_switch_unconfirmed` | `switch_confirmed=no` | exit 0；unverified/`switch_not_confirmed`/unmeasured；crops 2 |
| `neg_3dnr_missing_guard` | 删除 `[roi.moving]` | exit 0；unverified/`side_effect_not_measured`/unmeasured；目标有效但不误放行；crops 1 |
| `neg_3dnr_missing_primary` | 删除 `[roi.wall]` | exit 0；unverified/`missing_primary_roi`/unmeasured；crops 1 |
| `neg_3dnr_sequence_out_of_range` | `start_frame=4, frame_count=4`（源 6 帧） | exit 0；unverified/`sequence_out_of_range: start_frame=4 frame_count=4 source_frames=6`；crops 2 |
| `neg_3dnr_ab_matrix_mismatch` | arm_b `matrix=bt601` | exit 0；unverified/`ab_mismatch: matrix bt709 != bt601`；`crop_error: ab_mismatch...`；csv 写出 |
| `neg_3dnr_roi_out_of_bounds` | `roi.moving width=25` | exit 0；unverified/`invalid_roi: ...`；wall crop + `crop_error: moving...` |
| `neg_3dnr_missing_media` | arm_b 缺失文件 | exit 3；stderr `open arm_b ... cannot open source file ...`；无输出目录/报告 |
| `neg_3dnr_truncated_media` | arm_b 截断 1 字节 | exit 3；stderr `nv12 file size mismatch: expected 27648 bytes, got 27647 bytes`；无输出目录/报告 |
| `neg_ccm_missing_reference` | 删除 `[ref.color_chart]` | exit 0；unverified/`missing_reference:color_chart`/unmeasured；5 指标 invalid；crops 1 |
| `neg_ccm_invalid_reference` | ref `valid=no` + reason | exit 0；unverified/`invalid_reference:color_chart:...`/unmeasured；5 指标 invalid；crops 1 |
| `neg_ccm_missing_ref_media` | ref 缺失文件 | exit 3；stderr `open reference 'ref.color_chart': ...`；无输出目录/报告 |
| `neg_demosaic_missing_reference` | 删除 `[ref.full_color]` | exit 0；unverified/`missing_reference:full_color`/unmeasured；1 指标 invalid；crops 2 |
| `neg_crop_frame_out_of_range` | 3DNR 例 `--crop-frame 4` | exit 3；stderr `crop_frame_offset must be less than manifest frame_count`；无输出目录/报告 |

所有 exit 0 负例的 summary 前 18 冻结键、`provenance: synthetic_selfcheck`、冻结合成 `data_note`、
CSV 与 summary 逐行一致、crop 行/文件 PPM 头尺寸、verdict 一致性（不误放行）均由 `qa.e2e` 断言
通过；exit 3 负例均无残留输出目录/报告，错误信息写 stderr。负例构造与期望与上轮完全一致。

### 6.2 报告与真实文件源

- `qa.file_interface` / `other_cwd` 各 3396 checks 通过（19 例真实文件链）。
- 18 个通过正常例（含新 overcorr/saturated 与 demosaic 正例）的 `summary.txt` 前 18 键、指标行/
  `metrics.csv` 一致性、每 ROI 的 `off/on/ab/diff` PPM 逐字节期望（`ab` 宽 `2*w+4`、灰条 128，
  `diff=|A-B|`，帧 `start_frame+crop_frame_offset`）全部通过；`synthetic_3dnr` 的 `--crop-frame 1`
  额外运行通过；所有报告保持 `synthetic_selfcheck` 与冻结 `data_note`。唯一失败例
  `synthetic_3dnr_ghost` 报告中除 verdict/reason/side_effect 3 项外，其余 summary/CSV/crops 断言
  均通过（214 checks 中仅 3 failures），报告层无额外缺陷。
- 新饱和负向例的未验证报告已验证正确标明无效数据（§5.2）：`verdict: unverified`、全部指标
  `valid=false` 且数值 `n/a`、CSV 数值列为空且 `invalid_reason` 一致、`side_effect: unmeasured`、
  原因与 `saturated_roi` 守卫匹配、crops 仍生成 20 个完整 PPM、无 `crop_error`。

### 6.3 上轮 QA 接入修正（保留）

- `tests/qa/qa_chain.c` 中 CCM 缺 `chart` ROI 负例改为重命名 chart 为 other_primary，避免删除唯一
  primary 被 core pair_reader_open 先拒绝（依据契约 §3/§5、`docs/ccm.md` §5.4）。
- finalize 一致性检查按契约 §4.2 规则 3/4 允许显式 unverified 原因保留（不弱化冻结预期断言）。
- 本轮未再改动产品/夹具，仅更新 `tests/qa` 19 例与 `docs/qa.md`。

## 7. 未测项与限制

- 本轮 71 项 CTest 全部实际运行（**0 skipped**）；31 项既有 QA E2E 加新增 1 项共 32 项 CLI
  E2E（19 正常 + 13 负例）全部执行。
- 已知未解决项：W10-F1 `synthetic_3dnr_ghost`（未收到 W3 修复 hash，冻结预期保持，2 项测试失败）。
- 未提供真实设备/真机数据集：全部结论仅针对 `synthetic_selfcheck` 合成自检，不构成真实 ISP/
  真机画质结论；未测真实传感器/ISP 管线/真实素材。
- 未用 MSVC 工具链（本机缺 Windows SDK，见 README）；仅本机 MinGW GCC 8.1.0 C11 验证。
- 未对 CLI `run` 成功路径 stdout 文本做规范断言；退出码/stderr 已对 4 个 exit 3 负例复核；
  未测试 13 个负例之外的任意畸形输入组合。

## 8. 文件与 QA 提交

- `tests/qa/CMakeLists.txt`、`qa_expected.h/.c`、`qa_util.h/.c`、`qa_filechain.h/.c`、
  `qa_chain.h/.c`、`qa_e2e.h/.c`、`test_qa.c`、`docs/qa.md`。
- 本轮 QA 提交（位于 merge `db38d3c` 之上，仅 `tests/qa/**` 与 `docs/qa.md`）为最终可供主线
  合入的分支 tip，具体 commit hash 见 交付记录；之前 QA 提交为 `b9254c6`、`bbeea05`。
