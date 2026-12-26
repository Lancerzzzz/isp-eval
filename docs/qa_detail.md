# v0.2 独立 QA：五项离线模块命令行验收（`tests/qa_detail`）

本文记录 v0.2 新增五项离线模块（`luma_nr`、`chroma_nr`、`sharpness`、`dpc`、`despike`）
的独立命令行验收冻结预期、样本发现与输入特征判定规则、报告/CSV/局部图校验、负例及当前
未跑项。只新增 `tests/qa_detail/**`、`docs/qa_detail.md`，并在 `tests/qa/CMakeLists.txt`
末尾追加一个可选子目录接入点；未修改已有 QA 断言、样本、产品代码、公共头、顶层 CMake、
契约或他人目录。

## 1. 分支、基线与构建结果

- 工作区：`eval-next-qa`（本机专用 QA worktree），分支
  `Lancerzzzz/eval-next-qa`。
- 基线：公开 `v0.1.0`。核实工作区干净后仅在本分支本地合入 `2c23a10`（v0.2 公共契约与可选
  目标发现，含 `9dfd40c` + `2c23a10`），merge commit `12cc1bf`；未 push、未访问或改动
  他人工作区。
- 第二轮（真实五模块 + 生成器）：在上述 QA 提交 `136d49c` 之后，按交付约定在本
  分支依次本地无冲突合入产品提交 `57a913e`（`luma_nr`/`chroma_nr`）、`f14af9c`
  （`sharpness`）、`80d49d9`（`dpc`/`despike`）、`35444f1`（`isp_eval_synth_detail`），
  merge commits 为 `d355ecc`、`8d4314c`、`1c541d6`、`9638b20`；未修改产品代码，未 push。
- 第三轮（合入修复提交）：在 QA 分支 `fdfed94` 之后继续本地无冲突合入 `fd759cd`
  （chroma_nr 确定性饱和度/噪声底修复）与 `b8ca0ba`（sharpness_sidefx 窄过冲几何修复），
  merge commits 为 `6ddf426`、`9109672`；新增提交作者与提交者均为项目配置的
  `Lancerzzzz <19382399+Lancerzzzz@users.noreply.github.com>`，消息末行独立
  `Author: @Lancerzzzz`；未修改产品/期望，未 push、未切换主线。
- 基础分支测试（合入 `2c23a10` 后、未加本轮 QA 前）：
  `scripts\build.ps1 -BuildDir build\qa_detail -Clean` 零告警，
  `ctest --test-dir build\qa_detail --output-on-failure` 共 73 项全部通过（73/73）。
- 第一轮加入 QA（仅公共基线）时：同一命令零告警，CTest 共 79 项，74 项通过、0 失败、
  5 项 `qa_detail.<module>` 显式 UNRUN（退出码 77/CTest Skipped），历史记录保留在下方。
- 第二轮完整构建（合入五模块 + 生成器后）：`scripts\build.ps1 -BuildDir build\qa_detail
  -Clean` 配置/编译**零告警**；CTest 共 **93 项：91 passed / 2 failed / 0 skipped**。原
  73 项与五模块/生成器自有测试全部通过，仅 `qa_detail.chroma_nr`（6 失败断言）与
  `qa_detail.sharpness`（2 失败断言）失败，均为真实产品输出与冻结预期不一致；详见 §8。
- 第三轮完整构建（合入 `fd759cd`/`b8ca0ba` 后）：同一命令配置/编译**零告警**；CTest
  共 **93 项：93 passed / 0 failed / 0 skipped**（100% 通过，无 UNRUN/Skipped）。新 15 例
  + 25 项负例与旧 19 例（含旧 13 负例）全部通过，第二轮两处差异均已关闭；详见 §9。
- 纯 C11 测试与 CMake/CTest，无运行时外部依赖；仅只读复用
  `tests/qa/qa_util.[ch]` 的通用文件/进程/源码读取辅助函数，不复用或改动已有 QA 断言。
  构建/临时文件只写在 `build/`（gitignore）内。

## 2. 冻结的 15 例（5 模块 × 3 行为）

