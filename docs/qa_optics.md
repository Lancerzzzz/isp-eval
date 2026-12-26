# v0.3.0 独立 QA：五模块光学/前级 CLI 验收（`tests/qa_optics`）

本文记录 v0.3 新增五项模块（`obc`、`lsc`、`crosstalk`、`false_color`、`pfc`）的独立
文件级命令行验收：冻结预期、样本像素/ROI/清单/模块身份/报告/局部图校验、负例、
最终实际构建与测试结果、历史差异关闭记录及验收边界。验收框架与冻结表位于
`tests/qa_optics/**`，覆盖 `synthetic_obc_crushed` 与局部暗阶压缩的
`synthetic_obc_sidefx`；实现/样本修复由对应模块完成，QA 未放宽阈值或按
求值器输出反向修改冻结预期。

## 1. 验收范围与边界

- 验收对象为 v0.3.0 公共接口、`obc`/`lsc`/`crosstalk`/`false_color`/`pfc` 五个模块实现、
  16 例 `isp_eval_synth_optics` 样本与 `tests/qa_optics` 冻结表；验收结果作为 v0.3.0
  发布验收依据。
- 本套件仅使用真实 CLI、真实文件源与只读编译 `../qa/qa_util.c` 通用辅助函数，不改已有
  `tests/qa/` 断言；纯 C11 + CMake/CTest，无运行时外部依赖，临时输出仅写入项目 `build/`
  （已 gitignore）。
- 验收对象是**输出域文件级 A/B 症状与判定链路**，不是 ISP 内部实现或真机画质验收；全部
  样本为 `synthetic_selfcheck`，不声称真实设备改善。

## 2. 冻结的 16 例与核对内容

冻结表在 `tests/qa_optics/qa_optics_expected.c`，由 `qa_optics.expected_table` 校验
（3 checks / 0 failures）：5 模块 × 3 行为 + `obc` 第 16 例 `synthetic_obc_crushed`，
预期与 `docs/synth_optics.md` §3 一致：

| 模块 | 正面 `synthetic_<id>` | 副作用 `synthetic_<id>_sidefx` | 无变化 `synthetic_<id>_nochange` |
|---|---|---|---|
| `obc` | `improved / clean / target_improved` | `improved_with_cost / cost / target_improved_with_side_effect_cost` | `no_significant_change / clean / target_no_significant_change` |
| `lsc` | `improved / clean / target_improved` | `improved_with_cost / cost / target_improved_with_side_effect_cost` | `no_significant_change / clean / target_no_significant_change` |
| `crosstalk` | `improved / clean / target_improved` | `improved_with_cost / cost / target_improved_with_side_effect_cost` | `no_significant_change / clean / target_no_significant_change` |
| `false_color` | `improved / clean / target_improved` | `improved_with_cost / cost / target_improved_with_side_effect_cost` | `no_significant_change / clean / target_no_significant_change` |
| `pfc` | `improved / clean / target_improved` | `improved_with_cost / cost / target_improved_with_side_effect_cost` | `no_significant_change / clean / target_no_significant_change` |
| `obc` | 追加 `synthetic_obc_crushed`：`worse / cost / target_outcome_worse`（原严重截黑数据） | — | — |

每个正常例均用真实 `isp_eval_synth_optics --out <work>/samples` 生成、真实
`isp_eval run --manifest <abs> --out <dir>` 执行，并独立核对：

- **清单/身份**：恰好 16 个 `manifest.ini`、48 个文件、314,276 字节（32 个媒体文件各
  9,216 字节；`lsc` 每例 2 媒体/5 ROI）；schema 1、`provenance=synthetic_selfcheck`、
  `switch_confirmed=yes`、单帧 96×64 NV12 limited BT.709、stride 96/96、相对媒体路径、
  `source_id=isp-eval-synth-optics/0.3.0/<case_id>`、无 `[ref.*]`、标记注释与
  `# expected_verdict:` 均与冻结表一致。
- **ROI**：`obc` `black(8,8,40,48 primary)` + `shadows(56,8,32,48 guard)`；`lsc` 五个
  `primary`（`center` + 四角 `corner_tl/tr/bl/br`，无 guard）；`crosstalk`
  `maze/texture`；`false_color` `neutral_edges/color_detail`；`pfc` `fringe/purple`；
  全部偶数对齐、不越界、不重叠且面积 ≥192 像素。
- **样本像素**：独立读取真实文件源，核对 OBC 四阶/局部暗阶/截黑、LSC 角/中心与色偏、
  crosstalk 格纹/纹理与模糊、false_color 假彩/真彩条、pfc 紫边/真紫物体等固定值；历史
  差异修复后的像素数据与 `docs/synth_optics.md` 一致。
