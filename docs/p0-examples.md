# P0 入门：生成并检查合成 A/B

这些原创小场景只用于演示怎样准备 NV12 和清单。它们标为
`synthetic_selfcheck`，不是实机 ISP、行业标板或画质验收数据。`benefit`、
`cost`、`identity` 是构造意图和目录名，**不是预报的模块结论或分数**。
正式输入约定见 [P0 接入契约](p0-evaluators.md)；遇到矛盾结果先看[判断误差与复核](p0-limitations.md)。

**先看构建范围。** v0.8.0 双模块构建可运行单帧 [`false_color_chart`](false_color_chart.md)
和实验性多帧亮度 [`luma_nr_multiframe`](luma_nr_multiframe.md)，不替代 v0.7.0
的 `false_color` 或 `luma_nr`。生成器默认写出九例，但双模块版只可实际评估六例。
多帧色度 `chroma_nr_multiframe` 三例仅供准备输入；`run` 提示缺库并退出 `3`，
不写报告。原单帧 `chroma_nr` 仍可用。工具只读已有文件，不需要调用或控制被测程序。

## 一、独立生成

用本机已有的 C11 编译器和 CMake。在仓库根目录执行（以下为 Ninja 布局，
Windows 可给可执行文件名加 `.exe`）：

```sh
cmake -S tools/synth_p0 -B build/synth-p0 -G Ninja
cmake --build build/synth-p0
mkdir build/p0-samples
./build/synth-p0/isp_eval_synth_p0 --out build/p0-samples
```

`--out` 必须是调用者指定、已存在的空目录；路径可以是相对或绝对路径。
工具只在该目录下新建 `p0/`，拒绝非空目录和覆盖。若一次写出中途失败，
请用新的空目录重跑。任选模块和变体，两者都省略时生成全部：

```sh
mkdir build/p0-chroma-one
./build/synth-p0/isp_eval_synth_p0 --out build/p0-chroma-one --module chroma_nr_multiframe --variant cost
```

每例独立位于 `p0/<module>_<variant>/`，包含 `case.ini`、`arm_a.nv12` 和
`arm_b.nv12`，清单引用相对文件名。可单独复制或移除任一案例，不影响其余。
全量为 9 例、27 个文件，NV12 数据共 7,133,184 字节。各帧 96×64，
Y/UV 行跨度均为 96 字节，原生 8-bit NV12、`limited`、`bt709`，每帧 9,216
字节。标板每臂 1 帧；两个降噪系列每臂各 64 帧（589,824 字节），全部计分
且无预热。图像逐帧生成，不依赖外部素材。

常规顶层构建也会生成 `isp_eval_synth_p0`（Ninja 布局在构建目录的
`tools/synth_p0/` 下）。开启 `BUILD_TESTING` 时，可运行
`ctest --test-dir <构建目录> -R 'synth_p0.frozen_examples' --output-on-failure`；
它校验冻结示例字节、配对、按路生成和目录保护，不执行三个增强评估器。

## 二、看懂九个例子

同一系列的 A 在三个变体中按字节相同。降噪例的潜在场景固定，A/B 使用分别
初始化并连续推进的确定性噪声流；`benefit` 与 `cost` 共用 B 的噪声实现，
只在指定保护区叠加已知损害。`identity` 的 B 逐帧原样复制 A，**不是把某一帧
反复重放**。两次写入不同空目录后，可用逐文件比较或 SHA-256 比较对应的
清单和 NV12；三个 `identity` 例子的两臂应各自按字节相等。

