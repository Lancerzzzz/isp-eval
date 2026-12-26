# 降噪评估器验证记录与为何 v0.7.0 未改动 `luma_nr` / `chroma_nr`

本文记录 `luma_nr` / `chroma_nr` 在外部噪声样本上的验证结论，以及为什么 **v0.7.0 不包含任何
降噪算法改动**。v0.7.0 的公开范围仅限已复验的 `false_color` 来源证据门控有限修复
（见 [`false-color.md`](false-color.md)）；`luma_nr` 与 `chroma_nr` 的评估器实现、门限与旧测试
保持 v0.6.0 原样。本文提到的“降噪 v0.7 实验候选”只是验证阶段的实验代称，**不是本版本
正式行为，也未合入**。

> 边界：以下结果来自公开静态 JPEG 的离线解码与受控 `synthetic_selfcheck` 派生，不是同源
> RAW/ISP OFF/ON 开关对，不是物理噪声真值，也不代表真机、硬件或真实降噪器效果。仓库不
> 附带任何原始或派生媒体。

---

## 1. 验证数据与统一口径

- **开发集（208 行）**：两个场景各两档 ISO，共 4 张 NIND 图片；每张对 `luma_nr`、`chroma_nr`
  两个模块运行固定 208 行案例×模块组合（含 A=A、亮度/色度加噪 ramp、反向去噪、压暗、真实
  色块去色、3×3/5×5 模糊、局部纹理丢失、脉冲、反误判交叉等，以及跨平面隔离检查）。
- **留出集（180 行）**：单一独立场景 `MuseeL-Bobo-C500D`（ISO100 / ISO3200）解码为两个基底，
  各 45 个案例 × 2 个模块 = 180 行；规则、ROI 与预期在读取留出图像素前冻结，未用于调参。
- **共同口径**：低 ISO 仅作内容参考，不是无噪 GT；两档 ISO 是同一场景的两次独立拍摄，**不是
  同一 RAW 的 ISP 开关对**；高/低 ISO 绝不互相作为 A/B 臂。所有“改进”与“代价”只在受控合成
  变换（全帧叠加独立均匀噪声、去色、盒式模糊、局部擦除、脉冲等）上统计。无证据/未验证
  （`unverified` / `unmeasured`）单列，不算通过。
- **关键分母**：开发集 208 行中“预期无代价”180 行、“预期有代价”28 行；留出集 180 行中
  “预期有代价”38 行、其余无真实缺陷或 A=A。开发集与留出集分开统计，不能用开发集单一数字
  代替留出结果。

### 1.1 公开来源、许可与署名

素材来自 **Natural Image Noise Dataset (NIND)**（Wikimedia Commons；Benoit Brummer /
Trougnouf，UCLouvain），原图与逐文件许可记录见
[`../../datasets/catalog/noise.csv`](../../datasets/catalog/noise.csv) 与
[`../datasets/noise.md`](../datasets/noise.md)。原文件不随仓库分发；使用与再分发时须遵守
逐文件许可：

| 场景 / 文件 | 许可 | 署名（来源页） |
|---|---|---|
| Pen-pile ISO100、ISO3200 | CC0 1.0（<https://creativecommons.org/publicdomain/zero/1.0/>） | MB-one (Matti Blume), Natural Image Noise Dataset, CC0 1.0, via Wikimedia Commons（[ISO100](https://commons.wikimedia.org/wiki/File:NIND_Pen-pile_ISO100.jpg)、[ISO3200](https://commons.wikimedia.org/wiki/File:NIND_Pen-pile_ISO3200.jpg)）；建议保留礼貌署名 |
| droid ISO200、ISO6400 | CC BY 4.0（<https://creativecommons.org/licenses/by/4.0/>） | Trougnouf (Benoit Brummer), Natural Image Noise Dataset, CC BY 4.0, via Wikimedia Commons（[ISO200](https://commons.wikimedia.org/wiki/File:NIND_droid_ISO200.jpg)、[ISO6400](https://commons.wikimedia.org/wiki/File:NIND_droid_ISO6400.jpg)） |
| MuseeL-Bobo-C500D ISO100、ISO3200 | CC BY 4.0（<https://creativecommons.org/licenses/by/4.0/>） | Trougnouf (Benoit Brummer), Natural Image Noise Dataset, CC BY 4.0, via Wikimedia Commons（[ISO100](https://commons.wikimedia.org/wiki/File:NIND_MuseeL-Bobo-C500D_ISO100.jpg)、[ISO3200](https://commons.wikimedia.org/wiki/File:NIND_MuseeL-Bobo-C500D_ISO3200.jpg)） |