冻结表位于 `tests/qa_detail/qa_detail_expected.c`，由 `qa_detail.expected_table` 校验
完整性、唯一性和 5/5/5 分布；真值来自 `docs/contract.md` §3/§4/§10 与 `docs/next.md`
§2，不从求值器/CLI 输出反推。

| 模块 | 行为 | 输入特征判定（独立 QA，非分析输出） | 期望 verdict | 期望 side_effect | 期望 verdict_reason |
|---|---|---|---|---|---|
| `luma_nr` | 目标改善 | primary 亮度局部残差显著下降（≥10%）；guard 保持 | `improved` | `clean` | `target_improved` |
| `luma_nr` | 相同输入不变 | A/B 有效像素完全相同 | `no_significant_change` | `clean` | `target_no_significant_change` |
| `luma_nr` | 改善有明显代价 | primary 亮度局部残差显著下降；guard 明显退化 | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| `chroma_nr` | 目标改善 | primary 色度局部残差显著下降（≥10%）；guard 保持 | `improved` | `clean` | `target_improved` |
| `chroma_nr` | 相同输入不变 | A/B 有效像素完全相同 | `no_significant_change` | `clean` | `target_no_significant_change` |
| `chroma_nr` | 改善有明显代价 | primary 色度局部残差显著下降；guard 明显退化 | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| `sharpness` | 目标改善 | primary 亮度梯度能量显著增加（≥10%）；guard 保持 | `improved` | `clean` | `target_improved` |
| `sharpness` | 相同输入不变 | A/B 有效像素完全相同 | `no_significant_change` | `clean` | `target_no_significant_change` |
| `sharpness` | 改善有明显代价 | primary 亮度梯度能量显著增加；guard 明显退化 | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| `dpc` | 目标改善 | primary 孤立坏点/离群能量显著下降（≥30%）；guard 保持 | `improved` | `clean` | `target_improved` |
| `dpc` | 相同输入不变 | A/B 有效像素完全相同 | `no_significant_change` | `clean` | `target_no_significant_change` |
| `dpc` | 改善有明显代价 | primary 离群能量显著下降；guard 明显退化 | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |
| `despike` | 目标改善 | primary 孤立脉冲/离群能量显著下降（≥30%）；guard 保持 | `improved` | `clean` | `target_improved` |
| `despike` | 相同输入不变 | A/B 有效像素完全相同 | `no_significant_change` | `clean` | `target_no_significant_change` |
| `despike` | 改善有明显代价 | primary 离群能量显著下降；guard 明显退化 | `improved_with_cost` | `cost` | `target_improved_with_side_effect_cost` |

## 3. 样本发现与“从相对路径清单 + 实际输入特征确定 case”

不假设生成器输出的具体目录名、case_id 命名或 `# variant` 注释。真实 CLI 验收流程：

1. 调用 `isp_eval_synth_detail --out <work>/samples`（退出码必须 0），递归扫描
   `<work>/samples` 下所有 `manifest.ini`（排序处理，不依赖目录名）。
2. 用 W2 真清单载入器读取每个清单，按 `[case] module` 只收集当前被测模块的 3 个 case；
   要求恰好 3 个，否则报错失败（不猜测、不跳过）。每个清单还必须满足：
   - 原始清单文本中 `[arm_a]`/`[arm_b]` 的 `path` 均为相对路径（非盘符/非绝对、不含 `:`），
     且相对清单所在目录解析后的文件存在、大小精确等于
     `(stride_y*height + stride_uv*height/2)*frames`；
   - `provenance = synthetic_selfcheck`、`switch_confirmed = yes`、`start_frame = 0`、
     `frame_count = 1`、`warmup_frames = 0`；A/B 均为 NV12、偶数宽高 ≥2、单帧，
     格式/宽高/帧数/range/matrix 完全一致；`stride_y >= width`、`stride_uv >= width` 且为偶数；
   - 至少 1 个 `primary` ROI 与至少 1 个 `guard` ROI，ROI 均在帧内且非空；
   - 通过真实文件源读取 A/B 全帧（含 EOF/reset 校验）后，在 QA 自有内存中计算输入特征。