| 案例 | 区域用途 | 从 A 到 B 的构造 | 预期的物理方向，不是判分 | 不能据此解释 |
| --- | --- | --- | --- | --- |
| `false_color_chart_benefit` | `neutral_fine` 是已知中性细梳线；`color_fine_1`、`color_wide_1` 是同色真彩细线和宽带；`neutral_flat` 是无色平坦对照 | 只减弱沿中性线边缘注入的交替 UV 偏移，保留 Y 结构及真彩 | 中性边缘假彩幅度下降；真彩细线、宽带颜色和平坦区不变 | 仅凭输出不能证明天然纹理中性，或确定假彩来自去马赛克 |
| `false_color_chart_cost` | 同上，细线与宽带分别检查真色保留 | 执行同样的边缘抑制，同时把真彩细线、宽带的 UV 向中性压缩 | 中性边缘假彩下降，真彩也明显失色 | 局部或全局去色不是无代价假彩抑制 |
| `false_color_chart_identity` | 四区原样对照 | 复制 A | 假彩、真彩、亮度和对照区均不变 | A=A 只检查输入一致，不证明标板以外的行为 |
| `luma_nr_multiframe_benefit` | `y_flat` 用于观察亮度噪声；`y_weak_texture` 是弱压纹保护；`y_strong_texture` 是强纹理对照 | 在同一张静止压纹图上减小 Y 随机扰动，保留底层纹理 | 平坦区帧间 Y 波动下降；平均图上的弱压纹及强纹理基本保留 | 不能定位实际 ISP 降噪阶段，也不是对绝对噪声的标定 |
| `luma_nr_multiframe_cost` | 同上，强纹理区刻意不受损 | 保持同样的低噪声，再压低弱压纹的幅度 | 平坦区波动下降，但弱纹理减弱；强纹理不应掩盖弱区损失 | 静态低波动不能排除冻结或真实细节被抹掉 |
| `luma_nr_multiframe_identity` | 三个亮度区域原样对照 | 按相同索引复制 A 的全部 64 帧 | 每对相同，臂内噪声仍随帧变化 | 不能把逐对相同误解为冻结，也不能由此证明真机对齐 |
| `chroma_nr_multiframe_benefit` | `uv_flat` 观察平坦色度噪声；`uv_stable_color` 是稳定真色；`uv_color_detail` 是有共同 Y/UV 边界的彩色细节 | 减小平坦区 U/V 随机扰动，不改底层色度向量和亮度 | 平坦区帧间 U/V 波动下降；真色和彩色细节保留 | 不能由 NV12 证明 RAW 域色噪或内部处理路径 |
| `chroma_nr_multiframe_cost` | 同上，稳定真色和细节分开检查 | 保持同样的低噪声，再改变稳定真色的 UV 方向并降低幅度 | 平坦区波动下降、稳定真色偏色且变淡；细节区仍保留 | 去色或色相漂移不能用单个噪声数字抵消；不预测最终结论 |
| `chroma_nr_multiframe_identity` | 三个色度区域原样对照 | 按相同索引复制 A 的全部 64 帧 | 每对相同，臂内色度噪声仍随帧变化 | 不验证真实拍摄控制或任何绝对色准 |

## 三、运行标板示例并读报告

以下命令从仓库根执行。`isp_eval` 指已构建的 CLI，例如 Windows 上的
`.\build\dev\src\cli\isp_eval.exe`；独立构建生成器不会同时构建 CLI。
若 CLI 不在 `PATH` 中，可用实际路径替换 `isp_eval`，或先在 PowerShell
执行 `Set-Alias isp_eval .\build\dev\src\cli\isp_eval.exe`。
每次换一个新报告目录和新 HTML 文件名，父目录须已存在。若缺少所选模块，
`run` 退出 `3`、指出缺库且不写报告，这不是已测的 `unverified`。

```sh
isp_eval run --manifest build/p0-samples/p0/false_color_chart_benefit/case.ini --out build/p0-run
isp_eval report --input build/p0-run --out build/p0-report.html
```

`run` 产生 `summary.txt`、`metrics.csv` 和诊断裁剪；`report` 从这些文件生成
离线 HTML，不重算或改变结论。`--crop-frame` 可选择一个计分帧偏移，只影响
图示，不能用单帧裁图证明跨帧降噪效果。解读结果时：

- 先看 `summary.txt` 的判定、原因和代价，再用 `metrics.csv` 查看指标方向
  和数值。`valid=false` 的空值表示指标无效，不是零。即使某个目标指标有
  数值且朝有利方向变化，也不能推翻 `unverified`。
- `clean` 只表示已测保护区未发现超出规则的损害，不代表真实画质无损。
  `unverified` 与 `cost` 可以同时出现：目标改善尚未确认，已测损害不能忽略。
- 中性、真彩和静态须由操作者确认，工具不认证材料、现场或帧来源。若清单或
  文件错误导致没有报告，先看终端错误；这不同于评估后报告 `unverified`。

### 复现目标无效但保护区受损

