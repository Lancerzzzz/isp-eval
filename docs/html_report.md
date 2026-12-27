# v0.6 离线视觉报告（HTML）契约与实现说明

本文件说明 v0.6.0 的离线视觉报告：**复用现有 v0.5 `run` / `trace` 报告输出的公共 C11 接口**、**单文件离线 HTML 呈现层**、**报告目录解析流**、**局部 PPM 图像嵌入流**、**CLI `report` 子命令**与**独立 QA 验收**。

> 边界：`report` 只读取现有报告目录中的 `summary.txt`、`metrics.csv` 与 `crops/` 引用；不读取 manifest、原始 ISP 输出、原图、参考图或 trace 逐帧 CSV，不调用 ISP/SDK/求值器，不重算分数/指标或改变判据，不驱动硬件，不访问网络。产品保持纯 C11 + 标准 C 库，无 Python/Node/第三方运行时；输出为单个 UTF-8 HTML 文件，内联 CSS、无 JavaScript、无外链、无网络请求（CSP 仅允许内联样式与 `data:` 图像）。

## 1. 复用现有输出的契约

现有 v0.5 产物（见 [`report.md`](report.md)、[`results.md`](results.md)、[`contract.md`](contract.md) §6/§13）：

| 输入 | 内容 | 复用规则 |
|---|---|---|
| `<report>/summary.txt` | 图像 18 行冻结键值 + `metrics:` + `crops:`；trace 固定键值（含三轴与 side_effect）+ `references:` + `missing_fields` / `frame_reference_missing` + `metrics:` | 仅解析报告既有文本；不补全缺失字段、不重算判定 |
| `<report>/metrics.csv` | 固定 11 列表头 `module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason`，RFC4180 转义 | 作为指标显示文本的权威来源（保留逗号/引号/控件字符的安全转义）；与 summary `metric:` 行交叉校验数量与 `metric_id/role/direction/valid` |
| `<report>/crops/<roi>_{off,on,ab,diff}.ppm` | 同 ROI 的 PPM P6 RGB8 局部图（AB 宽 `2*width+4`，中间 4 像素灰条；diff 逐通道 `abs(A-B)`，0..255 不放大） | 解析层只校验引用格式；图像层只读被引用的 4 类 PPM 并转成浏览器可显示的无损 PNG data URI；缺图/坏图/超限诚实占位，不造图 |
| `crop: ...` / `crop_error: ...` | 成功 ROI 或失败原因（整体/逐 ROI） | 原样展示 ROI 与错误原因；`crop_error` 不阻断 HTML 生成 |
| 无效指标（`valid=false`） | 数值列空/`n/a`，`invalid_reason` 必填 | 显示“无效 + 原因”，数值用 `—`，绝不按 0 展示 |
| 来源与三轴 | `provenance`/`data_note`；trace 的 `log_format` / `controlled_ab` / `hardware_evidence` / `side_effect` 各自 reason/note | 合成自检与真机来源分开标识；三轴与代价分别展示；`unverified`/`unmeasured` 绝不写成“通过”或“已核实” |

不读取：manifest / `*.ini`、原始媒体、trace CSV、参考媒体、`crops/` 内未被 `crop:` 引用的文件、目录清单或环境信息；HTML 中不写入输入/输出路径、时间戳、主机名或无关原始文件。v0.5 输入/报告契约、`run`/`trace` 行为与退出码保持兼容；离线 HTML 报告由 v0.6.0 引入，当前产品版本 `0.8.1`；旧模块报告仍可读，P0 报告须用识别新增模块标识的 `report`，不能交给原版 v0.7.0 重渲染。

## 2. 公共接口：`include/isp_eval/html_report.h`

公共头由 HTML 报告层独占，并包含进 `include/isp_eval/isp_eval.h`。所有结构在公共头中完整定义；错误码复用 `isp_eval_status`。

### 2.1 资源上限（所有流共同遵守）

| 常量 | 值 | 含义 |
|---|---:|---|
| `ISP_EVAL_HTML_MAX_METRICS` / `MAX_CROPS` / `MAX_CROP_ERRORS` / `MAX_REFERENCES` | 16 / 16 / 17 / 8 | 对齐 v0.5 集合上限 |
| `ISP_EVAL_HTML_MAX_SUMMARY_BYTES` | 262144 | `summary.txt` 最大读取字节数 |
| `ISP_EVAL_HTML_MAX_METRICS_CSV_BYTES` | 1048576 | `metrics.csv` 最大读取字节数 |
| `ISP_EVAL_HTML_MAX_IMAGE_SOURCE_BYTES` | 12582912 | 单个 PPM 局部图最大字节数 |
| `ISP_EVAL_HTML_MAX_IMAGE_PIXELS` / `MAX_IMAGE_DIMENSION` | 4194304 / 16384 | 单图像素/宽高上限 |
| `ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES` | 16777216 | 单图 data URI 上限 |
| `ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES` | 33554432 | 全部内嵌 data URI 累计上限 |
| `ISP_EVAL_HTML_MAX_OUTPUT_BYTES` | 67108864 | 输出 HTML 最大字节数 |

