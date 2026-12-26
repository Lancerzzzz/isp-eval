# false_color 来源证据门控复验记录（有限修复）

本文是 `false_color` 评估器“A 侧假彩色度来源证据门控”的公开复验摘要，供审查该有限修复
相对 v0.6.0 基线的行为变化与局限。这里的数值来自既有冻结输入和既有验证工具的复用回归，
**不是新的盲测**；未修改算法公式、指标定义、单位、顺序、既有经验阈值或旧测试期望。

> 边界：所有派生 A/B 帧与清单均标为 `synthetic_selfcheck`；真实素材只是公开静态图片的离线
> 解码派生，不是 RAW/ISP 同源 OFF/ON 输出，不是经光谱/照度标定的物理真值，也不代表真机
> 或硬件验收。结论只声明 NV12 输出域的假色症状变化。

---

## 1. 问题、被否决方案与最终方案

### 1.1 原版错误

v0.6.0 的 `false_color` 在 A 侧假彩色度（`primary_false_color`）达到 `1.0 C code` 有效证据后，
只按边缘掩码内的色度偏离 RMS 判定目标改善/变差；低饱和的真实残差色、平滑/随机彩色纹理、
随机色噪被局部去色或全局去色时，会输出 `improved/clean` 或 `improved_with_cost`，把“抹掉
真实弱色/噪声”误当作假彩抑制。开发样本（真实砖墙近中性边缘）与受控反例可复现该误放行。

### 1.2 第一方案（被否决）

第一方案在 A 侧来源证据三条均不成立时，于计算指标与 guard 副作用之前提前返回
`scene_not_triggered:ambiguous_primary_chroma`，并把 9 项指标全部置无效、副作用记为
`unmeasured`。这虽然拦下了改善声明，但**丢失了已有测量与已知副作用**：

- 已测 guard 彩色细节/饱和度损失（约 49%–50%）不再报出，真实全局去色损害不可见；
- A=A（identity）与已测恶化从 `no_significant_change`/`worse` 退化为全部无效；
- 跨 56 例补验有 25 例全部指标无效，其中 3 个真实 primary 的全局去色 guard 损失丢失；
  39 例开发样本中额外把 A=A 变为无效。

### 1.3 最终方案

最终方案只改变“来源不明”时的判定流程：A 侧来源证据三条均不成立时，**不再提前返回**，而是
完整执行原有的目标判定与全部 guard/副作用检查，保留 9 项指标的 `valid`/数值/原因和已测
`side_effect`（`clean`/`cost`/`unmeasured` 及损失明细）。仅当原目标判定会声称 `IMPROVED`
且来源不明时，将目标结论置为 `inconclusive`、原因 `scene_not_triggered:ambiguous_primary_chroma`，
由公共 `finalize` 生成 `unverified`；原判定为无变化、恶化或触发 `anti_misjudgment:luma_level_shift`
时保持原结论。来源证据三条（边缘局部异常、相邻色度格交替、单相位主导）任一成立时，流程与
旧版完全一致。详见 [`../false_color.md`](../false_color.md) §3.3、§4.2.1。

一句话概括：**不明色度来源只阻止“改善”归因，不删除已有测量和副作用证据，也不声称完全
消除了误判。**

---

## 2. 公开复现入口（仅仓库内可运行部分）

仓库内可直接复验的是构建、CTest 与内置合成样本；外部真实素材不在仓库中附带或再分发，
其冻结结果只能按 §4 的方法在重新取得素材后复核，**不能仅凭本仓库直接复跑整组外部数据**。

```powershell
# 干净构建 + 全量 CTest（应 273/273 通过，0 failed，0 skipped）
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -BuildDir build/dev -Clean

# 仅 false_color 测试（Ctest 名 false_color.analysis）
ctest --test-dir build/dev -R false_color --output-on-failure

# 直接运行测试（预期输出 false_color: 874 checks passed）
.\build\dev\tests\false_color\isp_eval_test_false_color.exe

# 内置合成样本最小示例（全部在已被 .gitignore 忽略的 build/ 下）
.\build\dev\tools\synth_optics\isp_eval_synth_optics.exe --out build\generated_optics
New-Item -ItemType Directory -Force build\generated_reports | Out-Null
foreach ($c in 'synthetic_false_color','synthetic_false_color_sidefx','synthetic_false_color_nochange') {
  .\build\dev\src\cli\isp_eval.exe run --manifest "build\generated_optics\$c\manifest.ini" --out "build\generated_reports\$c"
  .\build\dev\src\cli\isp_eval.exe report --input "build\generated_reports\$c" --out "build\generated_reports\$c.html"
}
```