只在合成副本中做这个对照，不改原样本。用 `cost` 的 B 保留真彩损伤，改用
`benefit` 的 B 作基线 A：两者中性区都已减弱假彩，但前者还削弱了真色。
以下 PowerShell 命令使用第一节全量导出的两个例子：

```powershell
$samples = 'build/p0-samples/p0'
$case = 'build/p0-no-baseline'
if (Test-Path $case) { throw '请换一个新目录' }
Copy-Item "$samples/false_color_chart_cost" $case -Recurse
Copy-Item "$samples/false_color_chart_benefit/arm_b.nv12" "$case/arm_a.nv12"
$ini = Get-Content "$case/case.ini" -Raw -Encoding UTF8
$ini = $ini.Replace('case_id = false_color_chart_cost', 'case_id = chart_no_baseline')
$ini = $ini.Replace('arm_a_config = synthetic neutral-line UV fringe', 'arm_a_config = synthetic attenuated fringe with intact color')
Set-Content "$case/case.ini" $ini -Encoding UTF8 -NoNewline
isp_eval run --manifest "$case/case.ini" --out build/p0-no-baseline-report
isp_eval report --input build/p0-no-baseline-report --out build/p0-no-baseline.html
Get-Content build/p0-no-baseline-report/summary.txt | Select-String '^(verdict|side_effect)'
Import-Csv build/p0-no-baseline-report/metrics.csv |
  Where-Object { $_.metric_id -in 'neutral_false_chroma','neutral_observed_chroma','color_fine_detail','color_wide_chroma' }
```

摘要应为 `unverified`，原因 `no_baseline_false_color_evidence:neutral_fine`，
同时为 `cost`，列出 `fine_loss:color_fine_1` 和 `wide_loss:color_wide_1`。
CSV 的 `neutral_false_chroma` 无效且数值留空，`neutral_observed_chroma` 只是
观察量；两条彩色保护指标仍有效且下降。不能把观察量当成有效目标，或因目标
无效就忽略已测损害。这个交叉组合只演示证据边界，不是拼接真实 A/B 的办法。
反过来，若 A 的低值可测，B 新出现可归因的中性细线伪彩、且上升超出规则，
则可判 `worse`，不要求 A 已有明显污染。双低、B 的结构证据不足或变化未超预算
不能据此判恶化。第六节包含只用于合成数据的反向对照。

## 四、把单例换成自己的 NV12

**按顺序自检：** 先用未改像素的对应合成例确认生成器、`run` 和 `report` 可用；
再核对来源与开关、布局与字节数、同索引几何/时间和真实区域内容；最后依次看
`verdict`、`side_effect`、CSV 的 `valid` 与一对裁图。报告有数字不代表整体可归因。

**先确认是一对可比输出。** 从已有导出记录找同一上游源帧、同一构图和曝光、
只改变待测开关的两份文件。A 为 OFF，B 为 ON。不要用同一机位的两次独立拍摄
代替同源帧。若没有已知标板材料或开关记录，先找有记录的其他样本；不要靠
修改标签把自然图变成标板。

下面假定已有文件是 `inputs/off.nv12`、`inputs/on.nv12`。只替换副本，文件名
不变就能沿用清单中的相对 `path`。**替换后先编辑清单，不要直接运行。**

```powershell
$case = 'build/p0-own'
if (Test-Path $case) { throw '请换一个新目录' }
Copy-Item build/p0-samples/p0/false_color_chart_benefit $case -Recurse
Copy-Item inputs/off.nv12 "$case/arm_a.nv12"
Copy-Item inputs/on.nv12 "$case/arm_b.nv12"
Get-Item "$case/arm_a.nv12","$case/arm_b.nv12" | Select-Object Name,Length
```

1. **改来源和配对。** 在 `case.ini` 中换掉示例的 `case_id`、`scene`、`source_id`、
   `source_frames`、`exposure_group`、两臂配置和 `description`。只有确实来自
   设备的输出才填 `provenance = real_device`；合成文件保持 `synthetic_selfcheck`。
   有记录确认开关才填 `switch_confirmed = yes`，否则填 `no`。标板只计一对：
   `frame_count = 1`，`start_frame` 是两文件内的同一绝对索引，从 0 开始；
   单帧文件用 `start_frame = 0`、`warmup_frames = 0`，不填静态开关。
