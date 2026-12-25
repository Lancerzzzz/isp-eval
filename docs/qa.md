# W10｜独立 QA 验收记录（首轮：生成器/文件接口验证 + 冻结 18 例预期）

本文只记录 W10 独立 QA 的验收范围、冻结预期、测试证据、发现的问题与未测项；不改写
`docs/contract.md` 或任何模块文档。所有新增测试代码只位于 `tests/qa/`，文档只新增本文。

## 1. 工作分支与边界

- Worktree：`eval-qa`（本机专用 QA worktree）。
- 从既有基线 `db05505`（已含 W3 3DNR、W4 HDR/WDR）新建干净分支 `Lancerzzzz/eval-qa-w10`。
- 按要求只在本分支本地合入两条既有提交（无冲突）：
  - `3c775ce` W9 合成自检样本生成器 → merge commit `7c8b9b8`；
  - `d674acb` W2 manifest 解析与 NV12/PPM 文件源 → merge commit `2c6ac70`。
- 未修改其他分支、未 push、未改主工作区、未改产品代码/样本/公共头/顶层 CMake/契约。
- QA 新增提交只包含 `tests/qa/**` 与 `docs/qa.md`；顶层 `CMakeLists.txt` 通过固定子目录列表自动
  挂载 `tests/qa/CMakeLists.txt`，主线只挑 QA 提交即可，不混入 W2/W9 其他分支代码。
- 构建/测试均在独立构建目录 `build/qa/`（已 gitignore）内；未安装/下载任何东西、未改全局配置。
  工具链沿用 README：VS 2022 bundled CMake 3.22.22040401 + Ninja + CodeBlocks MinGW-w64 GCC 8.1.0，
  纯 C11（`CMAKE_C_STANDARD 11`、`C_EXTENSIONS OFF`）、`-Wall -Wextra -Wpedantic`、`-static`。

复现命令（在项目根目录执行）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -BuildDir build\qa
ctest --test-dir build\qa --output-on-failure
```

## 2. 冻结的 18 例端到端预期

预期真值由 `docs/contract.md` §3/§4/§8.2 与 `docs/synth.md` §3–§4 的解析场景定义人工整理，冻结在
`tests/qa/qa_expected.c` 的 QA 表中（并有 `qa.expected_table` 自检完整性与唯一性）；**不从任何
求值器/分析器输出反推预期**。`tests/qa` 同时检查 W9 生成清单里的 `# expected_verdict:` 注释与该
表一致，作为一致性核对而非真值来源。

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

分布：6 × `improved`（各模块正例）、6 × `no_significant_change`（各模块 A/B 逐字节相同）、
5 × `improved_with_cost`（拖尾、高光损失/噪声、光晕、中性偏色、模糊）、1 × `worse`（ALSC 过补偿）。
各例输入/ROI/参考冻结如下（同样在 `qa_expected.c` 中逐项硬编码校验）：

| 模块 | 格式/尺寸/源帧 | start/frame_count/warmup | ROI（name: x,y,w,h,role） | 参考 |
|---|---|---|---|---|
| 3dnr ×3 | NV12 limited bt709 64×48×6，stride 64/64 | 1 / 4 / 1 | `wall`: 0,0,40,48,primary；`moving`: 40,0,24,48,guard | 无 |
| hdr ×3 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `bright`: 8,8,48,24,primary；`dark`: 8,36,80,22,primary；`halo`: 56,8,24,24,guard | 无 |
| wdr ×3 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `bright`: 8,6,56,24,primary；`dark`: 8,38,80,20,primary；`halo`: 64,6,24,24,guard | 无 |
| alsc ×3 | NV12 limited bt709 96×64×1，stride 96/96 | 0 / 1 / 0 | `center`: 40,26,16,12,primary；`corner_tl/tr/br/bl` 四角各 16×12 primary | 无 |
| ccm ×3 | PPM 96×64×1 | 0 / 1 / 0 | `chart`: 0,0,96,64,primary | `ref.color_chart` PPM 96×64 单帧，6×4，inset=2 |
| demosaic ×3 | PPM 96×64×1 | 0 / 1 / 0 | `edges`: 8,8,48,40,primary；`fine_lines`: 60,8,28,40,guard | `ref.full_color` PPM 96×64 单帧 |

## 3. 首轮实测结果汇总

