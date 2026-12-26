# v0.6 独立 QA：77 图像 + 45 日志离线 HTML 报告验收（`tests/html_qa`）

本文档记录 v0.6 离线视觉报告的独立命令行验收套件：`tests/html_qa/**` 与本文档。套件只新增本目录与 `docs/qa_html.md`，不修改产品、公共头、CLI、呈现层、解析层、图像层、既有测试或顶层 `CMakeLists.txt`。

## 1. 范围与边界

- 纯 C11 + CMake/CTest，仅使用标准 C 库与 CRT 目录 API；测试可执行不链接任何产品库，驱动真实 CLI 与五套生成器进程做黑盒验收。
- 目标：生成 77 个图像报告（`synth` 19 + `synth_detail` 15 + `synth_optics` 16 + `synth_render` 27）与 45 个日志报告（`synth_trace` 15 族 × 3），逐例用真实 `isp_eval run`/`trace` 写出 `summary.txt`、`metrics.csv`、`crops/*.ppm`，再用真实 `isp_eval report` 从报告目录重新生成离线单文件 HTML，并逐例核对。
- `report` 只读取报告目录中的 `summary.txt`、`metrics.csv` 与 `crops/` 引用；不读取原图/原始媒体/清单/参考图/trace CSV，不调用求值器，不联网，不安装/下载工具，不修改全局配置；临时与生成产物全部留在构建/测试工作目录（不入库）。
- 独立核对器自实现 summary/metrics.csv/PPM 解析与 HTML 检查，不复用产品解析层、图像层或呈现层；预期表冻结自 v0.5 基线报告与生成器设计矩阵，不从待测 HTML 反推。
- 缺失解析或嵌图模块时**诚实跳过**：CMake 配置期探测 `isp_eval_html_parse`、`isp_eval_html_image` 目标；缺失时 7 个完整运行套件返回 `77`，CTest 记为 **Skipped（not passed）**，只保留不依赖运行时的 `html_qa.expected_table` 与 `html_qa.cli_contract` 实际执行。

## 2. 冻结预期（`qa_html_expected.c`）

- 122 个用例：77 图像 + 45 日志；五套夹具集合分别为 `legacy19`（19）、`detail15`（15）、`optics16`（16）、`render27`（27）、`trace45`（45）；25 个图像模块与 15 个 trace 族全部覆盖。
- 冻结统计：758 条指标（其中 10 条无效指标）、178 个图像 ROI 条目（ROI 数分布 1×3、2×61、3×6、5×7）、42 条 trace 参考声明（另 3 例 DUMMY 无参考）。
- 冻结关键结论分布：图像 `verdict` = `improved` 25 / `improved_with_cost` 24 / `no_significant_change` 25 / `worse` 2 / `unverified` 1；图像 `side_effect` = `clean` 50 / `cost` 26 / `unmeasured` 1；trace `log_format` 全部 `valid`、`hardware_evidence` 全部 `unverified`、`controlled_ab` = `improved` 22 / `no_significant_change` 12 / `unverified` 11、`side_effect` = `clean` 28 / `cost` 14 / `unmeasured` 3。
- 每个用例冻结：夹具集合、类型、`case_id`、模块、结论/副作用或日志三轴状态、首条 `role=target` 指标的 ID/单位/方向/有效性与 A/B/差量、指标总数、无效指标数、目标/副作用指标数、主收益与代价摘要实际展示的副作用卡片数、ROI 数量、trace 参考数量。
- `html_qa.expected_table` 始终实际执行，校验冻结表内部一致性、唯一性、模块覆盖、冻结总数、图像/日志分布、DUMMY 恒 `unverified`/`unmeasured` 与五套夹具计数。

## 3. 套件结构与逐例核对

| 文件 | 职责 |
|---|---|
| `test_html_qa.c` | 命令行入口（`table`/`cli_contract`/`image77`/`trace45`/`offline_move`/`missing_image`/`inconsistency`/`chinese_escape`/`crop_error`） |
| `qa_html_expected.[ch]` | 122 例冻结预期表与自校验 |
| `qa_html_util.[ch]` | 进程执行（重定向捕获 stdout/stderr 与退出码）、文件/目录复制清理、UTF-8 校验、HTML 转义/反转义/去标签、data URI 校验与 PNG/BMP/GIF 头尺寸解码 |
| `qa_html_report.[ch]` | 独立解析 `summary.txt`、RFC4180 `metrics.csv`、`crop:`/`crop_error:`/`reference:` 与 PPM P6 头，并交叉校验 summary/CSV |
| `qa_html_check.[ch]` | 文档/安全/离线检查与完整报告语义检查（首屏、结论、主收益与代价卡片、完整指标表、局部图、缺失证据、参考表、原始字段、冻结计数） |