2. **逐臂核对布局。** 从导出记录填写 `[arm_a]`、`[arm_b]` 的 `width`、`height`、
   `frames`、`stride_y`、`stride_uv`、`range`（`limited` 或 `full`）和 `matrix`
   （`bt601` 或 `bt709`）。除行跨度外，两臂规格相同。每臂字节数必须等于
   `frames × (stride_y × height + stride_uv × height/2)`。例如 1920×1080、
   双跨度 2048、单帧应为 3,317,760 字节。大小相符仍不能证明 UV 顺序、
   量程或矩阵正确，别沿用示例数值。详见[图像输入指南](image-input.md) §2.2。
3. **按原生网格重新选区。** 对照标板图纸或现场记录，在两臂同一位置取矩形；
   用左上角为原点的 Y 像素坐标，`x/y/width/height` 均取偶数，互不重叠、
   不越界。一个 UV 样点对应一个 2×2 Y 块；在该帧内，偶数坐标 `(x,y)` 的
   U 起点是 `stride_y × height + (y/2) × stride_uv + x`，V 紧随其后。
   核对导出端的色度采样位置、裁切原点和相位是否一致；工具按块取样，
   不识别或修正实际相位。不要按插值放大的 RGB 图判断细线是否可分辨。
4. **核对每个区域的材料和结构。** 公共几何下限为偶数对齐的 4×4 Y 像素，
   最多 16 区、合计不超过 262144 个 Y 像素。通过格式检查不是可测证明：
   标板模块每个用于定量的矩形两边均至少 8 个原生 UV 点，即 16×16 Y；
   小于此尺寸的可选平窗见下文的反证规则。各段坐标按自己的文件重填，不可照搬 96×64 示例。
   更多证据条件见[已知区域伪彩对照](false_color_chart.md)。

| 清单段与角色 | 选择依据 |
| --- | --- |
| `[roi.neutral_fine]` · `primary` | 由标板、材料与拍摄记录确认是中性的明暗细线。保留在原生 UV 网格仍可分辨、两侧都有支持的 Y 边缘；有周期时建议至少覆盖四个清晰周期。不要从近灰外观、低平均色度或自然图推断物理中性。 |
| `[roi.color_fine_1]` · `guard` | 确知有色的细线，在原生 UV 上仍有可辨的调制，并有同位置的 Y 结构；避开接缝、反光和无关图案。 |
| `[roi.color_wide_1]` · `guard` | 与细线同色料、同照明的宽带。整个被支持的有色材料应在亮度和 UV 上均匀，不能让一个均匀小块替有渐变、纹理或混色的整窗作证。允许无强异色的中性背景，但均值不能掩盖异质材料（`wide_not_flat` 时该组保护证据不足）。每组后缀配对，如 `_2` 对 `_2`。 |
| `[roi.neutral_flat]` · `guard`，可选 | 选独立、已知中性、亮度和色度都平坦的区域，避开阴影、边缘或渐变；量测优先同后缀的合格平窗，缺匹配时只借用唯一有足够几何支撑的平窗。不能把没有平窗解释为测得零。 |

**小窗只能反证，不能量测背景。** 合法但不足 8×8 原生 UV 点的可选平窗
会令 `neutral_flat_chroma` 无效（`optional_flat_undersupported`）；没有
声明时是 `optional_flat_absent`。没有可定量的控制窗时仍可依据名义 UV 中心
和中性细线的独立证据评价；小窗不会仅因尺寸使目标失格。但任何已声明的
平窗，即使没有被选为测量背景，都可能因区域性偏色或连续亮度边缘提供反证。
没有触发反证也不证明平坦或中性。若有明确反证，核对标板与配对，不要为获得
改善而删除该窗。

```sh
isp_eval run --manifest build/p0-own/case.ini --out build/p0-own-report
isp_eval report --input build/p0-own-report --out build/p0-own.html
```

若提示证据不足，先核对材料、配对和裁图位置。可从已有同源输出中另选有
足够亮度边缘、可分辨真彩细线和同色宽带的一对，或请采集方在相同条件下
重采并保留记录。若 A 没有可归因的假彩，保留未验证结论，不靠调换 A/B
或只挑 B 更好的局部来制造改善。

