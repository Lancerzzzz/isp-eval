# W8 报告（`isp_eval_report`）实现说明

本路独占 `src/report/**`、`tests/report/**`、`docs/report.md`，实现冻结的
`isp_eval_report_write()`（`include/isp_eval/report.h`，契约 `docs/contract.md` §6）。
纯 C11 + 标准 C 库，零额外运行时依赖；未修改公共头、顶层 `CMakeLists.txt` 或任何他人目录。

## 1. 目标与 CMake 接入

- 库目标：`isp_eval_report`（STATIC，源文件 `src/report/report.c`），由顶层固定列表自动纳入。
- `src/report/CMakeLists.txt`：
  - 始终 `PUBLIC` 链接 `isp_eval_core`（提供公共头、RGB 换算、源包装）。
  - 当 `TARGET isp_eval_io` 存在时（W2 已合入）自动 `PUBLIC` 链接 `isp_eval_io`。
  - 调用顶层 `isp_eval_enable_warnings()`，GCC 8.1 `-Wall -Wextra -Wpedantic` 零告警。
- 报告内部只通过 `isp_eval_file_source_open()` 重新打开 `manifest->arm_a` / `arm_b` 取同帧；
  不读取 RAW、不调用模块求值器、不打开参考源、不拥有调用方传入的 manifest/result/options。
- 最终 CLI 链接 `isp_eval_report` 即可（`isp_eval_io` 存在时由 PUBLIC 依赖传递）；
  `isp_eval_report` 本身不包含任何测试假源或 IO 实现。

## 2. 输出文件（全部二进制 `"wb"` 写入，显式 `\n`，不使用时间戳/主机信息）

`options->output_dir` 必填非空；W8 仅创建单层 `output_dir` 与 `output_dir/crops/`，
`output_dir` 的父目录必须已存在（不递归创建父目录）。`crop_frame_offset` 必须小于
`manifest->frame_count`；`evaluator_version` 必填非空。

优先级：写失败时返回明确错误码并在 `err` 写可读原因；局部图不可生成不阻断
`summary.txt` / `metrics.csv`（按契约返回 `ISP_EVAL_OK` 并在摘要中记录 `crop_error:`）。

| 文件 | 内容 |
|---|---|
| `<output_dir>/summary.txt` | UTF-8、`\n`、无 BOM/时间戳；18 行冻结键值 + `metrics:` 指标行 + `crops:` 局部图/错误行 |
| `<output_dir>/metrics.csv` | UTF-8、无 BOM、`\n`、小数点为 `.`；固定表头 + 每指标一行；文本字段 RFC4180 转义；无百分比列 |
| `<output_dir>/crops/<roi>_off.ppm` | A 臂（OFF）ROI，RGB8 PPM P6，宽高与 ROI 一致 |
| `<output_dir>/crops/<roi>_on.ppm` | B 臂（ON）同一 ROI、同一显示换算 |
| `<output_dir>/crops/<roi>_ab.ppm` | 并排图：宽 `2*width+4`、高 `height`，左 OFF、右 ON，中间 4 像素 `(128,128,128)` |
| `<output_dir>/crops/<roi>_diff.ppm` | 差异图：同 ROI 尺寸，每通道 `abs(A-B)`（0..255，不放大不缩放） |

所有 PPM 头固定为 `P6\n<w> <h>\n255\n` 后紧接二进制 RGB（无注释/无 CRLF）。

## 3. `summary.txt` 具体规则

前 18 行为契约冻结键值行（顺序固定）：

```
case_id / module / scene / provenance / data_note / source_id / source_frames /
exposure_group / arm_a_config / arm_b_config / switch_confirmed / evaluator_version /
contract_version / verdict / verdict_reason / side_effect / side_effect_note / crop_frame_offset
```

- `data_note` 冻结文本：
  - `real_device`: `real device ISP output comparison`
  - `synthetic_selfcheck`: `synthetic self-check only; does not validate a real ISP or real-device image quality`
  - 这样合成自检与真机输出在摘要中一眼可区分，不会把合成结果表述为真机 ISP 效果。
- `module` 取 `manifest->module` 的 token（若为 `unknown` 则回退 `result->module`），
  `contract_version` 取 `ISP_EVAL_CONTRACT_VERSION`（当前 `1`）。