### 2.2 数据模型与模型辅助函数

- 固定布局结构：`isp_eval_html_report`（`kind` + 公共字段、图像 `run` 字段、trace 字段、`metrics[]`/`crops[]`/`crop_errors[]`/`references[]`）、`isp_eval_html_metric`、`isp_eval_html_crop_entry`、`isp_eval_html_crop_error`、`isp_eval_html_reference`。数值为报告原文本，不重排/不重算。
- 图像模型：`isp_eval_html_images` / `isp_eval_html_roi_images` / `isp_eval_html_image`（`present`、`mime`、`width`、`height`、堆字符串 `data_uri`、`error`）。
- 模型辅助（`src/html_report/html_model.c`）：`isp_eval_html_report_init/free`、`isp_eval_html_report_add_metric/crop/crop_error/reference`、`isp_eval_html_images_init/free/add_roi`、`isp_eval_html_copy_text`；达到上限或超长返回 `NULL`/`false`，不静默截断。

### 2.3 呈现层（`src/html_report/`，目标 `isp_eval_html_report`）

```c
isp_eval_status isp_eval_html_render(const isp_eval_html_report *report, const isp_eval_html_images *images,
                                     char **out_html, size_t *out_size, isp_eval_error *err);
void isp_eval_html_free(char *text);
isp_eval_status isp_eval_html_write_file(const isp_eval_html_report *report, const isp_eval_html_images *images,
                                         const char *out_path, isp_eval_error *err);
```

- `isp_eval_html_render()`：纯内存确定性渲染；未知 `kind`/空参数/计数超限返回 `INVALID_ARG`，内存不足 `NO_MEMORY`，累计图像或输出超限 `UNSUPPORTED`；单图 data URI 非法/超限显示“该图不可用：原因”占位。
- `isp_eval_html_write_file()`：只写一个**新文件**，不创建父目录；拒绝空/超长路径、以分隔符结尾、已存在目录、**任何已存在文件**（因此 `summary.txt`、`metrics.csv`、`crops/*.ppm` 或任意已有文件不会被覆盖）；失败或超限时删除半成品。
- 输出保护：`ISP_EVAL_HTML_MAX_OUTPUT_BYTES`、单图 URI 白名单与上限、累计图像上限均在呈现层强制。

### 2.4 解析流（`src/html_parse/`，目标 `isp_eval_html_parse`）

```c
isp_eval_status isp_eval_html_parse_directory(const char *input_dir, isp_eval_html_report *out,
                                              isp_eval_error *err);
```

- 只读取 `<input_dir>/summary.txt` 与 `<input_dir>/metrics.csv`（常规文件，受大小上限约束）；绝不读取 `crops/`、清单、原图、trace CSV 或其他文件，不写文件、不调用求值器、不重算。
- 根据冻结键值识别 `IMAGE_RUN` / `TRACE`；严格解析字段、`metric:`、`crop:`、`crop_error:`、`reference:`、`missing_fields`、`frame_reference_missing`；拒绝 NUL/超限/超长字段/重复或冲突键/畸形行/非法枚举（`ISP_EVAL_ERR_FORMAT`），不静默截断。
- `metrics.csv` 为指标显示文本权威来源：RFC4180 解析，冻结 11 列表头，`module` 一致，行数与 summary `metric:` 行一致并逐行交叉校验 `metric_id/role/direction/valid`；无效指标数值列为空。
- `crop:` 引用必须严格等于 `crops/<roi>_{off,on,ab,diff}.ppm`，ROI 名 `[A-Za-z0-9_-]{1,63}`，拒绝 `..`、绝对路径、反斜杠与其他文件名。
- 缺失/不可读文件返回 `MISSING_INPUT`/`IO`；格式/超限返回 `FORMAT`；调用方始终调用 `isp_eval_html_report_free()`。

### 2.5 图像嵌入流（`src/html_image/`，目标 `isp_eval_html_image`）

```c
isp_eval_status isp_eval_html_load_crop_images(const char *input_dir, const isp_eval_html_report *report,
                                               isp_eval_html_images *out, isp_eval_error *err);
```