三个内置合成样本的预期报告字段（实测）：

| case | `verdict` | `side_effect` | 关键值 |
|---|---|---|---|
| `synthetic_false_color` | `improved` | `clean` | `primary_false_color 22.6274→0`，`primary_luma_edge_strength 106.331→106.331`，`primary_edge_sample_fraction 1→1` |
| `synthetic_false_color_sidefx` | `improved_with_cost` | `cost` | 目标同上；note `side_effect_cost: guard_color_detail_loss=100.0%(A=38.48 B=0.00); guard_chroma_saturation_loss=100.0%(A=35.8 B=0.0);` |
| `synthetic_false_color_nochange` | `no_significant_change` | `clean` | 所有指标 `delta=0` |

测试入口：`tests/false_color/test_false_color.c` 为纯 C11、仅使用内存 NV12/RGB24 源、不写文件、
不依赖外部数据；新增的来源证据/受控反例与同文件交叉矩阵都并入既有 CTest
`false_color.analysis`，未新增 CMake 目标、外部依赖或临时夹具。交叉矩阵覆盖 3 类来源
× 7 类变更（21 例）加 2 个缺 guard 局部去色例，共 181 项断言；旧断言全部保留未删。

---

## 3. 实验方法与数据分母（既有冻结输入，复用回归）

外部实拍验证由两组冻结输入组成；另有一组开发样本单独统计，不与留出/补验混合：

1. **第一组留出/受控探针（27 例）**：两张公开实拍图按内容规则扫描中性边缘窗，均无合格
   primary（真实场景适用 0/2，记未触发/不适用），另运行 27 个纯 C11 受控探针（内存 64×64
   NV12）。探针按 A=A、低彩局部去色、注入边缘/交替/单相位假彩、全局去色、同构彩纹反例、
   色噪分组。
2. **第二组实拍补验（56 例）**：4 个来自 2 张合格实拍图的冻结 primary ROI（`tyrian_purple`
   p0/p1、`coffee_and_cookies` p0/p1），每个运行 14 个固定变换，共 56 个执行 case（另 1 行
   不适用）。尝试分母为 4 个下载文件：1 个按品牌/合成规则排除未解码，1 个无合格 primary
   不适用，2 个合格。
3. **开发样本（39 例）**：既有冻结的开发对照用例（sharpness 29 + false_color 10；不随本仓库
   附带），只用于复核旧行为差异范围，不计入留出/实拍适用场景数。

冻结方法（运行前固定，未按结果调 ROI/阈值）：

- 原始公开图片用既有 `ffmpeg` 离线解码为 `rgb24`/`gray8` raw，不缩放、不加滤镜、不做
  ICC/gAMA 色彩管理；按 BT.709 limited 公式转为 8-bit NV12，4:2:0 色度取每个 2×2 块量化后
  half-up 均值；奇数尺寸按左对齐丢弃最右列/下行。
- **中性边缘 primary**：64×48 偶对齐窗、步长 8；A 侧 2×2 亮度块外扩 1 像素窗口内最大相邻
  梯度 `>=24 Y code` 记原始边缘格，向相邻色度格膨胀 1 格；要求 `raw_edge_cells>=12`、
  `mask_cells>=4`、边缘掩码彩度中位数 `<=4 C code`、近中性比例 `>=0.5`；按
  `(neutral_fraction 降序, median_chroma 升序, y 升序, x 升序)` 选至多 2 个互不重叠 primary。
- **彩色保护 guard**：48×48 偶对齐窗、步长 8，亮度均值 `60..215`、平均彩度 `>=8.0`、
  色度邻接细节 RMS `>=1.5`；按内容统计排序，选至多 1 个与 primary 不重叠的 guard。
- 同一批 raw 输入、同一组冻结 ROI 与变换分别在旧版和最终方案上运行；A/B 帧 FNV-1a 哈希
  一致、`content_diagnostics.txt` 一致，用于确认“同数据对照”。所有派生帧与清单均为
  `synthetic_selfcheck`。

### 3.1 公开来源、许可与署名

外部素材原始文件不随仓库提交或再分发，仅记录来源、许可与必要署名；复跑需自行从公开来源
取得并遵守各自许可：