改动指示：验证过程仅对公开 JPEG 做本机离线解码、固定转换为 8-bit NV12，并在内存与忽略目录
中生成受控 `synthetic_selfcheck` 派生；未修改原图。低 ISO 图仍有噪声与 JPEG 压缩影响，不是
无噪声真值；不同场景的 JPEG 量化强度不同，跨场景不可直接外推。

---

## 2. 仅色度降级试验（被记录，但未纳入 v0.7.0）

**问题**：`chroma_nr` 的确定性饱和度按 ≤4×4 分块并用噪底门控。仅向 B 叠加零均值独立色噪时，
B 的饱和度估计会被噪底压到 0（`sat_B < floor_B`），但真实色度并未下降，原逻辑会误报
`primary/guard_chroma_saturation_loss` 的 `side_effect=cost`。

**实验改动**：当 A 侧有饱和度证据、但 B 侧饱和度估计低于自身噪底时，不再把该情形计为饱和度
损失代价，而是降级为 `unmeasured`（原因 `*_chroma_saturation_unmeasured:noise_floor`）；既有
门限、指标定义、正常分支判定与报告字段语义不变。

**实测（208 开发集 / 180 留出集）**：

| 指标 | 开发集 208 行 | 留出集 180 行 |
|---|---|---|
| 假代价（无真实缺陷却 `cost`） | 7 → 3（3.889% → 1.667%） | 9 → 8（5.0% → 4.444%） |
| `unmeasured` | 27 → 31（12.981% → 14.904%） | 13 → 14（7.222% → 7.778%） |
| clean 假改善 | 0 → 0 | 2 → 2 |
| 真实 missed cost | 4/28 → 4/28（14.286%） | 6 → 6 |
| 反误判触发 | 4 → 4 | 10 → 10 |

- 开发集实际变化的 4 行全部是 Pen-pile 的噪声假代价 → `unmeasured`，verdict 仍为 `worse`；
  含真实去色行与干净 B 的去色仍照常触发代价/反误判。
- 留出集仅 1 行真实变化：低 ISO 的 `noise_chroma_amp24` 由 `worse/cost` 变为
  `worse/unmeasured`；高 ISO 同案例仍为假代价（B 的饱和度略高于噪底，未进入降级分支）。
- 隔离复核：只叠加该色度净改动时，`luma_nr` 输出在固定集合上逐字段不变；色度改动没有把
  任何真实去色或噪声场景变成 clean `improved`。`summary.txt` 与离线 HTML 能显示
  `unverified`/`unmeasured` 与已测 guard cost 并存的文本；但 `metrics.csv` 按既有契约只有
  指标列，不含 `side_effect`/note 字段，单看 CSV 无法区分 cost 与 unmeasured。

**放弃/未合入理由与注意事项**：

1. 它不是完整修复：高 ISO 强色噪假代价仍残留；真实低饱和 `<4.0` 的去色仍不被检出是既有边界。
2. **已有真实代价会退化**：真实去色叠加 B 高噪声时，会从有代价退为 `unmeasured`（虽不是 clean
   通过，但实质损害信息减少）；若要求“可识别的真实去色必须继续报 cost”，这是明确代价。