- 只读取 `<input_dir>/crops/` 下被 `report->crops[]` 引用的 PPM P6 文件；打开前再次校验引用与 ROI 合法，只打开解析后的常规文件（拒绝符号链接/重解析点），不写文件、不列举目录。
- 校验文件大小、P6 头（无注释、maxval 255、宽高与载荷匹配）、尺寸上限；纯 C11 将 RGB8 无损转为 PNG（stored deflate 块）+ base64 data URI，填 `present/mime/width/height`，不缩放/不改像素/不放大 diff。
- 缺失/不可读/畸形/超限的单张 crop：`present=false` 与简短原因（不含绝对/机器路径、报告目录路径或原始内容），继续处理其余图，整体返回 `OK`；`crop_count == 0` 时不读任何文件。致命错误仅参数错误、内存不足或累计图像超限。

### 2.6 独立 QA（`tests/html_qa/`，目标 `isp_eval_test_html_qa`）

- 纯 C11、不链接产品库，驱动真实 CLI 与五套生成器做黑盒验收；详见 [`qa_html.md`](qa_html.md)。
- 覆盖 77 图像 + 45 日志冻结预期表、离线移动/诱饵文件、缺图/坏图、全局/逐 ROI `crop_error`、中文/CSV 转义/XSS/非法 UTF-8、summary/CSV 不一致与路径穿越、已有输出拒绝覆盖/输出为输入文件拒绝/已有目录/缺父目录/超限、CLI 帮助与退出码、资源上限、浏览器离线目视复验。

## 3. 页面呈现规则（`src/html_report/html_render.c` + `html_style.c`）

- 单文件：`<!DOCTYPE html>`、`lang="zh-CN"`、meta charset/viewport/color-scheme/referrer、CSP `default-src 'none'; img-src data:; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'`、单个内联 `<style>`。
- 第一屏：用例/记录 ID、模块、场景、来源徽章与横幅、结果卡与“一句话解读”。图像显示 `verdict`/`side_effect`/开关确认与目标指标 A→B/单位/差量/方向；trace 显示 `log_format`/`controlled_ab`/`hardware_evidence`/`side_effect` 四卡与原因/目标数值；`synthetic_selfcheck` 明确标“合成自检 · 非真机/非硬件验收”。
- 主收益与代价：按报告真实 `role` 展示目标指标卡片与“非零差量或无效”的副作用指标卡片；方向/单位/A 值/B 值/差量/有效性与原因；不跨单位评分、不计算百分比、不补造阈值或时间序列；无效指标显示 `—` 并注明不按 0 处理。
- 局部图（仅图像报告）：每个 `crop:` ROI 展示 OFF、ON、并排 AB、绝对差异图四格（`data:image/png;base64,...` 内嵌；不可用则“该图不可用：原因”占位，不生成 `<img>`）；标题标注实际像素尺寸；说明同 ROI 同尺寸、AB 宽 `2×宽+4` 灰条、diff 逐通道 0–255 不放大不代表改善方向；纯 CSS checkbox “查看原尺寸”切换，无 JavaScript。trace 不渲染任何图像或局部图区。
- 缺失证据与边界：单列无效指标原因、`crop_error`、不可用局部图原因、未验证原因、开关未确认、副作用未测量、trace `missing_fields`/`frame_reference_missing`/需复核参考与参考声明表；无可列项时明确说明。
- 长表与样式：完整指标表、参考表、原始字段在 `<details class="fold" open>` 中可折叠；`@media (prefers-color-scheme:dark)` 暗色、`@media (max-width:640px)` 小屏单列与表格横向滚动、`@media print` 打印可读；`image-rendering:pixelated`。
- 安全：所有动态文本/属性按有界长度读取并转义 `& < > " '`、替换控制字符、非法 UTF-8 替换为 U+FFFD、保留合法中文；图像 data URI 仅白名单 `data:image/(png|bmp|jpeg|gif|webp);base64,` + 严格 base64 字符/填充/长度；拒绝 `http:`/`javascript:`/SVG/HTML/data 文本 URI 且不回显；无 `<script>`/`<link>`/`@import`/`url(`/`<a href>`/`<iframe>`/`<object>`/事件属性、无输入/输出路径或时间戳。
- 分享提醒：HTML 内嵌局部图与报告文本字段（如设备/场景/配置/参考来源等）；对外分享前请自行审查截图与文本是否适合公开。

## 4. CLI `report` 分派

```text
isp_eval report --input <dir> --out <html-file>
isp_eval report --input=<dir> --out=<html-file>
```

