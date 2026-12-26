# 外部数据调研：逆光、HDR、去雾与明暗场景

本文档只做**外部数据来源、许可与适用性核查**，并记录一批保存在已忽略目录 `build/external/hdr/` 下的小体量实际图像样本。
本文档不修改任何程序、指标、评估器或构建配置，不提交任何媒体文件；工具仍只评价外部结果（本仓库的 `hdrwdr`、`dehaze` 等模块不接受 RAW/EXR 辐射图作为直接输入，见 §6）。

> 统一归档：跨域入口见 [README.md](README.md)，逐文件汇总见 [`../../datasets/catalog/samples.csv`](../../datasets/catalog/samples.csv)；独立核验副本见已忽略的 `build/external/verified/hdr/`。

- 核查日期：2026-12-26（UTC / 本地）。
- 范围：真实雾/无雾、真实夜景/低光、逆光/HDR 辐射图、曝光组或 HDR 开发样本。
- 合规边界：未获取任何受限文件，未运行下载的脚本/程序，未安装软件，未绕过认证；实际媒体下载总量 **18,206,920 字节（17.36 MiB）**。
- 许可原则：**代码/仓库/论文许可不等于数据许可**；研究限定、需注册/申请或条款未知的数据全部单列，不与可商用开放数据混用。

---

## 1. 结论摘要

| 结论 | 数据集 |
|---|---|
| 明确开放、可商用/改编/再分发，且已取得实际图像 | **Poly Haven HDRIs**（CC0 1.0；本次小批 3 个独立场景，3 个 `.hdr` 文件） |
| 明确开放、可商用/改编/再分发，仅核查未下载 | **aaron-rust/hdr-sample-images**（CC0 1.0）、**raw.pixls.us**（逐文件 CC0）、**Google HDR+ Burst Photography Dataset**（CC BY-SA 4.0，但含人物/隐私注意） |
| 真实雾/无雾配对、作者页面有许可声明但无正式许可文本 | **O-HAZE / I-HAZE / DENSE-HAZE / NH-HAZE**（NTIRE / ETH CVL；雾机产生的真实雾，非自然大气雾） |
| 真实夜间去雾配对、仅研究与教育、不可再分发 | **NT-HAZE**（NTIRE 2026，40 对室内夜景真实雾/无雾） |
| 真实低光/夜景、研究限定或需注册/条款待核实 | **NTIRE 2025 Low Light Image Enhancement**、**NTIRE 2025 Night Photography Rendering**、**NTIRE 2026 Twilight Cowboy**、**NightOwls**、**NightCity** |
| 合成 RAW HDR 曝光组、仅研究与教育 | **NTIRE 2025/2026 Efficient Burst HDR and Restoration**（9 帧 RAW、3 档曝光；合成数据） |
| 非商用研究、禁止商业出版、需署名 | **The HDR Photographic Survey (Mark Fairchild)**（EXR 真实辐射图 + 1 EV 曝光组 NEF） |
| 数据许可未知/未声明 | **RESIDE**（仓库 MIT 只覆盖链接仓库；数据本身未声明） |

**最重要的三个提醒：**

1. **合成弱化/合成雾不代表真雾**：RESIDE 的 ITS/OTS/SOTS 与 NTIRE Burst HDR 的退化都是合成；真实雾机数据（O/NH/DENSE/I-HAZE、NT-HAZE）比深度合成雾更接近真实散射，但仍不是自然大气雾，且光照/雾分布由雾机控制。
2. **显示参考 HDR ≠ 场景线性 HDR 辐射图**：aaron-rust 的 HDR PNG/AVIF 是 Lightroom 开发的 1000 nit 显示参考；Night Photography Rendering 的 Sony JPEG、NightCity/NightOwls 都是 8-bit 显示参考或标注数据；不能当辐射度/传感器线性真值。
3. **禁止把代码/论文许可当数据许可**：例如 NT-HAZE 与 RESIDE 的 GitHub 仓库是 MIT，NTIRE Burst HDR 的 2025 论文是 arXiv CC BY-NC-SA 4.0，Poly Haven 的 API 服务是独立 ToS/AGPL——这些都不是对应图像数据的许可。下面逐项单列。

---

## 2. 候选数据集总表

| ID | 数据集 | 类别 | 作者/机构 | 数据许可状态 | 可商用 / 可改编 / 可再分发 | 实际取得 |
|---|---|---|---|---|---|---|
| PH | Poly Haven HDRIs | 逆光/晴空/夜空 HDR 辐射图 | Poly Haven 及逐资产作者 | **CC0 1.0（开放）** | 是 / 是 / 是（资产本身；实时 API 另有 ToS） | **是，3 个 2k `.hdr`** |
| AR | aaron-rust/hdr-sample-images | 真实 RAW + HDR/SDR 开发样本 | Aaron Rust（aaron-rust） | **CC0 1.0（开放）** | 是 / 是 / 是 | 否（约 10 GiB Git LFS） |
| GH | Google HDR+ Burst Photography Dataset | 真实 RAW 连拍（HDR+） | Google Research（Hasinoff 等） | **CC BY-SA 4.0（开放，署名+相同方式共享）** | 是（带条件）/ 是（带条件）/ 是（带条件） | 否（含人物/隐私注意） |
| RX | raw.pixls.us | 真实相机 RAW 样本 | PIXLS.US 社区上传者 | **CC0（逐文件声明，开放）** | 是 / 是 / 是（仅 CC0 文件） | 否 |
| OH | O-HAZE | 真实雾机户外雾/无雾配对 | Ancuti, Ancuti, Timofte, De Vleeschouwer | 页面无明确许可声明 | 未明确 / 未明确 / 未明确 | 否（547 MB） |
| IH | I-HAZE | 真实雾机室内雾/无雾配对 | Ancuti, Ancuti, Timofte, De Vleeschouwer | 页面无明确许可声明 | 未明确 / 未明确 / 未明确 | 否（312 MB） |
| DH | DENSE-HAZE | 真实雾机户外浓雾配对 | Ancuti, Ancuti, Sbert, Timofte | 页面声明允许使用/发表并引用，无正式许可文本 | 未明确 / 未明确 / 未明确 | 否（245 MB） |
| NH | NH-HAZE | 真实雾机户外非均匀雾配对 | Ancuti, Ancuti, Timofte | 页面声明允许使用/发表并引用，无正式许可文本 | 未明确 / 未明确 / 未明确 | 否（330 MB） |
| NTH | NT-HAZE（NTIRE 2026） | 真实雾机室内夜景雾/无雾配对 | Ancuti 等 / NTIRE-HAZE | **仅研究/教育，挑战条款**（仓库 MIT 只覆盖仓库） | 否 / 否 / 否（不得再分发） | 否 |
| L25 | NTIRE 2025 Low Light Image Enhancement | 低光/夜景/逆光配对 | Xiaoning Liu, Zongwei Wu 等 | 受限/需经挑战获取，条款原文未核实 | 未核实 / 未核实 / 未核实 | 否 |
| N25 | NTIRE 2025 Night Photography Rendering | 真实夜拍配对（raw→Sony JPEG） | Egor Ershov 等（AIRI/IITP/Würzburg） | 受限/需注册，条款原文未核实 | 未核实 / 未核实 / 未核实 | 否 |
| BH | NTIRE 2025/2026 Efficient Burst HDR and Restoration | 合成 RAW 多曝光 HDR 融合 | Sangmin Lee, Eunpil Park 等（Samsung 等） | **仅研究/教育，挑战条款**（论文 CC BY-NC-SA 不是数据许可） | 否 / 否 / 否（不得再分发） | 否 |
| TC | NTIRE 2026 Low-light Enhancement: Twilight Cowboy | 真实低光/夜景 RAW 连拍 | Aleksei Khalin, Egor Ershov 等 | **仅研究/教育，挑战条款** | 否 / 否 / 否（不得再分发） | 否 |
| FH | The HDR Photographic Survey | 真实 HDR EXR + 1 EV 曝光组 NEF | Mark D. Fairchild（RIT） | **非商用研究使用；禁商业出版；需署名** | 否 / 未明确 / 未明确 | 否（单张 EXR 约 40 MB） |
| NO | NightOwls | 真实夜景行人图像/标注 | Lukáš Neumann 等（University of Oxford 等） | **非商用、禁再分发、含隐私声明** | 否 / 仅研究 / 否 | 否（体量 100+ GB） |
| NC | NightCity | 真实夜景驾驶图像/语义标注 | Xin Tan 等（SJTU/CityU/Stanford） | **非商用教学/研究** | 否 / 仅非商用研究 / 未明确 | 否 |
| RS | RESIDE | 合成雾配对 + 真实无配对雾图 | Boyi Li, Wenqi Ren 等 | **数据许可未声明（未知）**；链接仓库 MIT 不等于数据许可 | 未知 / 未知 / 未知 | 否 |