构建：`scripts/build.ps1 -BuildDir build/qa` 配置/编译零告警；CTest 共注册 53 项：18 通过、
1 失败、34 跳过/未运行（3 项缺模块 target + 31 项缺 CLI）。其中既有 14 项（contract/io/3dnr/
hdrwdr/synth）全部通过。

| 测试 | 结果 | 证据 |
|---|---|---|
| `qa.expected_table` | 通过 | `83 checks, 0 failures`（18 例唯一性、6/5/1/6 分布、ROI 边界、参考表、31 项 E2E 清单） |
| `qa.file_interface` | 通过 | `3208 checks, 0 failures`（18 例生成/4 cwd/文件源/参考/ROI/预热/内容） |
| `qa.file_interface_other_cwd` | 通过 | 进程 cwd 设为 `build/qa/tests/qa/file_iface_other/elsewhere` 再跑全套：`3208 checks, 0 failures` |
| `qa.chain.3dnr` | **失败（W10-F1）** | `173 checks, 3 failures`；仅 `synthetic_3dnr_ghost` 预期 `improved_with_cost` 实得 `improved`（详见 §5） |
| `qa.chain.hdrwdr` | 通过 | `382 checks, 0 failures`（HDR/WDR 6 例 + 缺开关/序列越界/缺 bright ROI 负例） |
| `qa.chain.alsc` / `.ccm` / `.demosaic` | 跳过（未运行） | 本分支未合入 W5/W6/W7 模块库，driver 明确打印 `UNRUN ...` 并返回 77，CTest 标 `***Skipped` |
| 31 项 `qa.e2e.*` | 跳过（未运行） | 本分支未合入 W1 CLI（`isp_eval` target 不存在），CMake 按同名单注册并 `SKIP_RETURN_CODE 77`，CTest 标 `***Skipped` 且汇总列为 "did not run" |

直接复跑样例（本机已验证输出）：

```powershell
# 文件接口（3208 checks, 0 failures）
.\build\qa\tests\qa\isp_eval_test_qa.exe --mode file-interface `
  --synth .\build\qa\tools\synth\isp_eval_synth.exe --work .\build\qa\qa_manual_file_iface

# 3dnr 真链（复现 W10-F1）
.\build\qa\tests\qa\isp_eval_test_qa.exe --mode chain --module 3dnr `
  --synth .\build\qa\tools\synth\isp_eval_synth.exe --work .\build\qa\qa_manual_chain_3dnr
# 或：ctest --test-dir build\qa -R qa.chain.3dnr --output-on-failure
```

## 4. 生成器与真实文件链独立验证（`qa.file_interface`，3208 项断言）

`qa.file_interface` 直接调用真实 `isp_eval_synth` 可执行生成全部样本，再只通过 W2 的
`isp_eval_manifest_load_file` / `isp_eval_file_source_open` 与 core 的 `isp_eval_pair_reader`
验证，不依赖 W9 自带测试或任何求值器代码：

1. **生成物总量与形状**：18 个用例目录、60 个文件、总字节 684,404，与 `docs/synth.md` §1 冻结值
   一致；每个用例目录文件数 3（NV12：`manifest.ini` + `media/off.nv12` + `media/on.nv12`）或
   4（PPM：+ `media/off.ppm`、`media/on.ppm`、`media/{chart_ref,full_color}.ppm`）；媒体字节数逐例
   按精确公式核对（NV12 `stride_y*h + stride_uv*h/2` × frames；PPM 13 字节固定头 + w*h*3）。
   顶层无多余目录/文件，各用例目录无多余文件。
2. **清单与 synthetic 标识**：逐例检查首行 `# generated by isp_eval_synth 0.1.0 (synthetic
   self-check; not real ISP output)`、`# variant:` 注释与 QA 冻结变体一致、`# expected_verdict:`
   与实际冻结预期一致；`provenance = synthetic_selfcheck`、`switch_confirmed = yes`、`source_id =
   isp-eval-synth/...`、`arm_*_config` 带 `synthetic:`、清单内媒体 `path = media/...` 为相对路径，
   且不存在 `provenance = real_device`。
