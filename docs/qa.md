# W10｜独立 QA 验收记录（首轮 + 全链复核）

本文记录 W10 独立 QA 的冻结预期、测试证据、已知差异复核、QA 接入自查修正与未测项。不改写
`docs/contract.md` 或任何模块文档；新增/修正代码只位于 `tests/qa/`，文档只修改本文。

## 1. 工作分支、合并与边界

- Worktree：`eval-qa`（本机专用 QA worktree）。
- 首轮：从既有基线 `db05505`（含 W3/W4）新建干净分支 `Lancerzzzz/eval-qa-w10`，本地无冲突合入
  W9 `3c775ce`（merge `7c8b9b8`）与 W2 `d674acb`（merge `2c6ac70`），QA 首提交
  `b9254c6`（仅新增 `tests/qa/**` 与 `docs/qa.md`）。
- 本轮：核实分支干净且包含 `b9254c6` 后，将完整构建的主线提交 `1c0df98` 本地无冲突合入
  QA 分支（merge commit `2310ff0`）；未修改主线、未 push、未改其他分支。
- 本轮 QA 接入自查修正（仅 `tests/qa/qa_chain.c`、`docs/qa.md`）为 merge `2310ff0` 之上的独立
  QA 提交；未改产品代码、夹具/样本、公共头/顶层 CMake、契约或冻结预期。
- 构建/测试均在独立构建目录 `build/qa/`（gitignore）内；工具链沿用 README：VS 2022 bundled
  CMake 3.22.22040401 + Ninja + CodeBlocks MinGW-w64 GCC 8.1.0，纯 C11（`CMAKE_C_STANDARD 11`、
  `C_EXTENSIONS OFF`）、`-Wall -Wextra -Wpedantic`、`-static`、零告警、零外部运行依赖。

复现命令（项目根目录）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -BuildDir build\qa -Clean
ctest --test-dir build\qa --output-on-failure
```

## 2. 冻结的 18 例端到端预期

真值由 `docs/contract.md` §3/§4/§8.2 与 `docs/synth.md` §3–§4 的解析场景定义整理并冻结在
`tests/qa/qa_expected.c`（`qa.expected_table` 校验完整性/唯一性/分布）；不从求值器输出反推预期。
W9 生成清单中的 `# expected_verdict:` 注释仅做一致性核对。已知三项异常（§5）均**保持冻结预期不变**。

| # | case_id | 模块 | 变体 | 预期结论 | 预期副作用 | 预期 verdict_reason（契约 §4.2） |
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
| 11 | `synthetic_alsc_overcorr` | alsc | side_effect（过补偿恶化） | `worse` | `cost` | `target_outcome_worse` |
| 12 | `synthetic_alsc_nochange` | alsc | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |
| 13 | `synthetic_ccm` | ccm | positive | `improved` | `clean` | `target_improved` |
| 14 | `synthetic_ccm_neutral_cast` | ccm | side_effect（中性偏色/裁切） | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| 15 | `synthetic_ccm_nochange` | ccm | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |
| 16 | `synthetic_demosaic` | demosaic | positive | `improved` | `clean` | `target_improved` |
| 17 | `synthetic_demosaic_blur` | demosaic | side_effect（模糊） | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| 18 | `synthetic_demosaic_nochange` | demosaic | nochange | `no_significant_change` | `clean` | `target_no_significant_change` |

分布：6 × `improved`、6 × `no_significant_change`、5 × `improved_with_cost`（拖尾、高光损失/噪声、
光晕、中性偏色、模糊）、1 × `worse`（ALSC 过补偿）。输入/ROI/参考冻结如下（`qa_expected.c` 逐项校验）：