- **报告/指标**：summary 冻结 18 行键值与 manifest 一致、`provenance`/`data_note` 为
  合成声明；各模块指标数/顺序/ID/role/direction/unit 与文档一致（`obc` 7、`lsc` 7、
  `crosstalk` 8、`false_color` 9、`pfc` 9）；`lsc` 无 `alsc_*` 泄漏；summary 与
  `metrics.csv` 逐项一致（无 BOM/纯 LF/11 列/RFC4180/`delta=b-a`/无效指标空值+原因）；
  摘要符合契约 §4.2 `finalize` 规则；所有 16 例指标均为 `valid=true`。
- **局部图**：每个 ROI 精确 `crop:` 行与 4 个 PPM（`off/on/ab/diff`）逐字节核对；QA
  独立按契约 §1.3 做 limited BT.709→RGB8（最近邻色度、+0.5 截断），`ab` 宽 `2*w+4`
  中间 4 列 `(128,128,128)`、`diff=|A-B|`；正常例无 `crop_error`。

## 3. 负例（共 29 次运行）

每模块从“目标改善”样本复制目录后构造，均用真实 CLI；**任何负例不得判为
`improved`/`improved_with_cost`**，并校验 summary/CSV/provenance/模块身份与剩余 ROI
局部图：

| 模块 | 负例 | 构造与预期 |
|---|---|---|
| `obc`/`crosstalk`/`false_color`/`pfc`（各 6 项） | `switch_unconfirmed` | `switch_confirmed=no` → exit 0，`unverified`/`switch_not_confirmed`/`unmeasured`，全部 ROI crop 完整 |
| 同上 | `missing_primary` | 删除全部 primary ROI → exit 0，`unverified`/`missing_primary_roi`/`unmeasured`，仅剩 guard crop 完整 |
| 同上 | `missing_guard` | 删除全部 guard ROI → exit 0，`unverified`/`unmeasured`；原因含 `side_effect_not_measured` 或 `missing_roi:guard`（历史未触发例外已随边缘修复解决），仅剩 primary crop 完整 |
| 同上 | `truncated_media` | arm_b 媒体截断 1 字节 → exit 3，不创建输出目录/报告 |
| 同上 | `missing_media` | 删除 arm_b 媒体文件 → exit 3，不创建输出目录/报告 |
| 同上 | `ab_matrix_mismatch` | arm_b `matrix` 改 `bt601` → exit 0，`unverified`/`ab_mismatch`/`unmeasured`，summary/CSV/provenance 仍写出 |
| `lsc`（5 项） | `switch_unconfirmed` / `missing_required_corner_tl` / `truncated_media` / `missing_media` / `ab_matrix_mismatch` | 缺 `corner_tl` 时 exit 0、`unverified`/`missing_roi:corner_tl`/`unmeasured`、仅剩 4 个 primary crop 完整；其余同上 |

负例结果：**29/29 全部通过**，无任何负例被判提升；报告/CSV/局部图校验全部通过。

## 4. 最终构建、CTest 与全量实跑结果

全量验收执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

- 配置/编译：**零告警**，`isp_eval CLI: all dependency targets available (full build)`。
- 完整 CTest：**122 total / 122 passed / 0 failed / 0 skipped**（纯 C11/CMake/CTest）。
  - 既有 116 项（含原 93 项、v0.3 公共契约/CLI 2 项、`obc`/`lsc`/`crosstalk`/`false_color`/`pfc`
    模块自测 11 项与 `synth_optics` 10 项）全部通过。
  - 新增 `qa_optics` 6 项全部实际执行并通过：
    - `qa_optics.expected_table`：3 checks / 0 failures；
    - `qa_optics.obc`：**2180 checks / 0 failures**（4 正常例 + 6 负例）；
    - `qa_optics.lsc`：**1824 checks / 0 failures**（3 正常例 + 5 负例）；
    - `qa_optics.crosstalk`：**1934 checks / 0 failures**（3 正常例 + 6 负例）；
    - `qa_optics.false_color`：**2139 checks / 0 failures**（3 正常例 + 6 负例）；
    - `qa_optics.pfc`：**2139 checks / 0 failures**（3 正常例 + 6 负例）。