逐例 HTML 核对内容：

- **首屏与关键字段**：`<h1>` 用例 ID、模块/场景、来源徽章与合成自检横幅、`title`、首屏结果卡（图像结论/副作用/开关确认；trace 日志格式/受控 A/B/硬件证据/代价）、一句有数据的话（精确比对中文与原始 token、原因、首个目标指标 A→B/单位/差量/方向或无效原因、合成来源提示）。
- **结论区**：图像 `verdict`/`verdict_reason`/`side_effect`/`side_effect_note`/`data_note`；trace 三轴 token、中文含义、reason 与独立代价说明、硬件证据“仅本地日志字段一致性”边界。
- **主收益与代价摘要**：按报告顺序核对全部 `role=target` 卡片与“无效或非零差量”的 `role=side_effect` 卡片数量、ID、标签、A/B/差量/单位/方向（中文 + 原 token）、无效原因与 `—` 占位；核对无目标、无副作用、差量全零、部分/全部展示的说明文字。
- **完整指标表**：逐行逐单元格比对 `metric_count` 条指标（ID、说明、角色、方向、单位、A/B/差量、有效/无效、无效原因），无效指标数值显示 `—` 且明确不按 0 处理。
- **局部图与 ROI 数量**：图像报告按 summary 顺序核对每个 ROI 四格（OFF/ON/并排 AB/绝对差异图）标题、像素尺寸、CSS “查看原尺寸”控件、data URI 内嵌图像的实际解码尺寸（PNG/BMP 头与 PPM 尺寸一致，AB 宽为 `2×宽+4`）、缺失占位“该图不可用：原因”而非伪造 `<img>`；trace 报告断言无局部图区、无 `<img>`、无裁剪占位。
- **缺失证据与参考表**：无验证结论、开关未确认、副作用未测量、无效指标原因、`crop_error`、缺失局部图原因、trace 的 `missing_fields`/`frame_reference_missing`/需复核参考条目及参考声明表逐列核对。
- **原始字段表**：图像 18 个、trace 23 个冻结字段逐项键值精确核对；`summary.txt` 与 `metrics.csv` 也由测试独立交叉校验。
- **trace 硬件未验证标识**：45 例全部要求结果卡与结论区显示 `unverified`/中文“未验证”且不使用成功/信息样式，`synthetic_selfcheck_hardware_evidence_unverified` 等原因保留；原始字段 `hardware_evidence=unverified`。
- **离线单文件与安全**：CSP 精确字符串、单个内联 `<style>`、无 `<script>`/`<link>`/`<iframe>`/`<object>`/`<embed>`/`<form>`/`<a>`/事件属性/`javascript:`/注释/外链、无 `url(`/`@import`、无日期时间戳、无 `通过` 结论标签、无输入/输出路径或机器相关路径泄露、无 `crops/<roi>_*.ppm` 引用路径、全部图像为白名单 `data:image/(png|bmp|...);base64,` 且 base64 与图像头尺寸合法；全量 HTML 合法 UTF-8 且无控制字符。
- **样式契约**：暗色、`max-width:640px` 单列、打印媒体查询、`image-rendering:pixelated`、表格横向滚动、`details.fold`、原尺寸复选框 CSS 均存在。

## 4. 负例覆盖