| 模块 | 格式/尺寸/源帧 | start/frame_count/warmup | ROI（name: x,y,w,h,role） | 参考 |
|---|---|---|---|---|
| 3dnr ×3 | NV12 limited bt709 64×48×6，stride 64/64 | 1 / 4 / 1 | `wall`: 0,0,40,48,primary；`moving`: 40,0,24,48,guard | 无 |
| hdr ×3 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `bright`: 8,8,48,24,primary；`dark`: 8,36,80,22,primary；`halo`: 56,8,24,24,guard | 无 |
| wdr ×3 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `bright`: 8,6,56,24,primary；`dark`: 8,38,80,20,primary；`halo`: 64,6,24,24,guard | 无 |
| alsc ×3 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `center`: 40,26,16,12,primary；`corner_tl/tr/br/bl` 四角各 16×12 primary | 无 |
| ccm ×3 | PPM 96×64×1 | 0 / 1 / 0 | `chart`: 0,0,96,64,primary | `ref.color_chart` PPM 96×64 单帧，6×4，inset=2 |
| demosaic ×3 | PPM 96×64×1 | 0 / 1 / 0 | `edges`: 8,8,48,40,primary；`fine_lines`: 60,8,28,40,guard | `ref.full_color` PPM 96×64 单帧 |

## 3. 全链实测结果（CTest 70 项）

`scripts/build.ps1 -BuildDir build/qa -Clean`：配置/编译**零告警**；CTest 共 70 项：
**64 passed / 6 failed / 0 skipped**（均为 QA 测试，无未运行项）。既有 30 项（contract 1、io 4、
3dnr 1、hdrwdr 2、synth 7、alsc 1、ccm 2、demosaic 1、report 7、cli 4）全部通过。

QA 40 项中 34 项通过、6 项失败（均为 §5 三项已知差异的冻结预期断言，非新增缺陷）：

| 测试 | 结果 | 证据 |
|---|---|---|
| `qa.expected_table` | 通过 | `83 checks, 0 failures` |
| `qa.file_interface` | 通过 | `3208 checks, 0 failures`（18 例生成/4 cwd/真实文件源/参考/ROI/预热/内容复算） |
| `qa.file_interface_other_cwd` | 通过 | 进程 cwd 改为独立目录再跑全套：`3208 checks, 0 failures` |
| `qa.chain.3dnr` | 失败（已知 W10-F1） | `173 checks, 3 failures`：仅 `synthetic_3dnr_ghost` 冻结期望断言失败 |
| `qa.chain.hdrwdr` | 通过 | `382 checks, 0 failures`（HDR/WDR 6 例 + 负例） |
| `qa.chain.alsc` | 失败（已知 W10-F2） | `156 checks, 4 failures`：仅 `synthetic_alsc_overcorr` 冻结期望断言失败 |
| `qa.chain.ccm` | 通过 | `140 checks, 0 failures`（3 例 + 缺开关/序列越界/缺参考/无效参考/缺 chart ROI 负例） |
| `qa.chain.demosaic` | 失败（已知 W10-F3） | `145 checks, 3 failures`：仅 `synthetic_demosaic` 冻结期望断言失败 |
| `qa.e2e.setup` | 通过 | fixture 生成 18 例成功 |
| `qa.e2e.synthetic_*` 18 项 | 15 通过 / 3 失败 | 15 个非已知例全项通过；失败 3 项为已知 ghost（214 checks/3）、alsc_overcorr（219/3）、demosaic（193/3） |
| `qa.e2e.neg_*` 13 项 | 全部通过 | 13/13 负例（见 §6） |

失败测试名：`qa.chain.3dnr`、`qa.chain.alsc`、`qa.chain.demosaic`、
`qa.e2e.synthetic_3dnr_ghost`、`qa.e2e.synthetic_alsc_overcorr`、`qa.e2e.synthetic_demosaic`。

## 4. QA 接入自查与修正（仅 `tests/qa/qa_chain.c`，依据契约）

全链首次运行出现 7 项失败（其中 `qa.chain.ccm` 1 项、`qa.chain.alsc` 多 1 条 finalize 断言）。
经核对，二者均为 QA 接入代码自身对契约的理解/构造缺陷，不是产品缺陷；已在 `tests/qa/qa_chain.c`
独立修正并保留全部冻结预期断言（修正后 64 passed / 6 failed）：