- `verdict` / `verdict_reason` / `side_effect` / `side_effect_note` 直接取 `result`，
  `unverified` 时保留明确的原因文本（如 `switch_not_confirmed`、`side_effect_not_measured`、
  `target_metric_invalid: <id>: <reason>`），不隐藏、不改写为“通过”。
- 指标行（每个 `result->metrics[i]` 一行，顺序不变）：

```
metric: <id> | <label> | role=<target|side_effect> | direction=<higher_is_better|lower_is_better|none> | unit=<unit> | a=<%.6g 或 n/a> | b=<%.6g 或 n/a> | delta=<%.6g 或 n/a> | valid=<true|false> | reason=<invalid_reason 或 ->
```

  有效指标输出 `a/b/delta` 数值、`valid=true`、`reason=-`；无效指标三项数值为 `n/a`、
  `valid=false`、`reason=<invalid_reason 或 ->`。方向（`direction`）与角色（`role`）显式可读，
  便于判断 A/B 数值变化方向与目标/副作用归属。
- `crops:` 后：
  - 某 ROI 四张图全部成功：写一行
    `crop: <roi_name> off=crops/<roi_name>_off.ppm on=crops/<roi_name>_on.ppm ab=crops/<roi_name>_ab.ppm diff=crops/<roi_name>_diff.ppm`。
  - 源打不开/读失败/A-B 元数据不一致/帧越界/crops 目录不可建等整体失败：写一行
    `crop_error: <reason>`。
  - 混合场景（部分 ROI 成功、部分 ROI 越界或写失败）：成功 ROI 写 `crop:` 行，
    失败 ROI 写 `crop_error: <roi_name>: <reason>`。
  - 未生成局部图时仍写出 `summary.txt` 与 `metrics.csv` 并返回 `ISP_EVAL_OK`。
- 摘要中的自由文本字段会把 CR/LF/其他控制字符替换为空格，保证冻结行结构不被破坏；
  正常 manifest（W2 已禁止控制字符）不受影响。未额外追加 `note:` 行，输出保持最小冻结格式，完全可复现。

## 4. `metrics.csv` 规则

固定表头：

```
module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason
```

- 每指标一行，顺序同 `result->metrics`；`module` 为模块 token（规则同上）。
- 数值用 `%.6g`（`format_number()` 额外把 locale 小数分隔符逗号规范为 `.`，保证小数点恒为 `.`）；
  `delta = b - a`。
- 有效指标：`a_value/b_value/delta` 填数值，`valid=true`，`invalid_reason` 为空字段。
- 无效指标：三个数值列为空，`valid=false`，`invalid_reason` 填原因（不写占位数值）。
- 文本字段按契约 RFC4180 规则转义：仅当字段含 `,`、`"`、CR、LF 时加双引号，内部 `"` 写成 `""`；
  其余原样（不主动加引号/空格）。空字段保持为空。不输出百分比列。

## 5. 同帧局部图与转换细节

- **绝对帧选择**：`target_abs_frame = (uint64_t)manifest->start_frame + options->crop_frame_offset`。
  报告重新打开 A/B 文件源后 `reset()`，从绝对帧 0 顺序 `next()` 到目标帧；**绝不把
  `warmup_frames` 当作比较帧**（`warmup_frames` 只属于 pair reader 的预热区间，不参与
  `start_frame + offset` 计算）。A/B 同步前进取同一绝对帧。
- **同尺度**：OFF/ON/AB/diff 使用完全相同的 ROI 像素区域与同一套 `isp_eval_frame_to_rgb8()`
  冻结换算（NV12 按各自帧的 range/matrix，RGB24 原样复制），不做插值/缩放/锐化；
  `ab` 与 `diff` 直接由同尺寸转换结果拼装，避免不同尺度或不同显示换算造成伪差异。
- **防色度错位**：转换直接调用 core 的 `isp_eval_frame_to_rgb8(frame, roi.x, roi.y, roi.w, roi.h, ...)`
  并传入 ROI 的绝对坐标，色度最近邻取样 `(px/2, py/2)` 与 `stride_y/stride_uv` 行填充忽略
  全部由 core 统一处理；不自行实现 YUV→RGB，也不把 ROI 先切片再换算。
- **A/B 对齐检查**：检查 A/B 源 `info` 的 format/width/height/frame_count/range/matrix 一致，
  且实际帧视图与信息一致；任一不一致（图不对齐）记录 `crop_error: ab_mismatch: ...`，
  不生成可能误导的局部图。