3. **不同 cwd 加载**：每个用例分别从 4 个不同工作目录加载清单——`<work>`（相对 `synth_out/...`）、
   `<work>/cwd_b/nested/deep`（相对 `../../../synth_out/...`）、`<work>/cwd_c/other`（相对
   `../../synth_out/...`）、用例自身目录（`manifest.ini`）；每次均实际打开 arm_a/arm_b 与
   `present && valid` 的参考并读取首帧。另设 `qa.file_interface_other_cwd` 让测试进程本身处于
   另一 cwd 运行整套。所有 72 次加载均确认清单字段一致、媒体路径解析为绝对路径且可打开读取。
4. **字段/ROI/参考/序列**：逐例核对 schema=1、module、case_id、start/frame_count/warmup、两臂
   format/宽高/帧数/stride/range/matrix；ROI 名称/坐标/宽高/role 与冻结表逐项一致、数量与
   primary/guard 计数一致、`isp_eval_roi_validate` 均在帧内；CCM 核对 `ref.color_chart`
   present+valid、PPM 96×64 单帧、chart 6×4 inset=2、路径绝对且文件存在；Demosaic 核对
   `ref.full_color` PPM 96×64 单帧；其他 4 类参考在所有例中均不存在；其余用例无参考段。
5. **文件源语义**：逐例打开源，核对 `get_info` 与帧视图元数据（NV12 双平面/双 stride；PPM
   `data[1]=NULL`、`stride[1]=0`、range=full、matrix=rgb），逐帧 `next` 到 EOF、EOF 后继续 `next`
   仍为 EOF、`reset` 后重读首帧与缓存的帧内容逐字节一致。
6. **预热与序列边界**：用真实源调用 `isp_eval_pair_reader_open/next`：3DNR 例产生 5 对帧，帧号
   0 标记 `is_warmup=true`，帧号 1–4 标记 `is_warmup=false`；单帧例产生 1 对（帧号 0，
   `is_warmup=false`）；每对 A/B 像素与独立读取的对应绝对帧逐字节一致；结束后返回 EOF。3DNR
   源文件共 6 帧，只迭代 `[0,5)`，第 5 帧未被读取。
7. **场景内容独立复算（不依赖求值器）**：
   - A/B 关系：6 个 nochange 例 A/B 有效像素逐字节相同；其余 12 例 A/B 存在像素差异。
   - 3dnr：6 帧移动亮条位置逐帧检测为相对 `moving` 起点 `[0,6,12,18,12,6]`、宽 6；计分帧
     (1–4) `wall` 逐像素时域标准差均值 A 明显 >3（实测 W3 指标约 6.45）、正例/拖尾例 B <0.2；
     `_ghost` 在计分帧前一帧亮条位置（当前亮条之外）B 均值 >110（拖尾），正例/nochange <70；
     三例 wall 均值漂移 <2 Y code；guard 运动时域活动 A >5。
   - hdr/wdr：A `bright` 全平 235 裁切、`dark` 全平 20 压暗、`halo` 90–98 干净；正例 B bright
     方差显著>0 且无 235 裁切、dark 为平滑纹理（std 区间 5–12）、halo ≤100；`hdr_sidefx` dark
     噪声 std>12 且 halo max≥230/均值>150；`wdr_halo` dark 噪声 std>10 且 halo max≥230/均值>150。
   - alsc：A 中心 Y≈149、四角 Y≈94（中心-角>30），四角 U/V 偏色方向 TL/TR/BL/BR 与解析公式一致，
     四角相对中心亮度误差 ~55；正例 B 五 ROI 均平 150、U/V=128、误差<2；`overcorr` 中心≈150、
     四角 >200、四角误差比 A 大 >10、U/V 方向反转且幅度符合解析定义。
   - ccm：按契约网格+内缩公式重算参考 24 块，逐块等于冻结 sRGB 色表；A 平均绝对通道误差落在
     8–15（实测设计 ~11.33），中性行通道极差>10；正例 B 误差<3、中性极差<1.5、全图无 0/255
     裁切；`neutral_cast` B 误差介于 2–6 且比 A 低 >4、中性行极差≥15、白块存在 G=255 裁切。
   - demosaic：按解析公式校验 `full_color` 参考（斜边中性 200/56、细线 2px 交替 225/45、底部
     6 色条）；A `edges` 色度误差 3–10（设计 ~5.17）且强假色像素≥100；B 正例/模糊例色度误差
     <0.25、强假色 0；`fine_lines` 水平梯度 A 75–95（设计 ~86.67），正例 B 在 A 的 0.8–1.2 倍，
     模糊例 <0.5A 且 >3。