1. **CCM 缺 `chart` ROI 负例构造错误**（原 `qa.chain.ccm` 139 checks/1 failure）：
   原测试直接删除 `[roi.chart]`，而 `synthetic_ccm` 只有这一个 primary ROI，导致 core
   `isp_eval_pair_reader_open` 在进入 CCM 求值器之前就以 `missing_roi` 拒绝（契约 §5 要求
   pair reader 先校验至少一个 primary ROI）。`docs/ccm.md` §5.4 定义的模块级原因是
   `missing_roi:chart`，前提是 pair reader 能通过（仍有其他 primary ROI）。修正：将该负例改为
   把 `chart` 重命名为 `other_primary`（保留 primary 角色与合法坐标），实际走到 CCM 的缺 chart
   检查；模块返回 `missing_roi:chart`，`qa.chain.ccm` 变为 `140 checks, 0 failures`。
2. **finalize 一致性模型未允许显式未验证原因保留**（原 `qa.chain.alsc` 多 1 条假失败）：
   契约 §4.2 规则 3/4 规定目标指标无效或 `target_outcome=inconclusive` 时结果为 `unverified`，
   **保留模块显式原因**，无显式原因才用 `target_metric_invalid:...` / `target_outcome_inconclusive`。
   原 QA 检查把任何 inconclusive 的 `verdict_reason` 都强制为通用 `target_outcome_inconclusive`，
   因此在 ALSC overcorr 已知异常（显式原因 `saturated_roi:corner_tl:arm_b`）上产生一条额外误报。
   修正：仅在派生结论为 `unverified` 时要求原因非空（`side_effect_not_measured` 仍要求精确匹配），
   其余结论仍要求 verdict 与 `verdict_reason` 精确符合冻结规则。ALSC overcorr 的冻结预期
   `worse`/`cost`/`target_outcome_worse` 断言原样保留并继续失败（3→4 条中的其余 4 条均为已知差异）。

除上述 QA 接入修正外，未修改任何产品或夹具/样本，未弱化任何冻结判据。

## 5. 已知三项差异复核（保持冻结预期，不修产品/样本）

### 5.1 W10-F1：`synthetic_3dnr_ghost`（已知，待 W3/W9 分派结论）

- 冻结预期：`improved_with_cost` / `cost` / `target_improved_with_side_effect_cost`。
- 实际（`qa.chain.3dnr` 与 `qa.e2e.synthetic_3dnr_ghost` 一致）：`improved` / `clean` /
  `target_improved`，`target_outcome=improved`。
- 诊断：`side_effect_note=motion_present: ghost_ratio=0.284(<0.30); detail_loss=18.6%(<20%); no freeze;
  primary_mean_shift=0.13(<=2.0 Y code)`；`guard_ghost_ratio` A=0 B=0.283615（低于 W3 门限 0.30）；
  `guard_detail_gradient` A=26.9418 B=21.9175（损失 5.02424/26.9418≈18.65%，低于 20% 门限）。
- 独立事实：`qa.file_interface` 已确认该样本 guard 在计分帧前一帧亮条位置 B 均值 >110（正例 <70），
  拖尾真实存在。

### 5.2 W10-F2：`synthetic_alsc_overcorr`（已知，已分派）

- 冻结预期：`worse` / `cost` / `target_outcome_worse`。
- 实际（`qa.chain.alsc` 与 `qa.e2e.synthetic_alsc_overcorr` 一致）：`unverified` /
  `unmeasured` / `saturated_roi:corner_tl:arm_b`，`target_outcome=inconclusive`；7 项指标均
  `valid=false`，原因同为 `saturated_roi:corner_tl:arm_b`。
- 说明：样本 `_overcorr` 四角 B 亮度设计约 224、范围含 limited 上限 235 裁切；W5 将角 ROI
  高光截断/饱和视为输入饱和拒绝评估，与 W9 期望 `worse` 不一致（已知差异；QA 不改样本/阈值）。

### 5.3 W10-F3：`synthetic_demosaic`（已知，已分派）

- 冻结预期：`improved` / `clean` / `target_improved`。
- 实际（`qa.chain.demosaic` 与 `qa.e2e.synthetic_demosaic` 一致）：`improved_with_cost` / `cost` /
  `target_improved_with_side_effect_cost`，`target_outcome=improved`；
  `side_effect_note=cost: guard_zipper_increase guard_edge_error_increase`。