- **`html_qa.offline_move`**：对有代价图像（`synthetic_color_transform_sidefx`）、未验证图像（`synthetic_alsc_overcorr_saturated`）、日志（`synthetic_ae_control`）逐例二次生成确认逐字节确定性；复制报告目录并加入 `manifest.ini` 与未引用 `crops/qa_unreferenced.ppm` 诱饵（内容标记）后重新生成仍逐字节一致且不泄露诱饵；把 HTML 移动到全新单文件目录后仍可通过全部检查，证明无需原图/清单/未引用文件且单文件自包含。
- **`html_qa.negative_missing_image`**：删除一个被引用裁剪 PPM、截断/损坏另一个 PPM：CLI 仍退出 0 并写出 HTML，仅 6 张真实内嵌图 + 2 个诚实占位；整个 `crops/` 目录缺失：0 张 `<img>`、8 个占位；均不泄露路径、不造图。
- **`html_qa.negative_crop_error`**：逐 ROI `crop_error`（保留其余 ROI 四图）与全局 `crop_error`（0 图）均不阻断 HTML，错误原因与标题在局部图区及缺失证据区展示。
- **`html_qa.negative_chinese`**：图像与日志夹具同时覆盖中文与 `& < > " '`、CSV 逗号/引号 RFC4180 转义、`</style><script>` 与 `<img src=x onerror=...>` XSS 注入、含 `"`/`&`/中文的单位、中文无效原因；核对合法 UTF-8 中文保留、全部动态文本/属性转义、无裸 `<script>`/`<img src=x`、无效状态与数值 `—`；另注入非法 UTF-8 字节验证被替换为 U+FFFD 且输出无原始 `0xFF`。
- **`html_qa.negative_inconsistency`**：缺 `summary.txt`/`metrics.csv`、CSV 角色与 summary 不一致、CSV 行数不一致、CSV 表头错误、summary 重复键、crop 路径穿越（`crops/../summary.txt`）、图像/trace 标记混杂、summary 超 256 KiB、metrics.csv 超 1 MiB 均退出 3 且不写 HTML；已有输出文件拒绝覆盖且哨兵内容不变；`--out` 指向输入 `summary.txt` 时拒绝且原文件不变；输出为已有目录、输出父目录缺失均退出 3 且不产生半成品/不创建父目录。
- **`html_qa.cli_contract`**：`--help` 含 `report --input`、缺参数/未知选项退出 2；缺失输入目录退出 3 且不写 HTML；在缺少解析/嵌图库的部分构建上同时断言 stderr 明确包含 `HTML report generation is not available in this build` 与 `no HTML was written`。

## 5. CMake/CTest 接入与集成后实测

`tests/html_qa/CMakeLists.txt` 由顶层已存在的 `tests/html_qa` 发现顺序自动纳入，无需修改顶层或其他目录：

- 目标 `isp_eval_test_html_qa`：纯 C11，无产品库链接，零告警；仅按存在目标添加构建依赖（CLI、五套生成器、`isp_eval_html_report`/`parse`/`image`）。
- 配置期探测 CLI + 五套生成器 + `isp_eval_html_report` + `isp_eval_html_parse` + `isp_eval_html_image`；缺失解析/嵌图目标时 7 个完整套件返回 77 并在配置日志标注 UNRUN/SKIPPED（未执行、不计通过）。
- **仅含呈现层的部分构建**：零告警；CTest 259 total / 252 passed / 7 skipped；`html_qa.expected_table` 与 `html_qa.cli_contract` 实际通过，7 个完整套件 Skipped。
- **v0.6.0 集成后（含独立解析、图像嵌入与 QA 套件）**：干净构建零告警，全量 CTest **273 total / 273 passed / 0 failed / 0 skipped**（既有 250 项 + `html_parse.*` 7 项 + `html_image.*` 7 项 + `html_qa.*` 9 项全部实际执行通过）：
  - `html_qa.expected_table`、`html_qa.cli_contract`：通过。
  - `html_qa.image77`：实际生成并核对 77/77 图像报告 → 离线 HTML（43754 checks，0 failures）。
  - `html_qa.trace45`：实际生成并核对 45/45 日志报告 → 离线 HTML（13308 checks，0 failures）。
  - `html_qa.offline_move`（5725 checks）、`html_qa.negative_missing_image`（1083）、`html_qa.negative_inconsistency`（175）、`html_qa.negative_chinese`（1214）、`html_qa.negative_crop_error`（919）：全部实际执行 0 failures。
  - 真实解析层接受中文特殊字符/CSV 转义夹具，并将非法 UTF-8 字节传给呈现层替换为 U+FFFD；未放宽任何冻结预期或断言。

## 6. 浏览器目视检查与复验方法