3. **仅按输入特征分类**（不读取任何报告/指标/结论）：
   - 相同输入不变：A/B 有效像素逐字节相同（`identical`、`diff_pixels=0`）；
   - 目标改善：primary 区域模块对应特征达到独立阈值（亮噪下降≥10%、色噪下降≥10%、
     亮度梯度能量增加≥10%、离群能量下降≥30%）；
   - guard 保护区（按每个 guard ROI 的最差值汇总，避免多 ROI 平均稀释）：保持 =
     亮度/色度 MAE ≤2.0、亮度/色度梯度损失 ≤10%、亮度高频噪声增幅 ≤10%（或增幅≤20%
     且绝对增量≤0.5）、小亮点损失/增益 ≤20%；明显代价 = 亮度或色度 MAE ≥3.0、亮度或
     色度梯度损失 ≥20%、
     亮度高频噪声增幅 ≥20% 且绝对增量 ≥0.5、小亮点损失或增益 ≥30%。
   - 3 个 case 必须恰好分类为 1 个相同输入、1 个目标改善+guard 保持、1 个目标改善+guard
     明显代价；任一 case 不满足或分类数不为 1/1/1，测试失败并打印每个 case 的完整输入
     特征与分类诊断，绝不猜测或误放行。

**后续需与生成器/模块确认的点**（若与本框架假设不同，测试会显式失败并给出诊断，而不是
静默通过；届时确认后仅更新 `tests/qa_detail` 规则）：

- 生成器目标名固定为 `isp_eval_synth_detail`、参数 `--out <dir>`，每个 case 目录含
  `manifest.ini` 与相对路径媒体文件；5 个模块各恰好 3 个 case（共 15 例）；
- 相同输入样本必须是 A/B 有效像素相同（允许行填充/文件布局不同，因为 QA 只比较有效像素）；
- 各模块 primary 改善机制与上述独立特征方向一致（如 `luma_nr` 降亮噪、`chroma_nr` 降色噪、
  `sharpness` 增梯度能量、`dpc`/`despike` 减孤立离群点）；改善幅度需达到“明显”的独立阈值；
- 明显代价体现在 guard 区域可独立测得的退化（细节/色度边损失、白边/噪声放大、真实小亮点
  损失或新增强伪点等），且幅度达到“明显”阈值；
- 模块文档 `docs/<id>.md` 若最终冻结不同指标方向/阈值，需据此核对 QA 输入特征门槛是否仍
  适用（QA 门槛只用于样本行为分类，不替代模块自身阈值或 `finalize` 判定）。

## 4. 15 个正常例的逐例验收内容

对上述每个分类后的 case 用真实 CLI `isp_eval run --manifest <abs manifest> --out <dir>`
（从非样本目录的 cwd 运行，验证清单相对路径解析）验收：

- CLI 退出码 0；`summary.txt` 前 18 个冻结键按固定顺序出现，值与清单/manifest 一致；
  `provenance` 必须为 `synthetic_selfcheck`，`data_note` 精确等于冻结合成文本，
  `evaluator_version` 非空，`contract_version = 1`，`crop_frame_offset = 0`；
- `verdict`、`verdict_reason`、`side_effect` 严格等于第 2 节冻结值；`side_effect_note`
  非空且 clean/cost 不得是未测占位；摘要内部符合契约 §4.2 finalize 规则；
- 至少 1 个 `TARGET` 指标且全部有效（否则 finalize 不可能给出非 unverified 结论）；
  improved/improved_with_cost 至少 1 个有效 TARGET 指标按自身 direction 向改善方向移动；
  no_significant_change 所有有效指标 `delta ≈ 0`；有效值均有限数值、`delta = b - a`；
  无效指标必须给出原因且数值为 `n/a`；
- `metrics.csv`：无 BOM、纯 LF、精确 11 列表头，行数/顺序与 summary 指标一致，
  模块列=模块 token，字段与 summary 逐项一致，有效行数值精确一致且无百分号，
  无效行数值列空且 `invalid_reason` 与 summary 一致；
- `crops:` 节为 manifest 中每个 ROI（含全部 primary 与 guard）输出精确 `crop:` 行、
  无 `crop_error`；4 个 PPM（`off/on/ab/diff`）逐字节核对：
  - QA 独立按契约 §1.3 从 A/B 像素计算 RGB8（支持 limited/full 与 BT.601/BT.709，
    最近邻色度、夹取后 +0.5 截断），不调用产品 crop/RGB 逻辑；
  - `off`/`on` 为 ROI 独立换算结果；`ab` 宽 `2*w+4`、中间 4 列 `(128,128,128)`；
    `diff` 为逐通道 `|A-B|`；PPM 头固定 `P6\n<w> <h>\n255\n`；