---

## 3. 明确开放许可候选（可商用/改编/再分发）

### 3.1 Poly Haven HDRIs（CC0 1.0）

- **作者/来源**：Poly Haven 及逐资产作者（API 的 `authors` 字段）。官方站点 <https://polyhaven.com/>，HDRI 列表 <https://polyhaven.com/hdris>，API `GET https://api.polyhaven.com/assets?t=hdris`（2026-12-26 返回 1,087 项）。
- **许可 URL**：<https://polyhaven.com/license>（明确所有 HDRIs/textures/models 为 **CC0 1.0**，<https://creativecommons.org/publicdomain/zero/1.0/>，可商用、免署名、可再分发）。实时 API 服务另有条款：<https://github.com/Poly-Haven/Public-API/blob/master/ToS.md> 与 <https://polyhaven.com/our-api>（需唯一 User-Agent；在软件/网站中展示 API 内容时需标注来源；这些是**服务条款**，不改变已下载资产的 CC0 状态）。
- **商用 / 改编 / 再分发**：是 / 是 / 是（资产本身）。
- **位深与格式**：每资产提供 Radiance `.hdr` 与 `.exr` 下载，分辨率档位从 1k 到 8k/16k/24k（取决于资产 `max_resolution`）。`.hdr` 为 **RGBE（32-bit/pixel：3×8-bit mantissa + 8-bit 共享指数）**；本次下载文件头均为 `FORMAT=32-bit_rle_rgbe`。`.exr` 的精确位深（half-float 16-bit 或 float 32-bit）未在 API 元数据中统一注明，**未验证**。
- **曝光/配准/色彩**：360° 等距柱状全景，多曝光拼接、去鬼影/融合后的线性场景参考辐射图（unclipped）；API 元数据含 `evs_cap`（EV 动态范围上限估计）、`whitebalance`（Kelvin，部分资产缺失）、`authors`、`date_taken`、`date_published`、`max_resolution`、`files_hash` 与每文件 `md5`。没有逐像素绝对亮度标定，也不是传感器 RAW。
- **真值边界**：没有雾/无雾配对，没有 ISP A/B 输出，没有传感器噪声/动态范围真值；HDRI 本身是拼接后的辐射度估计（非测量级绝对真值）。本次为控制体量使用 2k 下采样版本，不代表 20K/24K 原图的分辨率/细节/噪声。
- **适用指标与反例**：
  - 适用：逆光/高对比场景的 EV/高光层次/暗部层次评估、色调映射前后的局部对比与 gradation、色彩倾向/白平衡检查、HDR→SDR 转换的剪切检查；可作为**输入素材**生成外部 A/B 输出后交给本仓库 `hdrwdr` 评估。
  - 反例/风险：`evs_cap` 不是传感器动态范围；全景等距柱状投影有接缝/极点畸变，直接做局部 ROI 会受投影影响；全景拼接与去鬼影会引入非真实细节；夜间 HDRI 是长曝光/多帧堆叠降噪结果，不能代表手持夜景噪声；在 HDRI 上合成雾不能替代真实雾数据集；`.exr` 位深/伽马/原色需逐个检查，不能只看扩展名。
- **实际样本**：见 §5（ticknock_02 逆光、kloppenheim_01 清晨薄雾、rogland_clear_night 夜间星空，均为 2k `.hdr`，2,048×1,024）。

### 3.2 aaron-rust/hdr-sample-images（CC0 1.0）

- **作者/来源**：Aaron Rust（GitHub `aaron-rust`），<https://github.com/aaron-rust/hdr-sample-images>。
- **许可 URL**：<https://github.com/aaron-rust/hdr-sample-images/blob/main/LICENSE>（CC0 1.0 Universal 全文）与 README（明确 "All image files in this repository are licensed under ... CC0"）。数据本身明确采用 CC0，不只是代码许可。
- **商用 / 改编 / 再分发**：是 / 是 / 是（CC0，无署名要求）。
- **位深与格式**：Nikon Z8 拍摄的 **14-bit Bayer RAW**（NEF）；主目录 28 张图像，每张含 RAW、RAW 直方图、HDR PNG、SDR PNG、HDR AVIF、SDR AVIF、SDR JPEG 及 Lightroom 开发截图；其它目录含同一内容的多容器对比（HDR/SDR PNG、AVIF、HEIC、JPEG-XL、JPEG、TIFF）、EXIF orientation 测试、以及 16512×11008（181.8 MP）PixelShift RAW/AVIF。HDR 开发目标为不超过 **1000 nits**（HDR1000 显示器），是显示参考 HDR，不是场景线性辐射图；不同容器的位深（如 PNG 16-bit/AVIF 10-bit 等）README 未逐项列全，需逐文件核对。
- **曝光/配准/色彩**：单张 RAW 采用 **ETTR**（尽量向右曝光）优化动态范围；不是多帧曝光包围；拍摄直对太阳时接受并尽量减小高光剪切；Lightroom Classic 将单 RAW 开发成 HDR/SDR，色彩/色调由 Lightroom 决定；无配准问题（单帧）。
- **真值边界**：HDR PNG/AVIF 是 Lightroom 开发的**显示参考**（≤1000 nits），不是绝对场景亮度/辐射度真值；RAW 中已剪切的太阳/高光无法由开发恢复；没有雾/无雾配对；没有传感器噪声真值或 ISP 输出 A/B。
- **适用指标与反例**：
  - 适用：HDR 容器解码/色彩管理/nits 峰值/色调映射/HDR vs SDR 对照/高光层次与色偏测试；可检查各工具是否正确处理 HDR PNG/AVIF/HEIC/JPEG-XL。
  - 反例：把 1000 nit 显示参考当作场景线性 HDR 会误判物理动态范围；单帧 RAW 无法恢复已剪切太阳高光；不同 RAW 转换器/显示映射会改变色调；仓库约 **10 GiB** 且使用 Git LFS，本次调研未下载媒体，且**未逐文件审计是否含人物/隐私内容**。