- **复验方法（不依赖任何预存截图或在线服务）**：用现有 CLI 与生成器生成报告并运行 `isp_eval report`，把单个 HTML 复制到空目录；用任意现代桌面浏览器离线打开（可选无头模式），分别按桌面约 1280×900 与移动约 390×844 视口检查 DOM/图片加载状态/网络事件；不依赖任何预存截图或截图文件。
- **实际打开的三种页面与浏览器级结果**：
  - **图像有代价例** `sharpness_sidefx.html`（`synthetic_sharpness_sidefx`，`improved_with_cost/cost`）：8 张内嵌图全部加载完成且均为 `data:image/png`；2 个 ROI：`edge` OFF/ON 16×48、AB 36×48（=2×16+4），`flat` OFF/ON 32×48、AB 68×48（=2×32+4）；7 个无效/非零副作用卡片按预期显示；桌面整页 1280×4054，移动整页 390×12112。
  - **证据不足图像例** `alsc_unverified.html`（`synthetic_alsc_overcorr_saturated`，`unverified/unmeasured`）：20 张内嵌图全部加载完成；5 个 ROI（`center` 及四角）OFF/ON/diff 均 16×12、AB 36×12；7 项指标全部为无效 `—` 并保留 `saturated_roi:corner_tl:arm_b`；桌面整页 1280×5379，移动整页 390×14074。
  - **日志例** `ae_control_log.html`（`synthetic_ae_control`）：0 张图片、无局部图区；三轴 `log_format=valid` / `controlled_ab=improved` / `hardware_evidence=unverified` 与独立 `side_effect=clean` 分列，参考表、原始字段表与完整指标表完整；桌面整页 1280×2655，移动整页 390×5505。
  - **离线/无 JS/无外链浏览器证据**：三页面 `document.scripts.length=0`、`link=0`、`a/iframe/object/embed=0`；网络事件仅 `file:` 页面本身与 `data:image/` 内嵌数据（HTTP/HTTPS 请求 0）；浏览器日志错误/异常 0；所有 `<img>` 均 `complete=true` 且 `naturalWidth>0`，并排 AB 图 `naturalWidth == 2×OFF宽度+4` 在全部 ROI 成立——浏览器实际渲染并显示了并排图。移动视口 `scrollWidth=390` 与视口一致，无整页横向溢出。
- **可见结果与限制**：
  - 三页首屏/结论/收益代价卡/完整指标表/原始字段排版正常；合成徽章与横幅清晰；ALSC 的 `unverified`/`unmeasured` 为黄色警示样式，7 项无效指标均显示 `—` 而非 0；日志页硬件证据 `unverified` 独立黄色标识，且无任何伪造图片或局部图区。
  - 图像两页四格局部图均实际显示；并排 AB 图可见左 OFF、右 ON 与中间灰色条（`corner_tl` 左绿右粉、中间灰条可见），尺寸标题与说明（`2×ROI 宽 + 4`、diff 0–255 不放大不代表改善方向）一致。
  - 小屏 390×844：首屏卡片单列堆叠、局部图单列、文字可读、无整页横向溢出；不足是窄屏表格单元格换行较碎（例如单位 `count` 被拆行、`有效（true）` 多行），且默认自适应预览会把 16×12/16×48 的极小 ROI 放大铺满卡片（`image-rendering:pixelated` 像素块明显，页面同时标明真实像素尺寸并提供纯 CSS “查看原尺寸”复选框；目视未逐一勾选验证 1:1 切换）。
  - 页面默认展开原始字段与完整指标表，桌面整页较长（图像例 4054/5379 px、日志例 2655 px，移动整页 5505–14074 px），需滚动查看；无顶部导航/返回顶部控件（非契约要求，仅记录体验限制）。
  - 浏览器目视结果依赖本地浏览器/字体渲染，仅作为本地离线复验记录；不修改产品、不联网、不安装/下载。

## 7. 保留限制

- 全部 273 项 CTest 已实际通过；`html_qa.*` 9 项在真实 CLI + 真实解析/嵌图库下全部通过，无 Skipped。
- 负例 `negative_chinese` 已验证真实解析层接受合法 UTF-8 中文/特殊字符并在渲染层转义，以及非法 UTF-8 字节透传到呈现层替换 U+FFFD；未放宽任何断言。
- 浏览器目视使用本地现有桌面浏览器离线完成，不附带截图文件；如需复核，按 §6 方法在本地浏览器打开生成的 HTML 即可。
- 未修改产品、旧测试或顶层 CMake；未联网、未安装/下载、未推送。