若 A/B 只有几何、UV 采样相位或裁切差异，变化不是独立去色证据；先核对
导出记录，不用移动、插值或自动对齐“修”出改善。图卡级位置存疑时，受混淆
区域的原位变化和相位线索仍可有数值，但不是已确认的去色或相对 Y 的相位代价。
`chart_y_geometry_uncertain` 不是物理位移证明；没有独立成本时是 `unmeasured`，
不是 `clean`。若另一个可比 ROI 的真彩损失已有独立证据，即使目标未验证也应
保留 `cost`。读取整体判定、CSV 有效位和代价备注，不从一张裁图反推原因。

### 小平窗与纯错位：合成自检对照

以下用第一节生成的 96×64、单帧、无填充的三个伪彩例，只改副本。`tiny-quiet`
把合成平窗改为 8×8 Y；`tiny-cast-cost` 在同大小平窗的 A 臂注入偏色，并用
已有真彩代价的 `cost` 作为基底；`shift-only` 从 `identity` 把 B 的 Y 和 UV
一起向右移动一格原生 UV（2 个 Y 像素），只在图像外缘回绕，不插值、不改幅度。
这些操作**不是**修复实际输入的办法。

```powershell
$samples = 'build/p0-samples/p0'
foreach ($id in 'tiny-quiet','tiny-cast-cost','shift-only') {
  $variant = @{'tiny-quiet'='benefit'; 'tiny-cast-cost'='cost'; 'shift-only'='identity'}[$id]
  $case = "build/p0-$id"
  if (Test-Path $case) { throw '请换一个新目录' }
  Copy-Item "$samples/false_color_chart_$variant" $case -Recurse
  $iniPath = (Resolve-Path "$case/case.ini").Path
  $ini = [IO.File]::ReadAllText($iniPath).Replace("case_id = false_color_chart_$variant", "case_id = $id")
  if ($id -like 'tiny-*') {
    $ini = $ini -replace '(\[roi\.neutral_flat\]\r?\nx = 4\r?\ny = 36\r?\nwidth = )40(\r?\nheight = )24', '${1}8${2}8'
  }
  if ($id -eq 'tiny-cast-cost') {
    $file = (Resolve-Path "$case/arm_a.nv12").Path
    $data = [IO.File]::ReadAllBytes($file)
    for ($y = 18; $y -lt 22; $y++) {
      for ($x = 4; $x -lt 12; $x += 2) {
        $data[6144 + 96*$y + $x] = 142
        $data[6144 + 96*$y + $x + 1] = 122
      }
    }
    [IO.File]::WriteAllBytes($file, $data)
  }
  if ($id -eq 'shift-only') {
    $data = [IO.File]::ReadAllBytes((Resolve-Path "$case/arm_a.nv12").Path)
    $moved = New-Object byte[] $data.Length
    for ($row = 0; $row -lt 96; $row++) {
      $offset = 96*$row
      [Array]::Copy($data, $offset + 94, $moved, $offset, 2)
      [Array]::Copy($data, $offset, $moved, $offset + 2, 94)
    }
    [IO.File]::WriteAllBytes((Resolve-Path "$case/arm_b.nv12").Path, $moved)
  }
  [IO.File]::WriteAllText($iniPath, $ini)
  isp_eval run --manifest "$case/case.ini" --out "$case-report"
  if ($LASTEXITCODE -ne 0) { throw "run failed: $id" }
  isp_eval report --input "$case-report" --out "$case.html"
  if ($LASTEXITCODE -ne 0) { throw "report failed: $id" }
  Get-Content "$case-report/summary.txt" | Select-String '^(verdict|side_effect)'
}
```

| 对照 | 如何读摘要与 CSV |
| --- | --- |
| `tiny-quiet` | `improved / clean`；目标有效，平窗行无效且留空。没有把小窗当成可量测背景。 |
| `tiny-cast-cost` | `unverified / cost`；`neutral_baseline_flat_offset:neutral_flat` 否决目标，平窗仍无定量值；独立的真彩细线与宽带损失保留。 |
| `shift-only` | `unverified / unmeasured`；目标无效，备注有 `chart_y_geometry_uncertain`。相关位置/相位观察量可能仍有效，不算真彩损失或相对相位代价。 |

## 五、静态多帧亮度：准备输入和计分窗口