- **实际取得**：否（仅元数据核查）。

### 3.3 Google HDR+ Burst Photography Dataset（CC BY-SA 4.0）

- **作者/来源**：Samuel W. Hasinoff、Dillon Sharlet、Ryan Geiss、Andrew Adams、Jonathan T. Barron、Florian Kainz、Jiawen Chen、Marc Levoy（Google Research）。官方页 <https://hdrplusdata.org/dataset.html>，发布说明 <https://research.google/blog/introducing-the-hdr-burst-photography-dataset/>。
- **许可 URL**：<https://creativecommons.org/licenses/by-sa/4.0/>（数据集页面明确为 Creative Commons CC-BY-SA；博客亦说明 CC-BY-SA）。属于数据自身的许可，不是代码许可。
- **商用 / 改编 / 再分发**：是（需署名、标明修改、衍生数据采用相同许可 CC BY-SA 4.0）/ 是（带相同条件）/ 是（带相同条件）。官方另写 "our main intention is that the dataset be used for scientific purposes"，并提示拍摄对象包含作者亲友、请妥善使用——这是非约束性伦理提示与隐私风险，不是额外法律许可。
- **位深与格式**：3,640 个 burst、28,461 张图像；推荐子集 153 个 burst、37 GiB；全量 765 GiB。每个 burst 含 2–10 张 **DNG RAW**（约 12–13 MP，Nexus 5/6/5X/6P、Pixel、Pixel XL），侧车文件含 lens shading map（TIFF）、3×3 色彩矩阵、`AsShotNeutral`、`reference_frame.txt`；结果提供中间 `merged.dng`（更高精度 BlackLevel/WhiteLevel）与最终 JPG。RAW 位深由设备 DNG 决定（约 10–12 bit，页面未统一列明，需逐 DNG 核对）。
- **曝光/配准/色彩**：同一 burst 内通常**相同曝光时间与增益**（不是多曝光包围；少数 2015 年前历史 burst 最后一帧为长曝光，官方结果忽略该帧）；手持连拍，存在滚动快门（读出约 1/30 s）与帧间位移，需要对齐；每台设备有独立色彩矩阵、镜头阴影、白平衡。GPS 标签已剥离以保护隐私。
- **真值边界**：`merged.dng` 与最终 JPG 是 Google HDR+ 管线结果，不是绝对辐射度真值；多数 burst 是同曝光连拍，不能恢复已饱和高光；没有雾/无雾配对；没有无噪声物理真值；包含人物（作者亲友）。
- **适用指标与反例**：
  - 适用：多帧对齐/鬼影/降噪/去马赛克/色彩一致性/HDR+ 管线输出对比；可用于 burst 对齐与噪声抑制评估。
  - 反例：把同曝光 burst 当曝光包围/多曝光 HDR 基线会误判；把 `merged.dng`/JPG 当无噪声真值会奖励与 Google 管线相似的偏色/锐化；CC BY-SA 的相同方式共享会影响数据合规；人物/隐私需单独审查；本次调研未下载（体量大且含人物）。
- **实际取得**：否。

### 3.4 raw.pixls.us（逐文件 CC0）

- **作者/来源**：PIXLS.US 社区及众多上传者；<https://raw.pixls.us/>。
- **许可 URL**：上传声明为 CC0（<https://creativecommons.org/share-your-work/public-domain/cc0/>），站点仓库表含逐文件 License 列，另有 `?noncc0` 单独列出非 CC0 样本（<https://raw.pixls.us/?noncc0>）。
- **商用 / 改编 / 再分发**：对标注 CC0 的样本：是 / 是 / 是；必须逐文件核对 License 列并排除非 CC0 文件。
- **位深与格式**：真实相机 RAW（NEF、CR2/CR3、ARW、DNG、RAF、ORF、RW2 等），位深随相机（常见 12/14/16-bit）；以单张曝光为主，没有曝光包围、没有配对雾/夜景或 HDR 辐射图。
- **曝光/配准/色彩**：站点征集要求为低 ISO、风景/纹理丰富的单张正常曝光照片，且明确**不接受人物照片**；无配准、无多曝光、无统一色卡/标定；色彩由相机 RAW 元数据（ColorMatrix/AsShotNeutral）决定。
- **真值边界**：无 GT、无配对、无色度/亮度标定；只能作为 RAW 管线/去马赛克/黑电平/白平衡鲁棒性测试，不能用于 HDR 融合或去雾/夜景质量评估。
- **适用指标与反例**：适用 RAW 解码正确性、去马赛克/denoise/白平衡/坏点等逐相机回归；反例：不要说它是 HDR/夜景数据集，不要忽略逐文件许可，不要假设每张都无人（仍应抽查）。
- **实际取得**：否。

---

## 4. 研究限定、需申请/注册或条款待核实（单列，不纳入开放下载）

> 以下数据均**未下载**。即使页面提供公开下载链接，也不代表可商用或可再分发；本文档按受限处理。

### 4.1 O-HAZE / I-HAZE / DENSE-HAZE / NH-HAZE（真实雾机配对去雾基准）

- **作者/来源**：Codruta O. Ancuti、Cosmin Ancuti、Radu Timofte 等（UPT / ETH Zurich 等）。
  - **O-HAZE**：<https://data.vision.ee.ethz.ch/cvl/ntire18/o-haze/>（CVPRW 2018；45 对户外真实雾/无雾，547 MB）。
  - **I-HAZE**：<https://data.vision.ee.ethz.ch/cvl/ntire18/i-haze/>（CVPRW 2018；35 对室内真实雾/无雾，312 MB，含 Macbeth ColorChecker）。
  - **DENSE-HAZE**：<https://data.vision.ee.ethz.ch/cvl/ntire19/dense-haze/>（ICIP 2019；33 对户外浓雾/无雾，245 MB）。
  - **NH-HAZE**：<https://data.vision.ee.ethz.ch/cvl/ntire20/nh-haze/>（CVPRW 2020；55 对户外非均匀雾/无雾，330 MB）。
- **许可 URL/状态**：没有正式许可文本或 CC 链接。
  - NH-HAZE 与 DENSE-HAZE 页面写明："We grant permission to use and publish all images on this website. However, if you use our ... dataset, please cite the papers."（允许使用和发表，要求引用）——但未明确说明商用、改编、再分发的条件，**保守列为未明确**。
  - O-HAZE 与 I-HAZE 页面只提供下载与引用信息，未找到同等授权语句，**许可未知/需向作者确认**。