- 指标诊断：`neutral_false_color` A=21.6102 B≈0；`neutral_edge_error` A=23.05 B=0.625；
  `guard_sharpness` A=90 B=90.4817；`guard_zipper` A=0 B=0.90555；`guard_edge_error` A=0 B=0.683654；
  `guard_color_error` 无效原因 `no_real_color_pixels_in_guard_roi`（W7 guard 拉链/边缘误差在正例
  ±1 细纹上触发 cost，与 W9 期望 clean 不一致；已知差异）。

### 5.4 除三项已知差异外的结论

对剩余 15 个正常例、全部 13 个负例、`qa.file_interface*` 真实文件源与报告内容逐项复核，
**未发现三项已知差异以外的新产品缺陷**；全链中暴露的 `qa.chain.ccm` 失败与 ALSC 额外 finalize
断言均为 §4 的 QA 接入缺陷，已独立修正。

## 6. 13 个负例、实际文件源与报告复核

### 6.1 13 个 CLI 负例全部通过（CTest `qa.e2e.neg_*` 13/13 Passed）

| CTest 名（`qa.e2e.` 前缀） | 构造 | 实际结果 |
|---|---|---|
| `neg_3dnr_switch_unconfirmed` | `switch_confirmed = no` | exit 0；verdict `unverified`，reason `switch_not_confirmed`，side `unmeasured`；summary/csv/crops 合法（2 crop） |
| `neg_3dnr_missing_guard` | 删除 `[roi.moving]` | exit 0；reason `side_effect_not_measured`，side `unmeasured`；guard 指标 invalid `missing_roi:guard`；目标有效但不误放行；crops 1（wall） |
| `neg_3dnr_missing_primary` | 删除 `[roi.wall]` | exit 0；reason `missing_primary_roi`，side `unmeasured`；crops 1（moving）；全部指标 invalid |
| `neg_3dnr_sequence_out_of_range` | `start_frame=4, frame_count=4`（源 6 帧） | exit 0；reason `sequence_out_of_range: start_frame=4 frame_count=4 source_frames=6`；side `unmeasured`；crops 2（报告取帧 4 在源内） |
| `neg_3dnr_ab_matrix_mismatch` | arm_b `matrix=bt601` | exit 0；reason `ab_mismatch: matrix bt709 != bt601`；side `unmeasured`；summary 含 `crop_error: ab_mismatch: matrix bt709 != bt601`，csv 仍完整写出（7 行） |
| `neg_3dnr_roi_out_of_bounds` | `roi.moving width=25` | exit 0；reason `invalid_roi: roi 'moving' out of bounds (64x48 frame)`；side `unmeasured`；crops 含 wall 1 行 + `crop_error: moving: invalid_roi...` |
| `neg_3dnr_missing_media` | arm_b path 指向不存在文件 | exit 3；stderr `isp_eval: error: open arm_b ... cannot open source file ...`；未写出输出目录/报告 |
| `neg_3dnr_truncated_media` | arm_b 截掉最后 1 字节 | exit 3；stderr `nv12 file size mismatch: expected 27648 bytes, got 27647 bytes`；无输出目录/报告 |
| `neg_ccm_missing_reference` | 删除 `[ref.color_chart]` | exit 0；reason `missing_reference:color_chart`；side `unmeasured`；5 指标 invalid 原因一致；crops 1 |
| `neg_ccm_invalid_reference` | ref 改为 `valid=no` + reason | exit 0；reason `invalid_reference:color_chart:qa negative: reference marked invalid for QA test`；side `unmeasured`；5 指标 invalid；crops 1 |
| `neg_ccm_missing_ref_media` | ref path 指向不存在文件 | exit 3；stderr `isp_eval: error: open reference 'ref.color_chart': cannot open source file ...`；无输出目录/报告 |
| `neg_demosaic_missing_reference` | 删除 `[ref.full_color]` | exit 0；reason `missing_reference:full_color`；side `unmeasured`；1 指标 invalid；crops 2 |
| `neg_crop_frame_out_of_range` | 3DNR 例传 `--crop-frame 4` | exit 3；stderr `crop_frame_offset must be less than manifest frame_count`；无输出目录/报告 |