- 保护区（guard）：每个 guard ROI 必有 crop 行与 4 个 crop 文件；输入特征层面
  target_improved/nochange 必须 guard 保持，improved_with_cost 必须 guard 存在明显退化；
  summary 的 side_effect 分别为 clean/clean/cost。

## 5. 负例（每模块 5 项，共 25 次运行）

负例均从该模块分类为“目标改善”的样本目录复制后构造，使用真实 CLI；**任何负例都不得
判为 `improved` 或 `improved_with_cost`**：

| 负例 | 构造 | 预期与检查 |
|---|---|---|
| `switch_unconfirmed` | `[case] switch_confirmed = no` | 退出 0；`verdict=unverified`、原因含 `switch_not_confirmed`、`side_effect=unmeasured`；summary/CSV/provenance/全部 ROI crop 完整一致，不得 improved |
| `missing_guard` | 删除全部 `role=guard` 的 ROI 段（保留 primary） | 退出 0；`verdict=unverified`、`side_effect=unmeasured`、原因含 `side_effect_not_measured` 或 `missing_roi:guard`；仅对剩余 primary ROI 校验完整 crop/CSV/provenance，不得 improved |
| `truncated_media` | 将复制样本的 arm_b 媒体截断 1 字节 | 退出 3；不得创建输出目录/`summary.txt`/`metrics.csv`/`crops`；不得产生任何结论 |
| `ab_matrix_mismatch` | 切换 arm_b `matrix`（bt709↔bt601） | 退出 0；`verdict=unverified`、原因含 `ab_mismatch`；summary/CSV/provenance 仍写出且一致，crops 允许 `crop_error`（轻量校验），不得 improved |
| `guard_out_of_bounds` | 将首个 guard ROI 的 `width` 改为帧宽+4（越界） | 退出 0；`verdict=unverified`、原因含 `invalid_roi`；summary/CSV/provenance 仍写出且一致，crops 允许 `crop_error`，不得 improved |

## 6. CTest 接入、自动启用与当前未跑项

- 顶层未改。`tests/qa/CMakeLists.txt` 末尾仅追加：
  `if(EXISTS .../../qa_detail/CMakeLists.txt) add_subdirectory(...) endif()`；
  `tests/qa_detail/CMakeLists.txt` 编译独立可执行 `isp_eval_test_qa_detail`（仅依赖
  `isp_eval_io` + `isp_eval_core`，并只读编译 `../qa/qa_util.c`），注册：
  - `qa_detail.expected_table`：始终实际运行，校验 15 例冻结表与 5 类负例清单；
  - `qa_detail.luma_nr` / `.chroma_nr` / `.sharpness` / `.dpc` / `.despike`：每模块
    3 个正常例 + 5 个负例。
- CMake 配置时检查 `isp_eval_synth_detail`、对应 `isp_eval_<module>` 以及
  `isp_eval` + `isp_eval_io` + `isp_eval_report` 目标。完整构建（全部目标存在）时**自动
  启用**全部 5 个模块 CLI 套件，无需再改任何文件；缺失时配置日志与测试运行输出均显式
  打印 `UNRUN ... not executed, not passed`，返回 77（CTest Skipped），不计为通过。
  目标的 `--module-present`/`--generator-present`/`--cli-present` 由 CMake 目标探测结果
  传入；若探测为存在但可执行文件缺失则判失败而不是跳过（零误报通过）。
- 第一轮基线分支缺 `src/luma_nr`、`src/chroma_nr`、`src/sharpness`、`src/dpc`、
  `src/despike` 与 `tools/synth_detail`，故 5 个模块套件当时均显式**未跑**（输出
  `UNRUN ... not executed, not passed`，退出码 77）；第二轮合入后完整构建自动启用，
  5 个模块套件全部实际执行（无 UNRUN、0 skipped）。