- **位深与格式**：官方 zip 体积约 245–547 MB；官方页面未列统一位深与容器，二手资料对 PNG/JPEG 与分辨率说法存在冲突；本次调研未下载大文件核对，**位深/格式/分辨率未验证**。
- **曝光/配准/色彩**：同一场景、同一光照参数下先拍无雾再喷真实雾（专业雾机）拍有雾；I-HAZE 室内含 Macbeth ColorChecker；O-HAZE/DENSE/NH 户外。雾为**雾机产生的真实雾**，不是合成深度雾，也不是自然大气雾；理论上同机位近似配准，但可能有轻微位移/运动物体/光照漂移，且未提供逐像素配准/标定保证。
- **真值边界**：成对无雾图是相机输出参考（显示参考，不是 RAW 线性辐射度）；雾由雾机控制，浓度/空间分布与自然雾不同；场景数量少且多为固定布景；不能证明算法在自然户外雾/夜间雾上泛化。
- **适用指标与反例**：
  - 适用：配对去雾 PSNR/SSIM/CIEDE2000；本仓库 `dehaze` 可进一步在转换到 NV12/PPM 后比较 haze_region 的 luma/contrast/color error 与 detail_guard 的 halo/noise/clip。需人工定义 `haze_region` 与 `detail_guard` ROI，并避免低对比/近平坦目标（`docs/dehaze.md` 要求目标 luma std ≥ 2.0、range ≥ 8.0）。
  - 反例：合成雾不是真雾；雾机雾也不等于自然雾；PSNR 会受整体亮度/色偏/轻微错位影响，未必反映去雾结构恢复；过增强/过饱和/光晕可能在视觉上"更清晰"但相对 GT 误差增大；低纹理目标会导致退化参考拒判。
- **实际取得**：否（研究/许可未明确且单个 zip 体积大）。

### 4.2 NT-HAZE（NTIRE 2026 夜间图像去雾，CVPRW 2026）

- **作者/来源**：Codruta O. Ancuti 等（NTIRE-HAZE 组织）；仓库 <https://github.com/NTIRE-HAZE/Nighttime-Image-Dehazing-NTIRE-2026>，挑战页 <https://www.codabench.org/competitions/12855/>，CVPRW 2026 论文 "NT-HAZE: A Benchmark Dataset for Realistic Night-time Image Dehazing"。
- **许可 URL/状态**：数据受 Codabench 12855 的 NTIRE 2026 条款约束（<https://www.codabench.org/competitions/12855/> 的 Terms）："all data ... available only for open research and educational purposes, within the scope of the challenge ... copyright of the images remains in property of their respective owners ... agree not to redistribute the data without this notice." → **不可商用、不可再分发、仅研究/教育**。注意仓库的 MIT `LICENSE` 是**仓库软件/文档许可，不是数据许可**；仓库内只有 `README.md` 与 `LICENSE`，数据下载链接为占位 `[Download Link]`，本次调研未找到实际公开数据包。
- **位深与格式**：仓库 README 给出目录结构 `train/{hazy,clear}`、`val/{hazy,clear}`，但未说明文件格式、位深、分辨率与总大小；**未验证**。
- **曝光/配准/色彩**：40 个多样化**室内夜间**场景（居家环境），含不同颜色/纹理/反射物体及 Macbeth ColorChecker 用于色彩一致性与标定；雾由专业雾机产生以复现大气散射、夜间强光散射与人工光源造成的空间变化；配对真实有雾/无雾。夜间人工光源、眩光/光晕与真实雾混合，比日间雾机数据更接近"夜间真实雾"，但仍是室内雾机、非自然室外夜雾。
- **真值边界**：配对无雾图是相机显示参考（非辐射度真值）；场景为室内受控雾机；只有 40 个场景；可能有光源/物体/曝光轻微变化；数据获取入口未落实（README 占位）。
- **适用指标与反例**：论文报告 PSNR、SSIM、CIEDE2000；Codabench 开发阶段列出 PSNR/SSIM/LPIPS。适用夜间去雾像素与感知评估；反例：室内雾机不能替代真实室外夜雾；夜间灯光过曝/眩光会主导指标；仅 40 对、易过拟合；受限许可；不能把仓库 MIT 当数据许可。
- **实际取得**：否。

### 4.3 NTIRE 2025 Low Light Image Enhancement Challenge

- **作者/来源**：Xiaoning Liu、Zongwei Wu、Florin-Alexandru Vasluianu 等（UESTC / University of Würzburg / SJTU / University of Trento 等）；挑战页 <https://codalab.lisn.upsaclay.fr/competitions/21636>，NTIRE 2025 <https://www.cvlai.net/ntire/2025/>，论文 "NTIRE 2025 Challenge on Low Light Image Enhancement: Methods and Results"（arXiv:2510.13670）。
- **许可 URL/状态**：官方 CodaLab 页面需登录/JS 才能查看完整条款，本次调研未取得可引用条款原文；按 NTIRE 挑战惯例应仅限研究与教育、需注册获取，**受限/条款待核实**。注意：非官方 Hugging Face 镜像 <https://huggingface.co/datasets/okhater/NTIRE_LLE_2025> 标 `apache-2.0`，这是**非官方镜像元数据，不能当作官方数据许可**。
- **位深与格式**：论文称数据集覆盖昏暗、极暗、逆光、非均匀照明及室内/室外夜景，分辨率达到 4K 及以上；219 个训练对、46 个验证输入、30 个测试输入；验证/测试 GT 隐藏。论文称 "Detailed dataset specifications will be published in future work"，**位深/容器/精确分辨率未在公开材料中给出**。
- **曝光/配准/色彩**：共 219 训练图像对（低光输入+GT），验证/测试只有低光输入；GT 为正常光参考图，但官方未说明是否同设备/同拍摄时刻/配准；涉及逆光与明暗跨度，但无 HDR 辐射度或曝光包围，也无雾配对。
- **真值边界**：GT 隐藏且规格未公布；属于显示参考配对而非物理辐射度真值；不同场景分辨率、设备、噪声/压缩条件未知；不能当真实 HDR 或去雾 GT。
- **适用指标与反例**：官方排行榜用 PSNR、SSIM、LPIPS、NIQE，Final Rank 为加权组合（论文列出 PSNR 50%、SSIM 50%、LPIPS 40%、NIQE 20%）。反例：整体提亮、过锐化/平滑降噪、色彩偏移可能改善部分指标；NIQE 无参考指标可被纹理/噪声影响；GT 隐藏无法本地复核；数据许可与获取方式待确认。
- **实际取得**：否。

### 4.4 NTIRE 2025 Night Photography Rendering Challenge