- 集成验收全量实际 CLI 实跑（独立于 CTest 的汇总核对）：
  - **50 个合成样本**（19 个 v0.1 历史 + 15 个 v0.2 detail + 16 个 v0.3 optics）全部通过
    模块名/判定/有效指标/合成声明/局部图结构核对，覆盖 **16 个模块**、**124 个 ROI
    局部图集 / 496 个 PPM 文件**，无 `crop_error`；
  - **67 个负例**（13 个原 QA 负例 + 25 个 qa_detail 负例运行 + 29 个 qa_optics 负例运行）
    全部通过，无负例被判提升；
  - 历史 19 例与 34 例检查保持原预期，v0.2.0 发布内容未修改。

## 5. 历史差异与关闭记录

| 历史差异 | 根因 | 解决方式与验证结果 |
|---|---|---|
| `synthetic_obc_sidefx` 曾得 `worse`，原严重截黑样本与“改善有代价”预期混用 | 原样本把 guard 全部截黑，按 OBC 严重截黑/细节损失规则判 `WORSE` | 将原严重截黑媒体独立为第 16 例 `synthetic_obc_crushed`（`worse / cost / target_outcome_worse`），`synthetic_obc_sidefx` 改为仅最暗 8px 带 20→22 局部压缩（无截黑、细节损失 13.3975%）→ `improved_with_cost`；QA 冻结表及像素/指标断言同步覆盖，全部通过，未改 OBC 阈值或放宽原有 15 例/29 负例 |
| `false_color` 3 例曾均 `unverified / scene_not_triggered:insufficient_neutral_edges` | 旧实现以 2×2 块内亮度范围建边缘掩码，样本 2×2 棋盘变化位于块边界之间，`edge_cells=0` | 采用局部亮度窗口最大相邻梯度 + 一个色度样点边缘支撑，并按 ROI RMS 邻域梯度定义 `primary_luma_edge_strength`；`docs/false_color.md` 与模块测试同步更新；3 例恢复为 `improved`、`improved_with_cost`、`no_significant_change`，9 项指标全部有效，`qa_optics.false_color` 2139 checks/0 failures |
| `pfc` 3 例曾均 `unverified / scene_not_triggered:insufficient_edge_samples` | 旧实现以 2×2 块内亮度范围建边缘掩码，亮暗边界落在 2×2 块之间，`edge_cells<4` | 采用同一局部亮度窗口最大相邻梯度 + 色度样点边缘支撑修复，`docs/pfc.md` 与模块测试同步更新；3 例恢复为 `improved`、`improved_with_cost`、`no_significant_change`，9 项指标全部有效，`qa_optics.pfc` 2139 checks/0 failures |

以上差异全部关闭；未修改生成器样本数据来迎合求值器，也未修改 QA 冻结期望或降低阈值来
通过。修复后 `qa_optics` 与 `synth_optics` 独立像素检查、CLI 报告与局部图校验均一致。

## 6. 验收结论、边界与保留限制

- **验收结论**：v0.3.0 的五个输出域评估模块、16 例光学合成样本、独立 QA optics 以及
  既有 v0.1/v0.2 回归全部通过；全量构建零告警，CTest **122/122 通过、0 skipped**，
  50 样本与 67 负例实际 CLI 核对通过，历史差异均已解决。该结果作为 v0.3.0 发布验收
  依据，不代表真机画质。
- **功能边界**：`obc`/`lsc`/`crosstalk`/`false_color`/`pfc` 仅针对 schema 1 单帧 NV12
  输出上的可观测症状与 guard 副作用（`primary`/`guard` 两类 ROI）；**不能认证 RAW 内部
  OBC/LSC/串扰/去伪彩/PFC 处理、寄存器、通道标定或增益变化**，4:2:0 原生 UV 也不能证明
  传感器/去马赛克根因。阈值均为项目经验值，不是行业标准或真机验收门限。
- **合成边界**：全部 50 个样本与 67 个负例均为合成自检（`provenance = synthetic_selfcheck`），
  报告保留冻结 `data_note`；真实同源素材、真实 ISP 输出与真机画质改善仍**未验证**，后续
  需用真实同一场景 OFF/ON 输出另行验证，不得把本报告表述为实机改善。
- **保留限制**：`lsc` 沿用 ALSC 的五 primary 平面场约定（无独立 guard）；`false_color`/
  `pfc` 受原生 4:2:0 色度采样与 A 固定边缘掩码限制，平坦/低幅色度、非紫色方向或真实细彩
  纹理可能按 `scene_not_triggered` 转 `UNVERIFIED`（保守不判提升）；`obc` 截黑/暗阶、`lsc`
  局部噪声/过补偿等仍依赖场景 ROI 合理性；真实设备上需复核经验阈值与素材覆盖。