3. 固定留出仅有单一场景、两组 64×64 ROI；合成反例中真实去色+噪声也变 `unmeasured`，
   missed 由 3 增至 4。
4. 本轮 v0.7.0 范围固定为 `false_color` 有限修复，故该色度降级试验只保留验证记录，**未**写入
   产品代码、阈值或测试，也不声称降噪评估已改进。

---

## 3. 亮度试验（明确不采用）

**实验改动**：尝试把 `luma_nr` 的 guard 细节梯度改为“3×3 中值后取最大 1% 邻接梯度均值”，并
增加中值图 RMS 证据支持，意图消除反向去噪/脉冲造成的假纹理损失代价。

**实测问题**：

- 开发集 208 行假代价从 7 降到 4；但留出集出现**阻断性回归**：低/高 ISO 的
  `local_erase_luma_guard` 由原本 `cost` 变为 clean `no_significant_change`，即真实局部纹理
  被抹除却未报代价（2 行）。留出集亮度假代价 7 → 1，但真实漏报数量仍为 4，构成变化是
  “以局部/强边纹理丢失漏报换取模糊修复”，不能算无回归。
- 合成反例中 5/5 局部/小 ROI 纹理丢失反例漏报（强边 + 弱纹理、7×7 小 ROI、抹除 50%/75%、
  脉冲复合），`synthetic_luma` 代价命中由 4/5 降到 0/5；根因是最大 1% 只由最强边主导，
  剩余弱边或单条强边可掩盖大面积丢失，且小 ROI 会退化为单边最大值。
- 性能退化明显：2304×3014 帧、1024×1024 guard 或整帧 guard 时 CPU 耗时约为旧版 34 倍；
  常规 64×64 ROI 单次仍 <1 ms，但大 ROI 不可接受。

**结论**：亮度试验存在真实局部纹理丢失漏报与性能回归，**不采用、不合入**；包含该改动的
整体组合候选也因此不可整体采用。

---

## 4. 二次色度证据试验（探索后不采用）

**假设与做法**：在色度饱和度低于噪底的既有低证据分支，改用 ROI 带符号均值向量
`|μ_A|-|μ_B|` 加独立噪声置信界，判断“真实确定性色度损失”而非仅看 B 的逐块估计。

**结果与放弃理由**：

- 方向正确：合成强色噪无可信色度损失时不会误报；真实去色叠加高噪声时部分正例可检出；
  固定 208 行夹具上因真实去色行 B 无噪声、不进入该分支，与实验前逐行零差异，收益只来自
  合成场景。
- 无法可靠区分的边界：空间相反/互补色会相互抵消；单个平坦 ROI 内低频/空间相关色噪或真实
  非零均值色偏与真实确定性色度不可区分；小 ROI 噪声置信界过宽；接近真实缺陷的合成反例
  （如近同色偏幅度差）按均值定义无法分辨。
- 由于无法在不改阈值/指标的前提下可靠区分，试验按要求保留验证记录，**不修改产品、测试或
  阈值，不合入**。

---

## 5. 用户需要注意的事项

1. `luma_nr` 与 `chroma_nr` 在 v0.7.0 中**保持 v0.6.0 行为与门限**，因此上述已知问题
   （开发集/留出集色度强噪声假代价、亮度反向去噪假代价、高 ISO 小 ROI 证据不足等）仍存在；
   本版本没有修复它们，也没有宣称修复。
2. 不要把实验记录中的“降噪 v0.7 候选”当作 v0.7.0 功能；该实验代码不在本仓库、不在本版本。
3. 外部 NIND 素材不随仓库附带，复跑噪声验证需自行取得并遵守 CC0/CC BY 4.0 条件；本文中的
   数字是既有冻结验证的复用汇总，不是可在仓库内直接重跑整组外部数据的承诺。
4. 所有结论只涉及输出域评估器在受控派生上的行为，不构成真机、硬件、RAW 内部或真实降噪器
   效果验收。