- 为确认框架全路径可执行，开发期在 gitignore 的 `build/selftest/` 用不提交的临时夹具
  （模拟生成器 + 调用真实报告写入器的临时 CLI）跑过 5 个模块套件：每模块 977 checks、
  0 failures（覆盖 3 个正常例、5 个负例、summary/CSV/crop 逐字节与 provenance）；该临时
  夹具未提交，不替代真实 `isp_eval_synth_detail` 与五个模块的真 CLI 验收。

## 7. 下一步集成要求

1. 第二轮报告的两处产品差异已由 `fd759cd`（chroma_nr 确定性饱和度与置信噪声底）与
   `b8ca0ba`（sharpness_sidefx 窄 1px 过冲、平台恢复 184）关闭，本轮已复测全部通过（§9）；
   后续只需保持完整构建并运行本 QA 套件作为回归门禁，不需要再调整冻结预期。
2. 在干净构建目录运行
   `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -BuildDir build\qa_detail -Clean`
   与 `ctest --test-dir build\qa_detail --output-on-failure`；应观察到
   `qa_detail.<module>` 实际执行合计 15 个正常例 + 25 个负例运行，93 项全部通过。
3. 若真实生成器样本目录/清单文件名、nochange 输入形式、primary/cost 特征机制与第 3 节
   确认点不一致，测试会显式失败并打印输入特征诊断（不会误报通过）；请把实际样本约定/
   模块文档口径反馈至交付记录，仅据确认结果调整 `tests/qa_detail` 的发现/输入特征门槛，
   不修改已有 QA 断言、样本、产品逻辑或冻结契约。

## 8. 第二轮真实五模块/生成器实测结果与差异证据

### 8.1 全套结果

- 命令：`powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -BuildDir
  build\qa_detail -Clean`（编译零告警）后 `ctest --test-dir build\qa_detail
  --output-on-failure`。
- CTest：**93 total / 91 passed / 2 failed / 0 skipped**。既有 73 项、五模块自有测试
  （`luma_nr.*`、`chroma_nr.*`、`sharpness.*`、`dpc.*`、`despike.*`）、生成器
  `synth_detail.*` 9 项、`qa_detail.expected_table`、`qa_detail.luma_nr`、
  `qa_detail.dpc`、`qa_detail.despike` 全部通过。