- **越界/异常**：目标帧超出源帧数、ROI 越过帧边界、源读取失败、单 ROI 缓冲分配失败、
  PPM 写入失败等均转为 `crop_error`（整体或逐 ROI），`summary.txt` / `metrics.csv` 仍写出并返回 OK。
  单 ROI 写失败时删除该 ROI 已写出的部分 PPM，且不写其 `crop:` 行。
- 局部图生成前先写 PPM 头并检查每次 `fwrite` 与 `fclose`；任何一步失败都不宣称成功。
- 路径安全：实际文件路径由 `output_dir` 与合法 ROI 名拼接；ROI 名不会原样拼入路径前先校验。

## 6. 参数校验、路径与错误处理

`isp_eval_report_write()` 先做完整参数校验（全部通过后才创建任何目录/文件），失败返回
`ISP_EVAL_ERR_INVALID_ARG` 并写 `err.message`：

- `manifest` / `result` / `options` / `evaluator_version` / `output_dir` 为空或 NULL；
- `crop_frame_offset >= manifest->frame_count`（含 `frame_count == 0`）；
- `result->metric_count > ISP_EVAL_MAX_METRICS`、`manifest->roi_count > ISP_EVAL_MAX_ROIS`；
- 固定长度文本字段未 NUL 终止、有效指标 A/B 非有限值；
- ROI 名合法性：非空、长度 `< ISP_EVAL_NAME_MAX`（≤63）、字符集仅 `[A-Za-z0-9_-]`、
  清单内大小写敏感唯一；拒绝空名、`../`、`/`、`\`、空格、`.`、控制字符、未终止与重名，
  防止路径穿越/覆盖他人文件。

文件系统错误：

| 场景 | 行为 |
|---|---|
| 父目录不存在 / `output_dir` 无法创建 / `output_dir` 是普通文件 | 返回 `ISP_EVAL_ERR_IO`，写 `err`，不写成功报告 |
| `summary.txt` 打不开或写入/关闭失败（如被目录占用） | 删除半成品（若已创建），返回 `ISP_EVAL_ERR_IO` |
| `metrics.csv` 打不开或写入/关闭失败 | 删除半成品（若已创建），返回 `ISP_EVAL_ERR_IO` |
| `crops/` 无法创建（如被普通文件占用） | 摘要写 `crop_error: ...`，`summary.txt`/`metrics.csv` 仍写出，返回 `ISP_EVAL_OK` |
| 单个 crop PPM 写入失败 | 删除该 ROI 部分文件，写 `crop_error: <roi>: ...`，其余照常，返回 `ISP_EVAL_OK` |
| 源缺失/读取失败/帧越界/A-B 不一致 | 写 `crop_error: <reason>`，`summary.txt`/`metrics.csv` 仍写出，返回 `ISP_EVAL_OK` |
| 内存分配失败 | 参数/路径阶段返回 `NO_MEMORY`；crop 阶段记入 `crop_error` |

`err == NULL` 时所有错误仍以返回状态表达，不会解引用空指针。成功时不强制清空调用方的
`err`（契约要求调用方调用前 `isp_eval_error_clear`）。

## 7. 测试与可选文件源依赖

`tests/report/CMakeLists.txt`：

- 测试目标 `isp_eval_test_report`（源 `test_report.c`），通过编译定义注入
  `ISP_EVAL_REPORT_TEST_BINDIR="${CMAKE_CURRENT_BINARY_DIR}"`；所有临时文件只写到该构建目录内并自清理。
- 若 `TARGET isp_eval_io` 存在（当前全量构建已合入）→ 直接链接真实 `isp_eval_io`。
- 若局部裁剪构建中不存在 `isp_eval_io` → 仅测试范围编译 `tests/report/fake_file_source.c`
  为 `isp_eval_report_test_fake_io` 静态库并链接测试可执行；它是独立的极简内存假源，
  **不是** `isp_eval_io` 实现，不复制其代码、不链入 `isp_eval_report`、CLI 或任何生产目标。
  真实 `isp_eval_io` 存在时该分支自动失效，无需改动报告代码或测试代码。
- 测试夹具严格遵循契约文件格式（NV12 精确文件大小、行填充、范围/矩阵；PPM P6 精确头与载荷），
  因而同一套测试既能在假源上通过，也能在真实文件源上通过（当前全量构建使用真实 `isp_eval_io`）。
- CTest 名称前缀 `report.`，共 7 个主题：

| CTest | 覆盖 |
|---|---|
| `report.summary` | 18 行冻结头顺序/文本、真机 `data_note`、有效/无效指标行、CSV 精确内容、无 CR/BOM、PPM 最小尺寸与头 |
| `report.evidence` | `synthetic_selfcheck` 与真机 `data_note` 区分、`switch_confirmed=no`、缺参考/缺 ROI 无效指标原因、目标改善但副作用未测 → `unverified`/`side_effect_not_measured`、`target_metric_invalid` 详细原因、`n/a` 与 `valid=false` |
| `report.csv` | 含逗号/双引号/CR/LF 的 label/unit/reason 精确 RFC4180 转义与逐字节比对；摘要控制字符替换为空格、行数不被注入破坏 |
| `report.crops_nv12` | 带行填充 stride 的 NV12、5 帧序列、`start_frame=2/warmup=2` 下 offset 0/1 精确取绝对帧 2/3（防选错预热帧）、奇数 ROI 坐标色度对齐、OFF/ON/AB/差异逐字节对照 core 换算、AB 宽 `2w+4` 与 4 像素灰条、多 ROI（primary+guard） |
| `report.crops_ppm` | PPM P6 RGB24 单帧原样复制、不同尺寸 ROI（含非对称 `1×3`）、AB/差异布局与尺寸 |
| `report.crop_errors` | 源文件缺失、A/B range 不一致、ROI 越界（混合成功/失败）、`crops` 被文件占用、crop 文件被目录占用（逐 ROI 失败且其他 ROI 正常）、绝对帧超源帧数：全部写出摘要/CSV，OK + `crop_error`，且不生成误导图 |
| `report.paths` | 空/NULL 参数、`crop_frame_offset` 越界（`==frame_count`、超大值、`frame_count=0`）、指标/ROI 超上限、ROI 名穿越/分隔符/空格/点/空/未终止/重名（INVALID_ARG 且不创建任何输出）、`err==NULL`、缺父目录、`output_dir` 为普通文件、`summary.txt`/`metrics.csv` 被目录占用（必须返回 IO 而非 OK）、带尾斜杠 `output_dir` 规范化成功 |

构建与测试（本机工具链，见 README；未安装/下载/改全局设置）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

历史交付验证（v0.1 基线）：GNU 8.1.0 + Ninja，C11 无扩展，`-Wall -Wextra -Wpedantic` 零告警；
当时 CTest `8/8` 通过（`contract_core` + 7 个 `report.*`）。当前 v0.6.0 全量干净构建零告警、CTest 273/273 通过，`report.*` 7 项均实际执行。

## 8. 与其他模块的集成约定

- **W1 CLI**：按契约流程加载 manifest → 打开 A/B 与参考源 → 求值 → 调用
  `isp_eval_report_write(&manifest, &result, &options, evaluator_version, &err)`。
  `result` 应是已 `finalize` 的结果；`evaluator_version` 用构建注入版本/git 号且非空；
  `options.output_dir` 由 CLI `--out` 传入（父目录已存在）；`crop_frame_offset` 默认 0。
  CLI 可在报告返回后再关闭自己的源；报告内部自行打开/关闭文件源取同帧，不依赖 CLI 的源状态。
- **W2 IO / 可选文件源**：当前全量构建 `TARGET isp_eval_io` 存在，`isp_eval_report` 与
  `tests/report` 直接链接真实实现，测试假源不编译；局部裁剪缺失 `isp_eval_io` 时才回退假源。
  报告假定 `manifest->arm_a.path` / `arm_b.path` 为已解析路径（由 `isp_eval_io` 载入器规范化），
  且文件源遵守 `source.h` 所有权/流式契约（`get_info`/`reset`/`next`/`close`）。当前测试夹具已验证文件布局与契约一致。
- **W3–W7**：报告只读取 `manifest` 与已冻结的 `result` 结构，不依赖模块内部；`side_effect_note`、
  `verdict_reason`、`invalid_reason` 文本应清晰且单行（摘要也会把控制字符替换为空格）。
- **W9/W10**：合成样本必须保持 `provenance=synthetic_selfcheck`，报告会自动写合成专用
  `data_note`；缺证据场景报告不改变判定，仅如实呈现 `unverified` 与原因、逐 ROI 视觉对照。