| 文件 | 来源 | 许可与署名 |
|---|---|---|
| `text.png` | scikit-image v0.26.0 示例（源自 Wikimedia/Wikipedia `File:Corner.png`） | Public domain；Retardo（Wikipedia），scikit-image v0.26.0 |
| `coffee.png` | scikit-image v0.26.0 示例 | CC0；Rachel Michetti / Pikolo Espresso Bar，scikit-image v0.26.0 |
| `brick_wall_001_diffuse_1k.png` | Poly Haven `brick_wall_001` | CC0 1.0 Universal；Rob Tuytel / Dimitrios Savva，Poly Haven |
| `chelsea.png` | scikit-image v0.26.0 示例 | CC0；Stefan van der Walt，scikit-image v0.26.0 |
| `cobblestone_floor_02_diff_1k.png` | Poly Haven `cobblestone_floor_02` | CC0 1.0 Universal；Rob Tuytel / Poly Haven |
| `Tyrian purple on grayscale.jpg` | Wikimedia Commons | Public domain；Brochis（English Wikipedia） |
| `Coffee and cookies (Unsplash).jpg` | Wikimedia Commons（原 Unsplash） | CC0 1.0 Universal；PICSELI picseli |
| `Gray card in use, 160906, ako.jpg` | Wikimedia Commons | CC BY 4.0；Ansgar Koreng（尝试分母，未用于有效评估） |
| `Manweissabgleich.jpg` | Wikimedia Commons | Public domain；Christian H.（按品牌/合成规则排除、未解码） |

开发样本 `text.png`/`coffee.png`/`brick_wall_001_diffuse_1k.png` 与补验素材为公开静态图片，
分别属于文档、自然物品与材质照片，均不是光谱标定的物理中性真值；`chelsea.png` 与
`cobblestone_floor_02_diff_1k.png` 未产生合格中性边缘 primary。补验中 `tyrian_purple` 为
名义中性灰卡/控制条（Class T），`coffee_and_cookies` 为自然近中性（Class P），均非物理 GT。

---

## 4. 旧版、被否决第一方案与最终方案同数据对照

下表为既有冻结数据复用回归实测；“旧版”指 v0.6.0 基线行为。

### 4.1 27 例留出/受控探针

| 判定/副作用 | 旧版 | 第一方案（否决） | 最终方案 |
|---|---:|---:|---:|
| `improved/clean` | 22 | 14 | 14 |
| `improved_with_cost/cost` | 2 | 1 | 1 |
| `no_significant_change/clean` | 2 | 0 | **2** |
| `unverified/ambiguous_primary_chroma` | 0 | 11（全 `unmeasured`） | **9（8 `clean` + 1 `cost`）** |
| `unverified/no_false_color_evidence` | 1 | 1 | 1 |
| `not_applicable` | 2 | 2 | 2 |

- 旧版被接受的真阳性与残留（11 个明确注入边缘/交替/单相位假彩 + 1 个有效证据全局去色
  + 3 个同构彩纹残留反例）在最终方案中全部保留，27 个执行样本的 243 行指标与旧版逐字段
  一致（`diff=0`）。
- 旧版 9 个误放行（8 个 `improved/clean`：低彩局部去色 3、平滑/块低彩彩纹 2、色噪 3；
  1 个低彩全局去色 `improved_with_cost/cost`）转为 `unverified`；最终方案保留其已测 guard
  副作用（8 `clean`、1 `cost`）与指标数值，不把已知损害写成 `unmeasured`。
- 第一方案丢失的 2 个低彩 A=A `clean/no_change` 在最终方案中恢复；明确假彩真阳性 11/11 与
  有效 cost 分支均不变。

### 4.2 56 例实拍补验

| 判定/副作用 | 旧版 | 第一方案（否决） | 最终方案 |
|---|---:|---:|---:|
| `improved/clean` | 43 | 25 | 25 |
| `improved_with_cost/cost` | 8 | 5 | 5 |
| `no_significant_change/clean` | 5 | 1 | 5 |
| `unverified/ambiguous_primary_chroma` | 0 | 25（全 `unmeasured`） | **21（18 `clean` + 3 `cost`）** |
| `not_applicable` | 1 | 1 | 1 |

- 最终方案仍接受 30/56（25 `improved/clean` + 5 `improved_with_cost/cost`）：明确注入的
  12/12 局部/交替/单相位假彩、4/4 `inject_alt_global_desat`、真实 p0 全局去色与 12/12 同构
  彩纹残留反例；`improved/clean` 中的第 25 例是真实 `tyrian_purple` p0 局部去色残留（旧/新
  均放行，非本修复引入）。56 个执行样本的 504 行指标值与有效性均与旧版逐字段一致（`diff=0`）。
- 第一方案丢失的 3 个真实 primary 全局去色 guard 损失（`tyrian_purple` p1、
  `coffee_and_cookies` p0/p1，约 49.3%–50.3%）在最终方案恢复为 `unverified` + `cost` 及完整
  损失串；4/4 A=A 身份判定为 `no_significant_change/clean`（其中 3 个从第一方案恢复）。