- **作者/来源**：Egor Ershov、Sergey Korchagin、Alexei Khalin、Artyom Panshin 等（AIRI / IITP RAS / Gideon Brothers / University of Würzburg）；<https://nightimaging.org/challenges/2025/index.html>；论文 <https://openaccess.thecvf.com/content/CVPR2025W/NTIRE/papers/Ershov_NTIRE_2025_Challenge_on_Night_Photography_Rendering_CVPRW_2025_paper.pdf>。
- **许可 URL/状态**：挑战页面提供 Google Drive 数据链接；页面说明数据访问需注册（"Data access will be granted upon registration"），完整许可条款未在公开页面检索到，**受限/需注册/条款待核实**。
- **位深与格式**：配对低光图像在同一场景**同时**拍摄，覆盖夜间户外与低光室内：**Huawei Mate 40 Pro 主摄 16-bit raw PNG（全分辨率）** + **Sony ZV-E10 8-bit JPEG** 目标；另有 JSON 元数据；挑战开发阶段提供只含 Huawei 输入、不含 Sony GT 的验证集（页面列出 50/125/125 张验证与 150 张最终测试；论文片段提到最终测试 200 对且完整数据集公开，具体数量以官方链接为准）。
- **曝光/配准/色彩**：Huawei 与 Sony 通过**分光镜**同时拍摄同一场景，时间一致性较好，但不同传感器/镜头存在视差、颜色/色调/降噪/锐化管线差异；目标是复现"专业相机处理后的 Sony JPEG"，不是物理辐射度；场景含夜景强光源、低光室内、噪声与高光。
- **真值边界**：Sony ZV-E10 **8-bit JPEG 处理后输出**是显示参考目标，非场景线性辐射度；Huawei raw 是 16-bit PNG 封装 raw-RGB，不做 RAW 传感器噪声/动态范围真值；没有雾/无雾配对；不是无噪声物理真值。
- **适用指标与反例**：官方用 PSNR、SSIM 与 MOS（主观）联合评估；适用夜间去噪/亮度/色彩渲染对比；反例：匹配 Sony JPEG 的色调/锐化不等同物理准确；8-bit JPEG 目标有压缩/剪切；不同设备视差/镜头差异会惩罚正确但风格不同的输出；MOS 主观；不能当作 HDR 辐射度或去雾 GT。
- **实际取得**：否。

### 4.5 NTIRE 2025/2026 Efficient Burst HDR and Restoration

- **作者/来源**：2025：Sangmin Lee、Eunpil Park、Angel Canelo、Hyunhee Park 等（Samsung Electronics MX Camera Innovation Group）+ NTIRE 组织者（Xin Jin、Chongyi Li、Chun-Le Guo、Radu Timofte 等）；<https://codalab.lisn.upsaclay.fr/competitions/21316>，论文 arXiv:2505.12089。2026：<https://www.codabench.org/competitions/12922/>，CVPRW 2026 报告（Park 等）。
- **许可 URL/状态**：CodaLab 2025 / Codabench 2026 的 NTIRE 条款："all data provided by NTIRE are freely available to the participants ... under license terms provided with the data. The data are available only for open research and educational purposes, within the scope of the challenge ... You agree not to redistribute the data without this notice." → **仅研究/教育、仅限挑战范围、不得再分发、不可商用**。2025 论文是 arXiv **CC BY-NC-SA 4.0**，这是**论文许可，不是数据许可**。
- **位深与格式**：合成 RAW 多帧融合数据集，由虚拟成像管线生成：每场景 **9 帧 RAW**，覆盖 3 档曝光（低/中/高）与不同噪声水平，加入噪声（高斯+泊松）、旋转、平移、运动模糊；第一帧作为参考帧与 GT 完全对齐；训练 300 场景、验证/测试各 20 场景（2025）；分辨率 **768×1536**；数据/GT 以 **16-bit `.tif`** 提供（2026 页面描述为含 GRBG Bayer 的噪声 RAW 输入与 GT，约同分辨率/同训练规模）；但 PSNR 在转成 8-bit 后计算，SSIM 在灰度上计算。
- **曝光/配准/色彩**：合成多曝光 RAW 序列（3 档曝光 × 3 帧）；GT HDR RGB 由 9 帧干净图像合成；人为退化（噪声/旋转/平移/运动模糊）模拟手持多帧；无真实相机噪声/颜色/光学效应；不涉及真实雾/夜景。
- **真值边界**：GT 是合成 HDR RGB（由虚拟管线/干净帧合成），不是真实场景辐射度；合成 RAW 与合成退化不能代表真实传感器噪声/配准误差；第一帧预对齐到 GT 降低了配准难度；仅研究/教育、受限。
- **适用指标与反例**：官方指标 PSNR（8-bit 转换后）+ SSIM（灰度）；适用于多曝光融合/RAW 融合/对齐/降噪的合成基准；反例：合成数据高分≠真实 HDR；8-bit PSNR 会损失 HDR 高光动态范围信息；GT 由输入帧合成可能偏向保留相同合成噪声/模糊假设；受限许可；不能用于真实夜雾去雾声明。
- **实际取得**：否。

### 4.6 NTIRE 2026 Low-light Enhancement: Twilight Cowboy Challenge

- **作者/来源**：Aleksei Khalin、Egor Ershov、Artem Panshin、Sergey Korchagin 等（AIRI / IITP RAS / University of Würzburg 等）；<https://www.codabench.org/competitions/13591/>，<https://nightimaging.org/>，论文 arXiv:2608.09782。
- **许可 URL/状态**：Codabench 13591 的 NTIRE 2026 条款：仅限研究与教育、挑战范围内、不得再分发、不可商用。**受限**。网页提到的 baseline 代码（GitHub `Zufarovich/TWILIGHT-COWBOY-CHALLENGE-BASELINE`）是代码，不是数据许可。
- **位深与格式**：真实低光/夜景（室内低光 + 室外夜间），共 **585 个真实场景**；每场景 **5 帧 RAW `.dng`**（同场景静态、手持拍摄，存在自然错位）；输出要求为 **16-bit 灰度 `.png`**，且需与第一帧对齐（官方页/论文）；论文说明训练/验证/测试划分存在口径差异（摘要 585 场景；论文初版 250 训练对 + 50 验证，第二阶段再加 150 训练对 + 50 验证，最终测试 85 对；2026 页面 Stage 1 写 200 训练 + 50 验证），以官方最终数据页为准。
- **曝光/配准/色彩**：OnePlus Ace 2 Pro 主摄，固定 ISO 100、快门 1/10 s、光圈 f/1.8、对焦无穷远；每个场景先在三脚架上用遥控拍 **270 帧 RAW** 构造 GT，再手持拍 5 帧错位输入；存在真实噪声、混合照明与手持位移。GT 构造：270 帧强度对齐（剔除 99.7% 区间外帧）、逐像素稳健均值、再分位数归一化（SIDD 风格）——因此 GT 是**合成平均的无噪声估计**，不是自然单次长曝光。
- **真值边界**：GT 是 270 帧对齐平均 + 分位归一化的结果，非物理辐射度真值；输出为 16-bit 灰度（非彩色/HDR 辐射）；仅对齐到第一帧；未公开/获取测试 GT；没有雾/无雾配对。
- **适用指标与反例**：官方用平均 PSNR 与 SSIM，最终排名分 `S = 0.6·rank(PSNR) + 0.4·rank(SSIM)`；适用夜间 burst 对齐+降噪评估；反例：过度平滑可提高 PSNR/SSIM；GT 的均值/归一化会影响亮度与对比偏好；灰度输出不评估色彩；对齐误差会与去噪质量混淆；受限许可。
- **实际取得**：否。

### 4.7 The HDR Photographic Survey（Mark Fairchild，RIT）