8. **参考内容**：CCM/Demosaic 参考通过真实文件源读取后逐像素/图案核对，结果与 W9 文档解析定义
   一致。

结论：18 个生成样本的清单、文件尺寸、ROI、参考、帧序列/预热、内容与正反例类型**均真实符合
场景要求**（3208 项全过）；文件名/注释/清单字段均可从不同 cwd 正确解析。该结论只验证样本与文件
接口，不代表各模块求值器都能判对（见 §5）。

## 5. 真实文件链模块验证与发现（W10-F1）

`qa.chain.<module>` 用真实生成的 18 例，打开真实 W2 文件源/参考（PPM 参考先 reset 再 next），
调用已合入的模块求值器；核对 `ISP_EVAL_OK`、`module`、指标结构/有限值/无效原因、target 指标无效
必须 unverified、结论/原因/副作用与冻结表及 core `finalize` 规则一致；并带模块级负例（开关未确认、
序列越界、缺主 ROI/缺 guard/缺必需参考/无效参考）。

### 5.1 W3 3DNR（`qa.chain.3dnr`，173 checks，3 failures）

| case | 预期 | 实际 | 结果 |
|---|---|---|---|
| `synthetic_3dnr` | `improved` / clean / `target_improved` | 一致 | 通过 |
| `synthetic_3dnr_ghost` | `improved_with_cost` / cost / `target_improved_with_side_effect_cost` | `improved` / clean / `target_improved` | **失败（W10-F1）** |
| `synthetic_3dnr_nochange` | `no_significant_change` / clean | 一致 | 通过 |

模块级负例均通过：`switch_confirmed=no` → OK+unverified，原因含 `switch_not_confirmed`；序列越界
→ OK+unverified，原因含 `sequence_out_of_range`；仅保留 guard（去 `wall`）→ OK+unverified，原因含
`missing_primary_roi`；去 `moving` guard → 目标仍改善但副作用 `unmeasured`，最终被 core 拦为
`unverified`/`side_effect_not_measured`（不误放行）。

### 5.2 W4 HDR/WDR（`qa.chain.hdrwdr`，382 checks，0 failures）

`synthetic_hdr`→`improved`/clean；`synthetic_hdr_sidefx`→`improved_with_cost`/cost；
`hdr_nochange`→`no_significant_change`/clean；`synthetic_wdr`→`improved`/clean；
`synthetic_wdr_halo`→`improved_with_cost`/cost；`wdr_nochange`→`no_significant_change`/clean；
全部 reason 与冻结一致。负例：开关未确认、序列越界、缺 `bright` ROI 均 OK+unverified 且原因正确。

### 5.3 W10-F1 失败样例详情（发现，未修改产品/样本/判据）

- 现象：`synthetic_3dnr_ghost` 实际输出
  `verdict=improved, verdict_reason=target_improved, side_effect=clean, target_outcome=improved`，
  而场景定义（`docs/synth.md` §4.1 与 §3 表）要求 `improved_with_cost`。
- 独立证据：`qa.file_interface` 已确认样本 `_ghost` 的 guard 在计分帧前一帧亮条位置确实存在拖尾
  （B 均值 >110，正例 <70），即样本确含场景声明的拖影副作用；nochange 例仍逐字节相同。
- 模块诊断（`qa.chain.3dnr` 直接输出）：

  ```text
  DIAG synthetic_3dnr_ghost: target_outcome=improved verdict=improved reason=target_improved side=clean
  DIAG synthetic_3dnr_ghost: side_effect_note=motion_present: ghost_ratio=0.284(<0.30); detail_loss=18.6%(<20%); no freeze; primary_mean_shift=0.13(<=2.0 Y code)
  DIAG synthetic_3dnr_ghost: metric temporal_std role=target valid=1 a=6.44957 b=0 delta=-6.44957
  DIAG synthetic_3dnr_ghost: metric guard_ghost_ratio role=side_effect valid=1 a=0 b=0.283615 delta=0.283615
  DIAG synthetic_3dnr_ghost: metric guard_detail_gradient role=side_effect valid=1 a=26.9418 b=21.9175 delta=-5.02424
  DIAG synthetic_3dnr_ghost: metric guard_freeze_fraction role=side_effect valid=1 a=0 b=0.25 delta=0.25
  ```

  即 W3 冻结副作用门限（`ghost_ratio >= 0.30`、细节损失相对 >=20% 且绝对 >=0.5）均未被该样本
  触发：实测 ghost_ratio=0.283615（差 0.0164 到阈值）、detail 损失 5.02424/26.9418≈18.65%（差
  1.35 个百分点到 20%）。W9 文档声称该样本应触发拖影代价，W3 文档声称 guard 拖影应在 >=0.30
  触发；两路实现/样本强度在该反例上不一致。