- 56 例中 21 例判定变化（全部由旧版 `improved*` 变为 `unverified`，0 反向）：18 个
  `improved/clean`（真实低彩局部去色 3、低彩 cast/色噪 15）与 3 个低彩全局去色
  `improved_with_cost/cost`；另 1 个冷 cast 旧版即 `no_significant_change/clean` 保持不变。
  其中真实 `tyrian_purple` p0 局部去色与 12 个同构彩纹反例仍残留 `improved/clean`（见 §5）。

### 4.3 39 例开发样本与边界输入

- 相对旧版仅 2/39 变化：`fc_brick_real_local_desat`（旧 `improved/clean` → 最终
  `unverified/ambiguous_primary_chroma`，保留 `clean` 与 9 项有效指标，目标 2.5447→0 仅抑制
  归因）与 `fc_brick_real_global_desat`（旧 `improved_with_cost/cost` → 最终 `unverified`/cost，
  保留 48.1%/49.7% guard 损失明细与有效指标）；`fc_brick_real_identity` 从第一方案恢复为
  与旧版一致的 `no_significant_change/clean`。其余 37/39（含全部 29 个 sharpness、4 个 text
  false_color、3 个 brick 合成假彩）逐字段不变，264 行指标与旧版一致。
- 边界输入实测：A=A 歧义、目标恶化、缺 guard 均保留旧版可用信息（恶化与 A=A 逐字段恢复；
  缺 guard 时最终原因显示 `ambiguous_primary_chroma`，但 `side_effect=unmeasured`、
  `missing_roi:guard` 与有效目标值保留）。
- 离线 HTML 报告实测：`unverified` + `clean` 不被写成 improved/通过；`unverified` + `cost`
  同时显示未验证原因、有代价副作用与 guard 损失明细；3 个此前丢失的真实全局去色损害在
  `summary.txt`、`metrics.csv` 与 HTML 中均完整恢复。

---

## 5. 原预注册标准裁决与残留局限

### 5.1 原预注册完整目标仍未达成

按原留出/补验预注册的完整验收标准，最终方案**仍未满足全部条目**，不能表述为“问题已全部
修复”或“原验证通过”：

- 真实中性物理 GT 仍缺失（第一组真实场景适用 0/2；第二组仅名义/自然近中性 2 个场景，
  无光谱标定中性标板；所有变换为受控 `synthetic_selfcheck`）。
- 同构“真实彩纹”残留误放行未消除。
- 结果为既有冻结输入的复用回归，不是全新盲测；未调参、未改算法或阈值。

### 5.2 相对旧版的有限修复收益（成立）

在既有冻结数据上，最终方案相对旧版：无新增“旧版未放行 → 新版放行”（0/27、0/56、0/39）；
原有有效真阳性、有效 cost 与已测 guard 损害逐字段保留；恢复第一方案丢失的测量、A=A/恶化
诊断与 3 个真实全局损害；不在歧义时伪造 `clean`；报告不把 `unverified` 当改善。这构成可
审查的有限修复增量。

### 5.3 残留局限（必须随修复一并保留）

1. **同构真实彩纹/边缘内容残留**：受控同构彩纹反例（沿色度格交替的彩色棋盘、仅边缘掩码格
   彩色、单相位）在第一组留出 3/3、补验 12/12 仍为 `improved/clean`；真实内容 `tyrian_purple`
   p0 的局部去色旧/新均为 `improved/clean`。单帧 8-bit NV12 输出中，这类真实结构与对应假彩
   不可区分，故门控无法排除。
2. **真实中性物理 GT 与真机未覆盖**：无 RAW/ISP 同源 OFF/ON、无传感器噪声/PSF/色差/白平衡
   真值；`tyrian_purple` 为名义控制条，`coffee_and_cookies` 为自然近中性，均不能当物理真值。
3. **低彩歧义场景不再声称目标改善**：本修复保留已测指标与 cost，但低彩歧义内容的真实局部
   改善也不会被报为目标改善；需独立真实中性标定数据才能区分“真实低彩伪彩改善”与“已知
   真色被去色”。
4. **原因文案变化**：缺 guard 且来源不明时 `verdict_reason` 显示门控原因而非旧
   `side_effect_not_measured`，但 `side_effect=unmeasured` 与 `missing_roi:guard` 保留。
5. **报告呈现**：v0.6 报告在 `unverified` 下仍按通用卡片展示目标数值，需以 `verdict` 为准；
   本轮未改报告实现。
6. **未重复验证范围**：本轮只复核 `false_color` 既有冻结数据与 CTest；未重新下载/评估
   其他模块或全部外部数据，也不声称原预注册目标已满足。

Author: @Lancerzzzz