- **作者/来源**：Mark D. Fairchild（Rochester Institute of Technology）；<http://www.markfairchild.org/HDR.html>。
- **许可 URL/状态**：官方页 "Copyright and Usage Notice"：图像与数据 "made publicly available, free of charge, for research purposes and non-commercial publication in research journals, presentations, and conference proceedings. Any commercial publication of these images is prohibited." 需署名 "Mark Fairchild's HDR Photographic Survey"；页面同时写 "placed in the public domain for non-commercial research purposes"。→ **仅非商用研究，禁止商业出版；改编/再分发条件未明确**，受限。
- **位深与格式**：106 张 HDR 图像；**OpenEXR**（页面称通常约 40 MB/张；half/float 位深未在索引页说明，**未验证**）；28 张附色度/外观数据；另提供全部原始 `.NEF` 曝光（约 14+ GB）与部分场景约 70 MB 的 16-bit TIFF 镜面球图；曝光组间隔 **1 EV**；HDR 图像带绝对亮度换算系数（数据文件/页面）。
- **曝光/配准/色彩**：真实场景曝光包围（每档 1 EV）重建 HDR；部分场景有绝对亮度标定、色度测量图与视觉外观尺度；相机 RAW 可能由三脚架/手持拍摄，运动/配准限制需逐场景检查；色彩经过系统表征（CIE XYZ/色度测量）。
- **真值边界**：28 张有完整色度/外观测量，其余至少有绝对亮度标定，但不是逐像素辐射度真值；无雾/无雾配对；无 ISP A/B 输出；场景以日间户外/风景为主，不覆盖雾/夜景。
- **适用指标与反例**：适用 HDR 重现精度（亮度误差、CIEDE2000、外观/偏好尺度）、色调映射/色彩管理评估；反例：非商用限制；曝光包围运动鬼影；测量子集有限；镜面球图不是场景辐射图；EXR 文件大且格式/伽马/亮度缩放需逐图读取；不能当作去雾/夜景 GT。
- **实际取得**：否。

### 4.8 NightOwls（Oxford 等）

- **作者/来源**：Lukáš Neumann、Michelle Karg、Shanshan Zhang、Christian Scharfenberger 等（University of Oxford 等）；<https://www.nightowls-dataset.org/download/>。
- **许可 URL/状态**：下载页自定义条款：允许学术/非学术实体用于**非商用**（学术研究、教学、科学出版、个人实验）；**不得分发数据集或修改版本**；**不得商用**；需引用；AS IS；并链接 Dataset Privacy Notice（<https://www.robots.ox.ac.uk/~vgg/terms/dataset-privacy-notice.html>）。→ 非商用、禁再分发、含人物隐私，受限。
- **位深与格式**：PNG/JSON（Python）与 Caltech 兼容 MATLAB 格式；训练 135 GB、验证 50 GB、测试 100 GB（另有标注 JSON/MAT）；图像位深/分辨率未在下载页明确列出（**未验证**）；真实夜间街景/行人，**包含大量人物**。
- **曝光/配准/色彩**：真实夜间视频帧，自动曝光/白平衡、噪声与运动模糊；没有配对无噪/无雾 GT；没有 HDR/曝光组；色彩未标定。
- **真值边界**：真值只有行人框/分割等标注，不是像素级恢复真值；没有干净参考图；不能用于去雾/HDR 像素评估。
- **适用指标与反例**：适用夜间行人检测/分割 mAP/IoU；反例：含人物隐私、非商用、禁止再分发/修改分发；无像素级 GT；数据体积大；光照/运动复杂，不适合 ISP 输出画质结论。
- **实际取得**：否。

### 4.9 NightCity（SJTU / CityU / Stanford）

- **作者/来源**：Xin Tan、Ke Xu、Ying Cao、Yiheng Zhang、Lizhuang Ma、Rynson W. H. Lau（SJTU / City University of Hong Kong / Stanford）；<https://digitalmedia.sjtu.edu.cn/people/phd/tanxin/NightCity/index.html>（IEEE TIP 2021）。
- **许可 URL/状态**：页面 Terms and Conditions：仅用于**非商用**目的（教学、研究）；不得用于商业利益/私人财务收益；研究论文需引用其 publication；媒体使用需链接官网；保留未明示权利；AS IS。→ 非商用教学/研究，受限。
- **位深与格式**：4,297 张真实夜景图像 + 像素级语义标注；图像约 1.8 GB（训练+测试），标签约 140 MB；图像来自互联网行车记录仪夜间视频，编码/位深/分辨率未在页面明确说明（**未验证**）；含城市夜间道路/车辆/行人等（隐私/来源需注意）。
- **曝光/配准/色彩**：真实夜间驾驶视频帧，混合过曝/欠曝、运动模糊、视频压缩伪影；无配对无噪/无雾图；无曝光组；单帧语义标注，非恢复 GT。
- **真值边界**：只有语义分割标签图，不是像素级恢复/辐射度真值；来源互联网视频有二次压缩与版权/隐私不确定性。
- **适用指标与反例**：适用夜间语义分割 mIoU / 曝光感知分割；反例：非商用、无恢复 GT、视频压缩伪影、不能作为 HDR/去雾 GT；数据来源/隐私需审查。
- **实际取得**：否。

### 4.10 RESIDE（数据许可未知）

- **作者/来源**：Boyi Li、Wenqi Ren、Dengpan Fu、Dacheng Tao、Dan Feng、Wenjun Zeng、Lei Zhang；论文 "Benchmarking Single-Image Dehazing and Beyond"（arXiv:1712.04143，IEEE TIP 2019）；官方入口 <https://sites.google.com/view/reside-dehaze-datasets>（访问超时），官方链接仓库 <https://github.com/Boyiliee/RESIDE-dataset-link>。
- **许可 URL/状态**：链接仓库带 **MIT LICENSE**（<https://github.com/Boyiliee/RESIDE-dataset-link/blob/master/LICENSE>），但该仓库只是下载链接集合；**MIT 不是图像数据许可**。官方数据站点未找到数据许可声明，**数据许可未知**，本次调研无法从官方页面确认（访问超时）。不得将 MIT 或论文许可当作数据许可。
- **位深与格式**：RESIDE 分为 ITS（室内合成训练对）、OTS（室外合成训练对）、SOTS（室内/室外合成测试对）、RTTS（真实雾图，无 GT，带检测标注）、HSTS 等子集；常见计数 ITS 约 13,990 对、SOTS 室内/室外各 500 对、RTTS 4,322 张真实无配对雾图；OTS 计数在不同版本/二次文献中有 72,135 与 313,950 等不一致口径（**未核实，需以官方清单为准**）；图像通常为 8-bit sRGB JPG/PNG（**未从官方页面核实**）。
- **曝光/配准/色彩**：ITS/OTS/SOTS 用深度图 + 大气散射模型合成雾，GT 是原始清晰图；RTTS 为互联网真实雾图但**无对应无雾 GT**；不是同一拍摄现场的曝光/配准数据；色彩/压缩因来源而异。
- **真值边界**：合成雾的 GT 是清晰源图，但合成模型（均匀/深度散射、合成雾浓度）简化且**合成弱化不代表真实雾**；RTTS 只有真实雾输入与任务标注，没有像素 GT；不能用 RESIDE 合成测试集宣称真实去雾效果。
- **适用指标与反例**：适用去雾训练/合成基线、PSNR/SSIM 与 RTTS 检测 mAP；反例：合成雾分布与真实雾/夜间雾差异大；RTTS 无 GT 只能用无参考或下游任务指标；数据许可未知；不能把 MIT 仓库许可当数据许可。
- **实际取得**：否。

---

## 5. 实际下载小批（仅 `build/external/hdr/`，被 `.gitignore` 的 `/build/` 忽略）