- 复现：

  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -BuildDir build\qa
  .\build\qa\tests\qa\isp_eval_test_qa.exe --mode chain --module 3dnr `
    --synth .\build\qa\tools\synth\isp_eval_synth.exe --work .\build\qa\qa_manual_chain_3dnr
  ```

  （退出码 1，3 条失败断言均为该例 verdict/reason/side_effect 不符）。
- 处理：遵循任务约束，QA **不修改** W3 阈值实现、不改 W9 样本、不放松预期判据；请协调者分派
  W3/W9 排查（由 W1 协调决定增强样本拖尾/细节代价或复核 W3 门限/定义，并同步文档与测试）。

## 6. 完整 CLI 可用时启用的端到端表驱动测试（31 项）

`tests/qa/qa_e2e.c` + `tests/qa/CMakeLists.txt` 已实现表驱动 CLI 验收：

- 若构建中存在 `TARGET isp_eval`（完整 CLI）：注册 `qa.e2e.setup` fixture 生成 18 例到
  `build/.../tests/qa/e2e_work/samples`，并把下列 31 项逐一注册为独立 CTest（传入 CLI 与
  样本/工作目录，从 3 个轮换 cwd 调用 `isp_eval run --manifest ... --out ...`）。
- 若不存在 `isp_eval`（本机首轮现状）：CMake 在配置日志明确打印 31 个未跑测试名；CMake 仍按同名
  注册每项，driver 打印 `UNRUN: qa.e2e.<name>: isp_eval CLI target not present in this build (not
  executed, not passed)` 并返回 77，CTest 属性 `SKIP_RETURN_CODE 77` 使其显示 `***Skipped` 并列入
  "The following tests did not run"，**不显示为 Passed**。

### 6.1 正常例（18 项，`:18` 与 §2 冻结表一一对应）

`synthetic_3dnr`、`synthetic_3dnr_ghost`、`synthetic_3dnr_nochange`、`synthetic_hdr`、
`synthetic_hdr_sidefx`、`synthetic_hdr_nochange`、`synthetic_wdr`、`synthetic_wdr_halo`、
`synthetic_wdr_nochange`、`synthetic_alsc`、`synthetic_alsc_overcorr`、`synthetic_alsc_nochange`、
`synthetic_ccm`、`synthetic_ccm_neutral_cast`、`synthetic_ccm_nochange`、`synthetic_demosaic`、
`synthetic_demosaic_blur`、`synthetic_demosaic_nochange`。

每项断言：CLI 退出码 0；`summary.txt` 前 18 个冻结键**顺序与值**与 manifest/契约完全一致
（`case_id/module/scene/provenance: synthetic_selfcheck/data_note 冻结合成声明/source_id/
source_frames/exposure_group/arm_a_config/arm_b_config/switch_confirmed/evaluator_version 非空/
contract_version: 1/verdict/verdict_reason/side_effect/side_effect_note/crop_frame_offset`）；
verdict、verdict_reason、side_effect 与 §2 冻结预期严格相等；`metrics:` 指标行格式与数值规则
（有效指标有限数、delta≈b-a、reason=`-`；无效指标 a/b/delta=`n/a` 且原因非空）；`metrics.csv`
表头精确匹配、无 BOM/CR、与 summary 指标逐行一致（module/metric_id/label/role/direction/unit/
a_value/b_value/delta/valid/invalid_reason；有效行数值一致、无效行数值为空且有原因；不输出百分比
列）；`crops:` 对每个 ROI 精确一行 `crop: <roi> off=... on=... ab=... diff=...`、无 `crop_error`；
四个 PPM 文件严格 `P6\n<w> <h>\n255\n` 头与精确尺寸：`off/on` 为该 ROI 在绝对帧
`start_frame + crop_frame_offset` 的 core 契约 RGB 转换结果逐字节一致（QA 独立用
`isp_eval_frame_to_rgb8` 重算并逐字节比较），`ab` 宽 `2*w+4`、左 OFF/右 ON、中间 4 像素
`(128,128,128)`，`diff` 每通道 `|A-B|` 逐字节一致；`provenance/data_note` 不得出现真机声明；
`verdict` 一致性防误放行（任一 TARGET 指标无效或无 TARGET → 必须 `unverified`；`improved` 必须
`target_improved`+`clean`+全部 target 有效；`improved_with_cost` 必须 `...+cost`；nochange 不得配
cost；全 metric 数 ≤16）。`synthetic_3dnr` 额外以 `--crop-frame 1` 再跑一次，验证
`crop_frame_offset: 1`、crops 与绝对帧 `start+1` 逐字节一致，且 `moving_off.ppm` 与 offset 0 不同。