- QA 各套件断言：`expected_table` 4/0；`luma_nr` 1782 checks/0 failures；
  `chroma_nr` 2019 checks/**6 failures**；`sharpness` 2028 checks/**2 failures**；
  `dpc` 2272 checks/0 failures；`despike` 2011 checks/0 failures。每个模块均实际生成并用
  真实 CLI 验收 3 个正常例（`synthetic_<id>`、`_sidefx`、`_nochange`）及 5 个负例。
- 输入特征分类全部正确识别 15 例（生成器 15 例清单、相对路径、单帧 NV12、guard/primary
  结构、provenance 与文件大小均通过；3 个正常例的 summary 18 键、CSV 逐行一致、provenance
  `synthetic_selfcheck`、冻结合成 data_note、全部 primary+guard 4 种 PPM 局部图逐字节
  独立核对均通过，唯一差异是下方 2 个模块的 verdict/reason/side_effect/missing-guard
  副作用状态）。
- QA 输入特征修正（不改冻结预期、不改产品）：首轮 `sharpness` primary 使用平均绝对梯度，
  对“8px 斜坡→1px 阶跃且总台阶不变”的样本不变（`synthetic_sharpness` 分类不出目标改善）；
  本轮改为独立 QA 的亮度梯度**能量**（平方和）增加≥10%，符合 `docs/sharpness.md` 的
  10–90% 过渡宽度收窄语义，未改变任何冻结 verdict/reason 预期；修正后 `synthetic_sharpness`
  与 `synthetic_sharpness_sidefx` 均正确分类为 `target_improved` / `improved_with_cost`。

### 8.2 差异 1：`chroma_nr` 中性灰噪声样本与 primary 饱和度防误判（3 处失败，6 断言）

生成器 `docs/synth_detail.md` §3/§4.2 与交付预期：`synthetic_chroma_nr` 为
`improved/clean/target_improved`，`synthetic_chroma_nr_sidefx` 为
`improved_with_cost/cost/target_improved_with_side_effect_cost`，`synthetic_chroma_nr_nochange`
为 `no_significant_change`。生成器样本 primary `chroma_flat` 为中性灰 `Y=128`、A 的 U/V
各叠加 `±18` 噪声、B 降为 `±1` 残余；guard `color_edges` 正例逐字节保留、副作用例整块
U/V 置 128（彩边/饱和度抹除）。

实际 CLI 报告（`build/qa_detail/tests/qa/qa_detail/work_chroma_nr/reports/...`）：

- `synthetic_chroma_nr`：`verdict: unverified`、
  `verdict_reason: anti_misjudgment:chroma_saturation_loss`、`side_effect: cost`，note
  `side_effect_cost: primary_chroma_saturation_loss=92.1%;`；指标
  `primary_chroma_noise` 10.6867→0.847699（delta -9.83904，target 有效且下降），
  `primary_chroma_saturation` 14.1169→1.11874（delta -12.9982），
  `guard_chroma_edge_gradient` 19.3472→19.3472 delta 0、
  `guard_chroma_saturation` 62.1937→62.1937 delta 0（guard 像素完全未变）。
  期望 `improved/clean/target_improved`。
- `synthetic_chroma_nr_sidefx`：`verdict: unverified`、
  `verdict_reason: anti_misjudgment:chroma_saturation_loss`、`side_effect: cost`，note
  `side_effect_cost: primary_chroma_saturation_loss=92.1%; guard_chroma_saturation_loss=100.0%;
  guard_chroma_edge_loss=100.0%(A=19.35 B=0.00);`；指标
  `guard_chroma_edge_gradient` 19.3472→0（delta -19.3472）、
  `guard_chroma_saturation` 62.1937→0（delta -62.1937）。期望
  `improved_with_cost/cost/target_improved_with_side_effect_cost`。
- `missing_guard` 负例（删 guard ROI）：`verdict: unverified`、`verdict_reason:
  anti_misjudgment:chroma_saturation_loss`、`side_effect: cost`，note
  `side_effect_cost: primary_chroma_saturation_loss=92.1%;
  missing_guard_roi:chroma_edge_unmeasured;`；guard 两项指标正确无效
  `missing_roi:guard`。期望 `side_effect=unmeasured`（契约 §3/§10 缺 guard 副作用
  UNMEASURED、目标改善应 `side_effect_not_measured`）。

证据链：`src/chroma_nr/chroma_nr.c` 的 `CHROMA_SAT_MIN_BASE=4.0`、`CHROMA_SAT_LOSS_ABS=1.0`、
`CHROMA_SAT_LOSS_REL=0.15` 对 `primary_chroma_saturation` 判损；中性灰 `U=V=128` 的 A 侧
±18 均匀色噪使 `mean(sqrt((U-128)^2+(V-128)^2))=14.12 > 4.0`，降噪后降到 1.12，
触发 `primary_sat_loss`（92.1%），防误判把 `base_outcome=IMPROVED` 覆盖为 `UNVERIFIED`；
副作用例中 guard 彩边被抹掉还触发 `guard_sat_loss`（100%），同样进入 anti-misjudgment；
缺 guard 时 `any_cost` 仍因 primary 饱和损失先置 `COST`，覆盖了契约要求缺 guard 的
`UNMEASURED`。`docs/chroma_nr.md` §5 备注称“primary 为中性灰时主平坦区饱和度约 0，
primary 饱和度损失不可测”，但该结论仅对 A 无噪声成立，与生成器中强 U/V 噪声中性灰样本
冲突（A 侧色度噪声幅度本身被算作饱和度）。本轮未修改产品、生成器或预期。

### 8.3 差异 2：`sharpness_sidefx` 被 `anti_misjudgment:contrast_inflation` 拦截（2 断言）

生成器 `docs/synth_detail.md` §3/§4.3 与交付预期：`synthetic_sharpness_sidefx` 为
`improved_with_cost/cost/target_improved_with_side_effect_cost`；生成器样本 `edge`
（primary，40,8,16,48）包含 x=48..55 的过冲 220（高平台 184），guard `flat` 注入过冲拖尾+
±7 噪声。

实际 CLI 报告（`build/qa_detail/tests/qa/qa_detail/work_sharpness/reports/synthetic_sharpness_sidefx`）：
`verdict: unverified`、`verdict_reason: anti_misjudgment:contrast_inflation`、
`side_effect: cost`，note `cost: noise=0.00->3.93`；指标
`edge_width_10_90` 6.4→0.8 px（delta -5.6，target 有效且变锐）、
`edge_contrast` 112→148（delta +36，+32.1%）、
`edge_overshoot` 0→0、`guard_noise_sigma` 0→3.92953。期望
`improved_with_cost/cost/target_improved_with_side_effect_cost`。

证据链：`docs/synth_detail.md` §4.3 的过冲位于 primary `edge` ROI 内 x=48..55，而该 ROI
右边界为 x=55，ROI 内看不到 ROI 外的真实高平台 184（guard 从 x=56 起）；模块按每臂
ROI 内平台中位数计算，B 的右平台中位数变成 220、A 右平台 184，导致 `edge_contrast`
A=112→B=148，恰好同时满足 `SHARP_CONTRAST_INFLATE_ABS=12` 与
`SHARP_CONTRAST_INFLATE_RATIO=25%`，触发 `anti_misjudgment:contrast_inflation` 将
`IMPROVED` 覆盖为 `UNVERIFIED`（`docs/sharpness.md` §3.3/§4.3）。同组 `synthetic_sharpness`
正例（无过冲）为 `improved/clean/target_improved`、`nochange` 为
`no_significant_change/clean/target_no_significant_change` 均符合预期；副作用例 guard
噪声代价（0→3.93）已正确触发 `COST`，但 primary 对比度膨胀防误判先覆盖了最终 verdict。
该差异属于样本 primary ROI 内过冲/平台几何与模块接触对比度防误判口径冲突，需产品/生成器
负责人确认修复方向。本轮未修改产品、生成器或预期。

## 9. 第三轮：合入 `fd759cd`、`b8ca0ba` 后复核结果与最终意见

### 9.1 合并、署名与构建

- 在 `fdfed94` 上本地无冲突合入 `fd759cd`（merge `6ddf426`）与 `b8ca0ba`（merge
  `9109672`）；未修改任何产品代码、样本、冻结预期或旧 QA 断言。两条新增 merge 提交的
  Author/Committer 均为 `Lancerzzzz <19382399+Lancerzzzz@users.noreply.github.com>`，
  消息末行均为独立 `Author: @Lancerzzzz`。
- 干净构建：`powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
  -BuildDir build\qa_detail -Clean` 配置/编译**零告警**；CMake 自动启用全部 5 个
  `qa_detail.<module>` 套件（15 正常例 + 25 负例）。
- 全量 CTest：**93 total / 93 passed / 0 failed / 0 skipped**（100% 通过，无 UNRUN/Skipped），
  总耗时约 4.8 秒。

### 9.2 新 15 例 + 25 项负例验收（QA 独立输入分类与报告/CSV/crops 逐字节）

- QA 断言：`qa_detail.expected_table` 4/0；`luma_nr` 1782/0；`chroma_nr` 2547/0；
  `sharpness` 2029/0；`dpc` 2272/0；`despike` 2011/0。5 个模块均用真实
  `isp_eval_synth_detail` 生成样本、真实 `isp_eval` CLI 执行；输入特征分类全部识别为
  目标改善/相同输入不变/改善有明显代价，15 个正常例的 summary 18 键、全部指标与
  `metrics.csv` 逐行一致、`provenance=synthetic_selfcheck` 与合成 data_note、每个
  primary+guard ROI 的 `off/on/ab/diff` PPM 逐字节独立核对均 0 失败；25 项负例（每模块
  switch_unconfirmed / missing_guard / truncated_media / ab_matrix_mismatch /
  guard_out_of_bounds）全部通过，均未判提升。
- `chroma_nr` 新增指标与复查（报告路径
  `build/qa_detail/tests/qa/qa_detail/work_chroma_nr/...`）：
  - 中性灰正例 `synthetic_chroma_nr`：`verdict=improved`、`verdict_reason=target_improved`、
    `side_effect=clean`；`primary_chroma_noise 10.6867 -> 0.847699`（target 下降），
    新指标 `primary_chroma_saturation` 0→0（确定性饱和度）、
    `primary_chroma_saturation_floor 12.332 -> 1.11648`（噪声置信底随降噪下降但不再误判为
    去色）；`guard_chroma_edge_gradient 19.3472 -> 19.3472`、
    `guard_chroma_saturation 62.1937 -> 62.1937` 保持，全部 8 项指标有效并与 CSV 一致；
    guard 像素未变，8 个 crop PPM 逐字节匹配。
  - 去色副作用例 `synthetic_chroma_nr_sidefx`：`verdict=improved_with_cost`、
    `verdict_reason=target_improved_with_side_effect_cost`、`side_effect=cost`，note
    `side_effect_cost: guard_chroma_saturation_loss=100.0%;
    guard_chroma_edge_loss=100.0%(A=19.35 B=0.00);`；primary 确定性饱和度为 0 未被误判，
    guard 饱和度 62.1937→0、guard 边梯度 19.3472→0 正确计为代价。
  - 去色防误判同时由模块自测 `chroma_nr.analysis`（384 checks passed）覆盖：含
    `test_desaturation_anti_misjudgment`、`test_gray_wall_noise_vs_deterministic_saturation`、
    `test_low_saturation_bandnoise_and_real_desaturation`、`test_global_desaturation`
    等真实去色/低饱和/空间抵消夹具。
  - 缺 guard 负例 `missing_guard`：`verdict=unverified`、
    `verdict_reason=side_effect_not_measured`、`side_effect=unmeasured`，note
    `missing_roi:guard; chroma edge/saturation side effects not assessed (not clean)`；
    三项 guard 指标 `guard_chroma_edge_gradient`/`guard_chroma_saturation`/
    `guard_chroma_saturation_floor` 均无效且 reason=`missing_roi:guard`（summary `n/a`、
    CSV 数值列空），仅 primary crop 输出并与 CSV 一致，未判提升。
- `sharpness` 过冲复查（报告路径
  `build/qa_detail/tests/qa/qa_detail/work_sharpness/...`）：
  - `synthetic_sharpness`：`improved/clean/target_improved`，`edge_width_10_90`
    6.4→0.8 px、guard 平坦保持；`nochange` 为 `no_significant_change/clean`。
  - `synthetic_sharpness_sidefx`：`verdict=improved_with_cost`、
    `verdict_reason=target_improved_with_side_effect_cost`、`side_effect=cost`，note
    `cost: overshoot=0.321(A=0.000)>=0.08 noise=0.00->4.39`；指标
    `edge_width_10_90 6.4 -> 0.605405`（target 有效变锐）、
    `edge_contrast 112 -> 112`（不再被过冲抬高）、
    `edge_overshoot 0 -> 0.321429`（窄 1px 过冲正确检出）、
    `guard_noise_sigma 0 -> 4.38535`，全部指标与 CSV 一致，8 个 crop PPM 逐字节匹配。
- `luma_nr`、`dpc`、`despike` 的 3 个正常例与 5 个负例继续保持第二轮全绿；旧 19 例
  （`qa.file_interface` 3396 checks、`qa.chain.*`、19 个 `qa.e2e.synthetic_*` 与 13 个
  `qa.e2e.neg_*`，共 33 项 E2E 全通过）未受新修复影响，旧 19 例目录/媒体/报告断言全部
  通过。

### 9.3 最终复核意见

本轮合入 `fd759cd` 与 `b8ca0ba` 后，v0.2 五项离线模块（`luma_nr`、`chroma_nr`、
`sharpness`、`dpc`、`despike`）的 15 个合成自检正常例与 25 项 CLI 负例、旧 19 例及旧
13 负例、全部模块/契约/报告/生成器测试在干净完整构建下 **93/93 通过、0 失败、0 跳过、
零编译告警**；第二轮发现的 `chroma_nr` 中性灰误判/去色/缺 guard 与 `sharpness_sidefx`
过冲问题均已有对应修复和独立证据，未发现新的差异或回归。作为 `synthetic_selfcheck`
合成自检与文件级 CLI 验收结论，建议通过；真机 ISP 画质仍需另行用真实同源素材验证，
本结论不构成真机画质验收。