### 5.1 下载范围与合规核查

- 仅从 **Poly Haven**（CC0 1.0，明确可商用/改编/再分发）public API 与文件服务器下载 **3 个独立场景**的 **2k `.hdr`** 文件，总大小 **18,206,920 字节 = 17.36 MiB**。
- 全程使用唯一 User-Agent 访问 Poly Haven API/文件服务（遵守 API ToS）；先查 `/assets` 元数据，再查 `/files/{id}` 获取 URL/大小/MD5，再下载实际 HDRI 文件；不是网页预览图/缩略图。
- 下载完成后用本地一次性脚本只读检查：文件头/魔数、Radiance 头信息、分辨率行、完整 RLE 解码、MD5 与 Poly Haven API 一致、计算 SHA256；**未运行任何下载的脚本/程序，未安装软件，未访问受限文件或绕过认证**。
- 隐私：所选 3 个场景分别为自然荒原逆光、草地清晨薄雾、沙漠夜空，**未见人物、正脸、车牌或私人信息**（也不含近景建筑内部/个人物品）；元数据中的作者名/地点坐标是公开场景归属信息，非个人敏感数据。

### 5.2 本地样本清单与校验值

本地路径均为仓库相对路径，位于已忽略目录（不会进入提交）：

| 本地样本（ignored） | 场景/用途 | 作者 | 来源页 | 字节 | 像素 | MD5（与 API 一致） | SHA256 |
|---|---|---|---|---|---|---|---|
| `build/external/hdr/ticknock_02_2k.hdr` | 逆光低太阳 + 强镜头光晕 + 长阴影，高对比（`evs_cap=21`，WB 5400 K） | Savva Zakharov | <https://polyhaven.com/a/ticknock_02> | 6,072,557 | 2048×1024 | `431194626d3802d9dc3629742867c7f7` | `defafa83c687d0892deb2fbeccc1c26423650eebcb922e1d1ed622b9e5e4ec67` |
| `build/external/hdr/kloppenheim_01_2k.hdr` | 清晨薄雾草地 + 阴天低对比（`evs_cap=8`，API 无 whitebalance） | Greg Zaal | <https://polyhaven.com/a/kloppenheim_01> | 5,296,207 | 2048×1024 | `a24175d34c7fbd1ed3542f2e81ae560b` | `24c4777deff5e2f706dba5423d8550be8cbcd714c70473e3810e68f6fc454a0c` |
| `build/external/hdr/rogland_clear_night_2k.hdr` | 真实晴朗夜空/银河/沙漠岩石，低对比夜景（`evs_cap=12`，WB 4176 K） | Greg Zaal | <https://polyhaven.com/a/rogland_clear_night> | 6,838,156 | 2048×1024 | `bd652268098521c5fd23e9fd1a4368b0` | `6f4f09d4385c5774a0d093882b053d97eb63fa331b3878c8e66707426eb031b9` |

- 三个文件的来源页许可均为 Poly Haven 统一 **CC0 1.0**：<https://polyhaven.com/license>；资产页、MD5/SHA256 与许可记录见元数据文件 `datasets/catalog/hdr.csv`（原文件经 Poly Haven API `/files/{id}` 获取，未保存临时直链）。
- 文件格式校验：三个文件魔数均为 `#?RADIANCE`，头含 `FORMAT=32-bit_rle_rgbe`，分辨率行 `-Y 1024 +X 2048`；完整 RLE 解码成功（与文件长度对齐），确认不是 HTML/网页或伪装文件；`kloppenheim_01` 头部另含 `# Made with Adobe Photoshop`、`GAMMA=1`、`PRIMARIES=0 0 0 0 0 0 0 0`。
- 解码统计（仅供素材选择参考，不是质量真值）：三文件均无 `E=0` 纯黑像素；色道 mantissa 达 255 的像素占比分别为 0.7555% / 0.6579% / 0.5098%（RGBE 有独立指数，不等于 LDR 剪切）；亮度 Y 中位数/99.9 分位/最大值约为：ticknock_02 `0.0255 / 3.319 / 206205`，kloppenheim_01 `0.1415 / 5.022 / 82.456`，rogland_clear_night `0.0827 / 1.058 / 139.706`。可见逆光场景高光跨度远大于薄雾与低对比夜空场景。
- 规格/元数据来源记录（用于复现）：Poly Haven `/files/{id}` 给出的 `files_hash` 分别为 `52962268349c7d375bb4a2d93345c3eb2fa5f40e`（ticknock_02，发布日期 2026-03-13）、`30be60f492719a37ed52618b1cdfecf0d75cc4d6`（kloppenheim_01，2020-03-03）、`ade06803bec719e9333da83cfa8df0973ad66bfc`（rogland_clear_night，2024-10-08）；三资产最高分辨率分别为 20480×10240、24576×12288、24576×12288，本次只取 2k 版本以控制下载量。
- 未提交媒体：`build/` 被 `.gitignore` 的 `/build/` 忽略；公开内容仅包含本文件与 `datasets/catalog/hdr.csv` 元数据。

---

## 6. 与本地评估模块的映射、适用指标与反例

> 本地工具只评价外部结果：`docs/hdrwdr.md` 与 `docs/dehaze.md` 均只读调用方提供的 8-bit NV12 单帧 A/B 输出与显式 ROI/参考，不读取 RAW/EXR/HDRI，不联网。以下外部数据不能直接喂给评估器，必须先由外部流程生成结果并转换/标注 ROI；本文档不修改任何程序或指标。

### 6.1 去雾（`dehaze`）

- 输入约束（见 `docs/dehaze.md`）：单计分帧 NV12 8-bit A/B，A 为基线、B 为被评输出；必须提供同尺寸 PPM P6 RGB8 的 `ref.full_color` 无雾目标；`haze_region` 为 primary ROI（至少 8 像素，目标参考 luma std ≥ 2.0、range ≥ 8.0），`detail_guard` 为 guard ROI；A 与目标几乎一致会触发 `scene_not_triggered`。
- 因此外部去雾数据若要接入，需要：
  1. 选择成对雾/无雾数据中的一帧，将无雾 GT 转为 PPM P6 RGB8，将有雾输入与去雾输出转为同尺寸 NV12 8-bit（注意 range/matrix/色度抽样与色彩一致性）；
  2. 人工定义 `haze_region`（有雾且 GT 有足够纹理/对比的区域）和 `detail_guard`（无雾清晰区，保证 guard 中有足够 edge/flat 像素，否则对应指标无效）；
  3. 保持单帧单计分帧（`frame_count=1`、`warmup_frames=0`），否则返回 `UNVERIFIED`。
- 优先来源（真实雾机配对）：O/NH/DENSE/I-HAZE、NT-HAZE（夜间室内）；但许可均未明确开放，**不能直接纳入开放再分发**，只能在获得许可/授权后用于外部评估。
- 合成数据（RESIDE ITS/OTS/SOTS、NTIRE Burst HDR 等）只能验证工具链路或做合成基线；**合成雾/合成弱化不代表真雾**，不能据此宣称真实去雾效果。
- 反例：盲目提亮会造成 `luma_mae` 变大；过度拉对比会偏离 `contrast_error`（绝对值双向偏差）；加饱和/偏色会抬高 `color_error`；清晰区过增强会增大 halo/clip；目标低对比会被 `degenerate_reference` 拒绝；轻微错位/曝光差异会主导像素误差而非去雾结构。