### 6.2 负例（13 项）

| CTest 名（`qa.e2e.` 前缀） | 构造（在样本副本/副本清单上修改） | 预期 CLI 退出码 | 预期报告/判定断言 |
|---|---|---|---|
| `neg_3dnr_switch_unconfirmed` | `[case] switch_confirmed = no` | 0 | verdict=`unverified`，原因含 `switch_not_confirmed`，side_effect=`unmeasured`，不得 improved |
| `neg_3dnr_missing_guard` | 删除 `[roi.moving]` | 0 | verdict=`unverified`，原因含 `side_effect_not_measured`，不误放行 |
| `neg_3dnr_missing_primary` | 删除 `[roi.wall]` | 0 | verdict=`unverified`，原因含 `missing_primary_roi` |
| `neg_3dnr_sequence_out_of_range` | `start_frame=4`、`frame_count=4`（源仅 6 帧，缺帧越界） | 0 | verdict=`unverified`，原因含 `sequence_out_of_range` |
| `neg_3dnr_ab_matrix_mismatch` | arm_b `matrix = bt601`（A 为 bt709） | 0 | verdict=`unverified`，原因含 `ab_mismatch` |
| `neg_3dnr_roi_out_of_bounds` | `[roi.moving] width = 25`（x+w=65>64） | 0 | verdict=`unverified`，原因含 `invalid_roi` |
| `neg_3dnr_missing_media` | arm_b path 指向不存在的 `media/missing_on.nv12` | 3 | CLI 退出码 3；若有残留 summary 不得 improved |
| `neg_3dnr_truncated_media` | 复制 on.nv12 截掉最后 1 字节作为 arm_b | 3 | CLI 退出码 3；若有残留 summary 不得 improved |
| `neg_ccm_missing_reference` | 删除 `[ref.color_chart]` 整段 | 0 | verdict=`unverified`，summary/指标原因含 `missing_reference:color_chart` |
| `neg_ccm_invalid_reference` | `[ref.color_chart]` 改为 `valid=no` + `reason=...` | 0 | verdict=`unverified`，原因含 `invalid_reference:color_chart` |
| `neg_ccm_missing_ref_media` | `[ref.color_chart] path = media/missing_ref.ppm` | 3 | CLI 退出码 3；若有残留 summary 不得 improved |
| `neg_demosaic_missing_reference` | 删除 `[ref.full_color]` 整段 | 0 | verdict=`unverified`，原因含 `missing_reference:full_color` |
| `neg_crop_frame_out_of_range` | 对 3DNR 例传 `--crop-frame 4`（`frame_count=4`） | 3 | CLI 退出码 3；若有残留 summary 不得 improved |

负例均同时检查 summary 前 18 键（provenance 仍为 synthetic、data_note 仍为冻结合成声明、
`switch_confirmed` 与修改后 manifest 一致）、CSV 结构/与 summary 一致、crop 行若存在则文件为合法
PPM 且尺寸正确；`crop_frame_offset` 必须 0。

### 6.3 未跑项清单（本机首轮）

当前 31 项 E2E 全部为 **未运行（Skipped）**，未作为通过证据：