所有 exit 0 负例的 summary 前 18 冻结键、`provenance: synthetic_selfcheck`、冻结 `data_note`、CSV
逐行与 summary 一致性、crop 行/文件 PPM 头尺寸、verdict 一致性（不误放行）均由
`qa.e2e` 断言通过；实机抽查上述输出与断言一致。exit 3 负例均无残留输出目录/报告，CLI 错误信息
写 stderr（上表由直接运行 CLI 复核）。

### 6.2 真实文件源与报告

- `qa.file_interface` / `qa.file_interface_other_cwd` 各 3208 checks 通过：真实 `isp_eval_synth`
  生成 18 例（60 文件、684,404 字节），逐例从 4 个不同 cwd 加载 manifest、打开媒体与有效参考、
  核对格式/尺寸/stride/range/matrix/帧数/EOF/reset、ROI 表、参考内容（CCM 24 色块表与 Demosaic
  解析全色图）、pair reader 预热标记/帧号/像素对齐，以及各模块解析场景内容复算（A/B 相同性、
  3DNR 拖尾/时域噪声、HDR/WDR 裁剪/纹理/光晕、ALSC 亮度色偏/过补偿、CCM 色差/中性偏色/裁切、
  Demosaic 假色/细线清晰度）。
- 报告层：15 个非已知正常例的 `qa.e2e.synthetic_*` 全项通过——`summary.txt` 前 18 键逐项匹配
  manifest/契约、`metrics:` 行格式与数值、`metrics.csv` 精确表头/无 BOM/无 CR/与 summary 逐行
  一致、每 ROI 的 `off/on/ab/diff` PPM 与独立按 core 契约换算的期望图像**逐字节一致**（`ab`
  宽 `2*w+4`、中间 4 像素灰条 128，`diff` 为通道绝对差，帧为 `start_frame+crop_frame_offset`）；
  `synthetic_3dnr` 额外 `--crop-frame 1` 运行与 offset 0 差异/期望帧逐字节验证通过；所有报告保留
  `provenance: synthetic_selfcheck` 与冻结合成 `data_note`，无真机声明。
- 3 个已知差异例（ghost/alsc_overcorr/demosaic）的 E2E 仅 verdict/reason/side_effect 3 项断言失败
  （各 `214/219/193 checks` 中恰好 3 failures），其余 summary 结构/CSV/crops 逐字节/ROI 并排差异图/
  synthetic 声明检查均通过，说明报告层本身未发现额外缺陷。
- 两个含 `crop_error` 的负例（ab_matrix_mismatch、roi_out_of_bounds）符合契约 §6.1：summary/csv
  仍写出、返回成功、`crop_error` 原因明确。

## 7. 未测项与限制

- 本轮 70 项 CTest 全部实际运行（**0 skipped**），31 项 CLI E2E（18 正常 + 13 负例）全部执行。
- 仍待分派修复的已知三项差异（3DNR ghost、ALSC overcorr、Demosaic 正例）保持冻结预期失败，未在
  QA 修改产品/样本；待 W3/W5/W7/W9 根据协调结论修复后重跑回归。
- 未提供真实设备/真机数据集：全部结论仅针对 `synthetic_selfcheck` 合成自检，不构成真实 ISP/
  真机画质结论；未测真实传感器噪声/ISP 管线/真实素材。
- 未用 MSVC 工具链（本机缺 Windows SDK，见 README）；仅本机 MinGW GCC 8.1.0 C11 纯标准库验证。
- 未对 CLI 输出到 stdout 的文本（`run` 模式）做规范断言，也未测试除本 QA 表 13 项外的任意畸形
  输入组合；退出码/stderr 已对 4 个 exit 3 负例人工复核。

## 8. 文件与 QA 提交

- `tests/qa/CMakeLists.txt`、`qa_expected.h/.c`、`qa_util.h/.c`、`qa_filechain.h/.c`、
  `qa_chain.h/.c`、`qa_e2e.h/.c`、`test_qa.c`：纯 C11 QA 套件（首轮提交 `b9254c6`）。
- 本轮仅修正 `tests/qa/qa_chain.c`（§4 两处 QA 接入缺陷）与更新 `docs/qa.md`，作为 merge
  `2310ff0` 之上的独立 QA 提交；最终可供复核的 QA commit 见 交付记录。