### 6.2 HDR / WDR 与明暗场景（`hdrwdr`）

- 输入约束（见 `docs/hdrwdr.md`）：单帧 NV12 8-bit A/B，`exposure_group` 非空，`dark`/`bright` 两个 primary ROI，可选 guard；指标为暗/亮部 `local_contrast`、`gradation_span`、`dark_noise`、`bright_noise`、`shadow_crush`、`highlight_clip`、`guard_local_contrast`，阈值是项目启发式；**不宣称测得传感器动态范围，也不排除运动鬼影（`ghosting not assessed`）**。
- 外部数据映射：
  - Poly Haven HDRI 等辐射图必须先在外部转为 8-bit SDR/NV12（色调映射/曝光缩放/裁剪），再定义 `dark`/`bright` ROI；评估的是转换后的输出层次与剪切，而不是原始 HDR EV 值。本项目实际样本可用于生成逆光（ticknock_02）、低对比薄雾（kloppenheim_01）、夜空（rogland_clear_night）的外部 A/B 素材，但它们是单帧全景，没有雾/无雾配对，**不能当去雾 GT**。
  - 曝光组/融合：NTIRE Burst HDR（合成 9 帧 RAW，受限）、Google HDR+（同曝光 burst，CC BY-SA，含人物）、Fairchild HDRPS（1 EV 曝光组 + EXR，非商用）、Night Photography Rendering（raw+JPEG 配对，受限）需要外部 RAW 合成/对齐/融合生成 A/B 后再评估；本仓库不读 RAW，也不做融合。
  - 夜景/低光：Twilight Cowboy（真实 5 帧 DNG，受限）、NightOwls/NightCity（标注/检测，非恢复 GT，受限）、NTIRE 2025 LLE（配对但条款/获取待核实）可用于外部夜景增强测试，但目标多为显示参考或标注，不是辐射度真值。
- 反例：均匀提亮会改变亮度但不会改善暗部层次/局部对比，甚至造成高光 clip；增加噪声会抬高 `dark_noise`/`bright_noise`；直接截掉高光会塌缩亮部层次；单帧 A/B 没有运动证据，无法检测融合鬼影；把 HDRI 全景直接当自然透视图像会受等距柱状投影/接缝影响；显示参考 HDR（1000 nit PNG）不等于场景线性 HDR。

### 6.3 推荐当前可用组合

1. **元数据/许可可开放再分发**：Poly Haven CC0（已下载 3 个真实场景 `.hdr`）用于逆光/HDR/夜景素材；aaron-rust CC0 用于 HDR 容器/色调映射开发测试（需可接受 10 GiB LFS 与隐私抽查）；Google HDR+ 仅在有 CC BY-SA 合规与隐私审查时用于 burst 对齐/降噪；raw.pixls.us 仅逐文件 CC0 用于 RAW 管线回归。
2. **真实雾/真实夜雾评估**：O/NH/DENSE/I-HAZE（日间雾机）与 NT-HAZE（夜间室内雾机）最接近"真实雾配对"，但许可均需确认/申请，且不是自然大气雾；建议获取书面许可后再纳入内部外部评估集，并明确标注"雾机真实雾、非自然雾"。
3. **仅合成/受限**：NTIRE Burst HDR 与 NTIRE 2025 LLE 可用于外部合成/受限基准对照，不应与开放可再分发数据混放，也不能对外声称真实场景泛化。

---

## 7. 未验证项与后续核查清单

- **Poly Haven**：`.exr` 文件位深未核对；本次只下载 2k `.hdr`（非 20K/24K 原图），不能代表最高分辨率细节；`kloppenheim_01` API 无 `whitebalance` 字段；许可页与 API ToS 会随时间变化，验证日期为 2026-12-26。
- **O-HAZE / I-HAZE / DENSE-HAZE / NH-HAZE**：官方 zip 未下载，精确文件格式/位深/分辨率/图像尺寸未核对（二手资料 PNG/JPEG 说法冲突）；O-HAZE/I-HAZE 无明确许可声明；NH/DENSE 的"允许使用和发表"是否包含商用/改编/再分发未明确，需联系作者。
- **NT-HAZE**：仓库仅有 README/LICENSE，数据下载链接为占位；实际数据格式、位深、分辨率、总大小、可获取性未验证；MIT 仅覆盖仓库，数据许可以 Codabench 12855 条款为准（仅研究/教育、不可再分发）；未取得数据。
- **NTIRE 2025 LLE**：官方 CodaLab 完整条款未捕获（需登录/JS），获取方式与数据许可需核实；论文未公布位深/容器细节；非官方 HF 镜像的 `apache-2.0` 未采信；未取得数据。
- **NTIRE 2025 Night Photography Rendering**：官方 Google Drive 未下载；完整许可条款/注册要求以页面/组织方为准；论文与页面的测试集数量口径（150 vs 200 对）需核对；16-bit raw PNG 与 Sony 8-bit JPEG 的对应/配对完整性未逐文件验证。
- **NTIRE Burst HDR 2025/2026**：未下载数据；2026 报告仅从 Codabench 元数据与检索摘要核对，未获取完整 PDF/数据；合成数据不可代表真实相机；受限许可。
- **Twilight Cowboy 2026**：未下载数据；论文/页面/摘要的数据划分口径不同（200/250/300 训练、585 场景、85 测试），需以官方最终发布为准；GT 生成细节仅来自论文文本，未用实际文件验证。
- **Fairchild HDRPS**：未下载；EXR 精确位深（half/float）、曝光组配准/运动、绝对亮度文件格式未逐图验证；非商用限制明确。
- **NightOwls / NightCity**：未下载；位深/分辨率/压缩格式、数据来源版权与隐私合规未逐文件审计；均有明确非商用/限制条款。
- **RESIDE**：官方站点连接超时，数据许可未直接核实；OTS 等子集数量存在不同版本口径；仅确认链接仓库 LICENSE 为 MIT（不是数据许可）。
- **aaron-rust/hdr-sample-images**：未下载（约 10 GiB Git LFS），未逐文件审计是否含人物/隐私；各容器位深未逐一核对。
- **Google HDR+**：未下载（全量 765 GiB/子集 37 GiB），RAW 精确位深未逐 DNG 核对；官方明确含人物/亲友，需隐私与 CC BY-SA 合规审查。
- **raw.pixls.us**：未下载；逐文件 License 列、非 CC0 排除、是否含人物需逐批抽查。
- **真实自然雾 + 配对无雾**：本次未找到许可明确开放、体量适中且可直接下载的自然大气雾/夜间自然雾配对数据；Poly Haven `kloppenheim_01` 只是薄雾单帧，无配对无雾 GT，不满足配对去雾 GT 条件。
- **媒体与提交**：实际下载媒体全部在已忽略的 `build/external/hdr/`；本文件与 `datasets/catalog/hdr.csv` 为公开文档/元数据，媒体不入库，未修改产品程序、指标或构建脚本。

---

*许可与来源核查记录见元数据目录：`datasets/catalog/hdr.csv`。*