- **选择清单。** 复制 `luma_nr_multiframe_benefit`，按第四节替换两臂文件，
  重填来源、配置、NV12 布局和区域。两臂 `frames` 填各自完整文件的总帧数，
  不是选来计分的对数。亮度目标用原始 Y；UV 只辅助检查变化或错位。
- **顺序和历史。** 用已有源帧索引、时间戳、曝光时间、增益、白平衡和处理
  记录逐对核对 A/B。两臂同索引须对应同一上游帧；核对起始状态、预热、
  历史帧、重置和丢帧记录。不同 ISO 的两组输出不是开关对；同 ISO 也不证明
  同源。不要重排、补帧、复制或搜索偏移来凑出对应关系。
- **窗口。** 公共格式允许 4–64 对连续计分帧。亮度 16–64 对走常规资格；
  7–15 对还须有两个隔开的时间组和每个平坦区的足够空间支撑，4–6 对不给目标方向。
  `start_frame` 是首个计分帧的绝对索引，从 0 开始。预热紧邻
  计分窗口之前，不参与统计；`warmup_frames <= min(start_frame, 16)`，
  `start_frame + frame_count <= min(frames, 128)`。例如 `start_frame = 2`、
  `warmup_frames = 2`、`frame_count = 32` 表示预热 0、1，计分 2 至 33；
  每臂至少 34 帧。预热不能补足计分帧数。短窗每个时间组至少三对，中间留一对
  不参与分组复测；目标经资格检查后仍使用完整计分窗口。
- **空间支撑。** `y_flat`（`primary`）先选真实均匀的表面，避开边缘、纹理、渐变和
  码值截断；低梯度截图或低时间波动不等于真实平坦。亮度模块每个 `y_flat`
  至少需 64 个 Y 像素，短窗还要求分离块支撑，不是公共的 4×4 几何下限。另选
  有可重复弱纹理的 `y_weak_texture`（`guard`），不能用另一块平场代替。
  建议加 `y_strong_texture`（`guard`），提供非周期、二维结构的配准依据；
  单条直边或周期条纹不足以确认配准。即使有 64 对，若弱纹理缺少足够
  可测样本或无法确认对齐，仍不能判改善。详见[亮度模式说明](luma_nr_multiframe.md)。
- **确认或停下。** 只有确认场景、照明、曝光、白平衡、几何和来源一致才填
  `static_scene_confirmed = yes`。该布尔值不证明静止、独立采样或历史一致。
  省略此键或填 `no` 都表示**未获肯定确认**，不等于证实运动。亮度报告只保留
  共同原因 `static_scene_not_confirmed:missing_affirmative_declaration`，
  不能区分省略和显式 `no`。
  有微动、漂移、冻结或来源疑点时，另选有记录、连续且稳定的同源窗口；
  找不到就请采集方重采并保存帧序与配置记录，不以低波动推断降噪。

## 六、运行亮度示例：对照完整窗口和短窗口

以下 PowerShell 命令使用第一节全量生成的合成文件和第三节的 CLI。先跑
伪彩与亮度的六例；其余对照只在合成副本上改清单，不改像素。用新的输出位置，
不要交换真实 A/B 来寻找更有利的结论。

```powershell
$samples = 'build/p0-samples/p0'
function Invoke-P0Case($manifest, $out, $crop = 0) {
  isp_eval run --manifest $manifest --out "$out-report" --crop-frame $crop
  if ($LASTEXITCODE -ne 0) { throw "run failed: $manifest" }
  isp_eval report --input "$out-report" --out "$out.html"
  if ($LASTEXITCODE -ne 0) { throw "report failed: $out" }
}
foreach ($module in 'false_color_chart','luma_nr_multiframe') {
  foreach ($variant in 'benefit','cost','identity') {
    $id = "${module}_$variant"
    Invoke-P0Case "$samples/$id/case.ini" "build/p0-$id"
  }
}
```

`short` 用 `benefit`；`short_weak` 用已有弱纹理损失的 `cost`，并把该例
`y_flat` 宽度从 40 缩至 16 来演示空间支持不足。`short_reverse` 交换 `short`
的 A/B 文件引用与配置说明，伪彩 `chart_reverse` 对原单帧 `benefit` 做同样交换。
两个 `static_*` 对照分别删除静态键、显式填 `no`。