- `src/cli/cli_args.c` 新增 `report` 命令与 `--input`（仅 `report` 接受）；`--out` 在 `report` 下为输出 HTML 文件路径；重复/缺值/空值/未知选项（含 `report` 的 `--manifest`/`--crop-frame`、`run`/`trace` 的 `--input`）为用法错误退出 `2`。
- 退出码：`0` HTML 已写出；`2` 用法错误；`3` 输入/解析/嵌图/输出写入错误或缺少依赖（不写 HTML）；`4` 内部错误/内存不足（不写 HTML）。错误写 stderr。
- 构建期自动探测 `isp_eval_html_report`、`isp_eval_html_parse`、`isp_eval_html_image`；三者齐全时 `cli_report()` 依次调用解析 → 嵌图 → 写新 HTML 并释放资源。缺少解析/嵌图库时明确报 `HTML report generation is not available in this build ...; no HTML was written` 并退出 `3`，不创建输出文件。
- 现有 `run`/`trace`/`--version`/`--help` 行为保持；当前 `--version` 输出 `isp-eval 0.8.1+git.<commit> (contract 1)`（无 Git 信息时省略 `+git.<commit>`；v0.6.0 时为 `0.6.0`）；`--help` 含 `report --input <dir> --out <html-file>`。

## 5. 构建、测试与实测

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

- v0.6.0 干净构建（GNU 8.1.0 + Ninja + VS CMake，`-Wall -Wextra -Wpedantic`）零告警；全量 CTest **273/273 通过、0 failed、0 skipped**：既有 v0.5 242 项 + `v0.6` 呈现/CLI 8 项（`html_report.*` 7 + `cli.report`）+ `html_parse.*` 7 项 + `html_image.*` 7 项 + `html_qa.*` 9 项。
- 真实 CLI 核对：77 图像（`synth` 19 + `synth_detail` 15 + `synth_optics` 16 + `synth_render` 27）与 45 日志（`synth_trace` 15 族 × 3）全部 `run`/`trace` 退出 0 → `report` 退出 0；178 个 ROI 的 712 张 crop 全部内嵌，判定/指标/三轴/硬件 `unverified`/缺失证据完整保留；删除生成器样本与原始报告目录后仅凭报告目录副本重渲染 122/122 字节一致，HTML 移动到独立目录无需其他文件。
- 缺图/覆盖路径：删除或截断 crop PPM 时 CLI 仍退出 0 并显示占位；`crops/` 缺失时 0 图 + 全部占位；已有输出文件、输入 `summary.txt`、已有目录、缺父目录、超限/坏 CSV/路径穿越等均退出 3 且不写半成品（由 `html_qa.*` 与 `cli.report` 覆盖）。
- 浏览器离线目视复验记录见 [`qa_html.md`](qa_html.md) §6（本机桌面浏览器离线，无脚本/外链/网络请求，图像均可加载，并排 AB 宽度关系与移动视口无横向溢出均实测；不随仓库携带截图）。

## 6. 目录归属与当前状态

已合入并验证：

- 公共头与顶层构建：`include/isp_eval/html_report.h`、`include/isp_eval/isp_eval.h`、`CMakeLists.txt`
- 呈现层：`src/html_report/`（`html_model.c`、`html_render.c`、`html_style.c`、`html_internal.h`、`CMakeLists.txt`）
- 解析流：`src/html_parse/`（`html_parse.c`、`CMakeLists.txt`）与 `tests/html_parse/`
- 图像嵌入流：`src/html_image/`（`html_image.c`、`CMakeLists.txt`）与 `tests/html_image/`
- CLI 分派：`src/cli/cli_args.[ch]`、`src/cli/cli_main.c`、`src/cli/CMakeLists.txt`
- 测试与 QA：`tests/html_report/`、`tests/cli/test_cli_report.c`、`tests/html_qa/`
- 文档：`docs/html_report.md`、`docs/qa_html.md`、`docs/README.md`、`README.md`、`docs/contract.md`、`docs/results.md`、`docs/next.md` 等
- 数据集元数据索引：[`docs/datasets/README.md`](datasets/README.md) 与 [`datasets/catalog/`](../datasets/catalog/samples.csv)（仅公开文档/CSV 元数据，不含媒体，不是同源 OFF/ON 开关对）

保留限制：仓库不附真实数据集、真实设备日志、预编译二进制或媒体；HTML 浏览器目视结果依赖本地浏览器/字体渲染，属于本地复验记录；报告仅呈现既有评测结果，不构成真机画质、硬件执行或验收结论；`synthetic_selfcheck` 与 `hardware_evidence` 边界不变。