```text
qa.e2e.synthetic_3dnr
qa.e2e.synthetic_3dnr_ghost
qa.e2e.synthetic_3dnr_nochange
qa.e2e.synthetic_hdr
qa.e2e.synthetic_hdr_sidefx
qa.e2e.synthetic_hdr_nochange
qa.e2e.synthetic_wdr
qa.e2e.synthetic_wdr_halo
qa.e2e.synthetic_wdr_nochange
qa.e2e.synthetic_alsc
qa.e2e.synthetic_alsc_overcorr
qa.e2e.synthetic_alsc_nochange
qa.e2e.synthetic_ccm
qa.e2e.synthetic_ccm_neutral_cast
qa.e2e.synthetic_ccm_nochange
qa.e2e.synthetic_demosaic
qa.e2e.synthetic_demosaic_blur
qa.e2e.synthetic_demosaic_nochange
qa.e2e.neg_3dnr_switch_unconfirmed
qa.e2e.neg_3dnr_missing_guard
qa.e2e.neg_3dnr_missing_primary
qa.e2e.neg_3dnr_sequence_out_of_range
qa.e2e.neg_3dnr_ab_matrix_mismatch
qa.e2e.neg_3dnr_roi_out_of_bounds
qa.e2e.neg_3dnr_missing_media
qa.e2e.neg_3dnr_truncated_media
qa.e2e.neg_ccm_missing_reference
qa.e2e.neg_ccm_invalid_reference
qa.e2e.neg_ccm_missing_ref_media
qa.e2e.neg_demosaic_missing_reference
qa.e2e.neg_crop_frame_out_of_range
```

说明：为验证 E2E 测试驱动自身逻辑，开发时仅在 gitignore 的 `build/qa/` 内用过一个本地一次性
假 CLI 做冒烟（未入库、不属于产品/证据）：正例 nochange 路径 133 checks/0 failures、负例 switch
unconfirmed 路径 76 checks/0 failures；这**不是**真实 CLI/报告验收，真实报告与 CLI 仍待整链复核。

## 7. 未测项与限制

- W5 ALSC、W6 CCM、W7 Demosaic 求值器、W8 报告实现、W1 `isp_eval` CLI 未合入本 QA 分支（按任务
  首轮仅合 W9 3c775ce + W2 d674acb，不等待/不轮询未完成模块）；因此：
  - `qa.chain.alsc`、`qa.chain.ccm`、`qa.chain.demosaic` 被跳过（exit 77）；这 9 个生成例的样本
    与文件接口已验证，但求值器结论未测；
  - W8 `summary.txt` / `metrics.csv` / crops 实际写出未运行，只做了样本侧与独立重算准备；
  - 31 项 CLI E2E（含 13 负例）未运行，退出码 0/3 行为、报告一致性、crop 文件逐字节一致、面板
    并排/差异图等均待有 CLI 后实测；
  - 未测真实设备/真机样本（本次仅 `synthetic_selfcheck` 合成自检，不构成任何真实 ISP 画质结论）；
  - 未用 MSVC 工具链（本机缺 Windows SDK，见 README）；仅本机 MinGW GCC 8.1.0 C11 验证。
- 已知失败 W10-F1（3DNR ghost 反例）未修，等待协调者分派；后续整链复核时应重新运行全套 CTest
  与 31 项 E2E，并确认 W10-F1 已关闭。

## 8. 本轮 QA 文件清单

- `tests/qa/CMakeLists.txt`：QA 测试目标、链测试、31 项 E2E 注册/缺 CLI 时 SKIP 注册。
- `tests/qa/qa_expected.h/.c`：18 例冻结预期表（变体/结论/副作用/原因/格式/尺寸/帧边界/ROI/参考）
  与 31 项 E2E 清单。
- `tests/qa/qa_util.h/.c`：断言/文件/目录/绝对路径/子进程/严格 PPM P6/文件源帧读取与校验工具。
- `tests/qa/qa_filechain.h/.c`：生成器与真实文件链验证（4 cwd、源/参考/ROI/预热/内容复算）。
- `tests/qa/qa_chain.h/.c`：可用模块真链求值与模块级负例。
- `tests/qa/qa_e2e.h/.c`：CLI 端到端表驱动验收（summary/CSV/crops/负例/`--crop-frame`）。
- `tests/qa/test_qa.c`：测试入口与模式分发（table/file-interface/chain/generate/e2e-case/list-e2e）。
- `docs/qa.md`：本文件。