```powershell
foreach ($item in @(
  @('false_color_chart',      'benefit', 'chart_reverse'),
  @('luma_nr_multiframe',     'benefit', 'short'),
  @('luma_nr_multiframe',     'benefit', 'short_reverse'),
  @('luma_nr_multiframe',     'cost',    'short_weak'),
  @('luma_nr_multiframe',     'benefit', 'static_missing'),
  @('luma_nr_multiframe',     'benefit', 'static_no')
)) {
  $module, $variant, $id = $item
  $case = "build/p0-$id"
  if (Test-Path $case) { throw '请换一个新目录' }
  Copy-Item "$samples/${module}_$variant" $case -Recurse
  $ini = Get-Content "$case/case.ini" -Raw -Encoding UTF8
  $ini = $ini.Replace("case_id = ${module}_$variant", "case_id = $id")
  $crop = 0
  if ($id -like 'short*') {
    $ini = $ini.Replace('start_frame = 0', 'start_frame = 2')
    $ini = $ini.Replace('warmup_frames = 0', 'warmup_frames = 2')
    $ini = $ini.Replace('frame_count = 64', 'frame_count = 8')
    $crop = 7
  }
  if ($id -eq 'short_weak') {
    $ini = $ini -replace '(\[roi\.y_flat\]\r?\nx = 4\r?\ny = 4\r?\nwidth = )40', '${1}16'
  }
  if ($id -like '*_reverse') {
    $ini = $ini.Replace('path = arm_a.nv12', 'path = swap').Replace('path = arm_b.nv12', 'path = arm_a.nv12').Replace('path = swap', 'path = arm_b.nv12')
    $ini = $ini -replace '(arm_a_config = )([^\r\n]+)(\r?\narm_b_config = )([^\r\n]+)', '${1}${4}${3}${2}'
  }
  if ($id -eq 'static_missing') {
    $ini = $ini.Replace('static_scene_confirmed = yes', '')
  } elseif ($id -eq 'static_no') {
    $ini = $ini.Replace('static_scene_confirmed = yes', 'static_scene_confirmed = no')
  }
  [IO.File]::WriteAllText((Resolve-Path "$case/case.ini").Path, $ini)
  Invoke-P0Case "$case/case.ini" $case $crop
}
Get-Content build/p0-short_weak-report/summary.txt | Select-String '^(verdict|side_effect|crop_frame_offset)'
Import-Csv build/p0-short_weak-report/metrics.csv |
  Where-Object { $_.metric_id -in 'luma_temporal_noise','y_window_temporal_rms','weak_y_detail','y_scoring_frames' }
```

| 合成示例 | 如何读这次报告 |
| --- | --- |
| 两路 `benefit` | `improved / clean`：有效目标降低，已测保护区未见超限损害。 |
| 两路 `cost` | `improved_with_cost / cost`：有效目标降低，但伪彩例真彩细线和宽带失色，亮度例 `weak_y_detail` 下降并指出受损局部。 |
| 两路 `identity` | `no_significant_change / clean`：同索引 A=B；亮度例不是把一帧重复 64 次。 |
| `chart_reverse` / `short_reverse` | `worse / clean`：分别是可归因伪彩增强、合格窗口的 Y 波动上升；`clean` 不抵消目标恶化。 |
| `short` | `improved / clean`：`y_scoring_frames` 为 8，备注 `short_window:two_folds:min_blocks=8`。此例有足够支持，不是八对就能过关。 |
| `short_weak` | `unverified / cost`：同样是 8 对，`y_window_temporal_rms` 下降，但 `luma_temporal_noise` 无效，原因 `short_sequence:insufficient_separated_spatial_support:y_flat`；独立测得的弱纹理损失仍有效。 |
| `static_missing` / `static_no` | `unverified / unmeasured`：静态未获肯定，未给有效评分，原因 `static_scene_not_confirmed:missing_affirmative_declaration`。摘要和 HTML 提示 `static scene not confirmed`，不是运动结论。 |

三个短窗都预热 0、1，计分 2 至 9；`--crop-frame 7` 只展示绝对索引 9 的
一对图，不能代表整个序列。即使长窗口给出改善，结论也仅限所选区域的
输出波动和已测代价。固定图案
噪声（FPN）可能与纹理变化相互抵消；仅凭 NV12 不能证明真实纹理保留、
物理噪声来源、独立采样或处理历史。**这不是实机验收。**
