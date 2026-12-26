# 外部数据 3：色彩、纹理、锐化、失真与主观评价

> 核对、下载与验证日期：2026-12-26（UTC+08:00）
> 范围：只记录外部数据来源、许可与适用性；不修改产品程序、指标或评判规则；媒体不入库。
> 本地小样目录：`build/external/color/`（已由 `.gitignore` 的 `/build/` 忽略；仅供本地只读核验，不提交）。
> 统一归档：跨域入口见 [README.md](README.md)，逐文件汇总见 [`../../datasets/catalog/samples.csv`](../../datasets/catalog/samples.csv)；独立核验副本见已忽略的 `build/external/verified/color/`。

## 1. 结论摘要

- 联网核对了 **12 个候选集**（含单文件样本、CC0 纹理、开放色彩靶标、全参考失真库与主观质量标签库）；每个候选集的一手来源、许可链接、署名、版本、改编/商用/再分发要求、格式/位深、参考意义与不可证明内容见 §2、§3 和 [`datasets/catalog/color.csv`](../../datasets/catalog/color.csv)。
- 在已忽略目录 `build/external/color/` 下仅下载了 **7 个无损 PNG 小样，合计 10,302,419 字节（9.8252 MiB）**。下载过程只取直接图片文件，未下载或运行任何来自外部的程序/脚本，未安装软件，未绕过登录。
- 小样由 **6 个真实场景/真实材质来源的无损图像** + **1 个 CC BY-SA 4.0 的真实 ColorChecker Passport 色彩靶标照片**组成，覆盖平滑区、文字、材质/高频纹理与彩边（颜色边界），并含 **8-bit 与 16-bit RGB** 两种通道深度：5 个 8-bit RGB、1 个 8-bit 灰度、1 个 16-bit RGB；全部为无损 PNG、非交错，均通过完整解码与本地 SHA256/尺寸/像素格式核验。
- 已单列的受限或未核实项：TESTIMAGES（CC BY-NC-SA 4.0，非商用）；DTD（仅研究用途、来源 Google/Flickr）；DIV2K（仅学术研究、版权归原 owners）；LIVE（许可较宽松但 9 张 Visual Delights 输入图限库内使用，且 Release 2 下载需表单密码）；TID2013（官网无明确开放许可，参考图来自 Kodak，UPIQ 镜像的 CC BY 4.0 不应自动覆盖上游权利）；KADID-10k（仅称对研究社区免费并需引用，无明确开放/商用许可）；BabelColor ColorChecker 数据/图像（需许可，法律页禁止未经许可复制再分发）。
- **不从代码许可推断数据许可**：scikit-image 代码本身采用 BSD-3-Clause，但本文件只按 `skimage.data` 各文件自己的许可说明判定数据；例如 `page.png`、`moon.png`、`color.png` 未在 `_fetchers.py` 中给出明确数据许可（`Copyright David Root. Licensed under CC-0` 实际属于 `human_mitosis`，不属于 `colorwheel`/`color.png`），因此均未纳入小样，即使其中一些看起来适合作为文字/平滑图/色彩靶标。

## 2. 候选集总览

| ID | 候选集 | 类型 | 许可/条款结论 | 本次本地小样 |
|---|---|---|---|---|
| `skimage-data` | scikit-image `skimage.data` 单文件样本（v0.26.0） | 真实照片、文字图 | 逐文件 PD/CC0；代码许可不延伸 | **已下载 4 个 PNG** |
| `polyhaven` | Poly Haven 1K diffuse PNG 纹理 | 已渲染/烘焙材质贴图 | CC0 1.0；可商用、改编、再分发，免署名 | **已下载 2 个 PNG** |
| `ambientcg` | ambientCG 材质/照片纹理 | PBR 材质、照片纹理 | CC0 1.0（含可下载资产与预览 render） | 未下载（覆盖已足够） |
| `testimages` | TESTIMAGES（COLOR / PATTERNS / SAMPLING） | 合成色彩/几何靶标与重采样图 | CC BY-NC-SA 4.0；须署名、非商用、相同方式共享、引用论文 | 未下载（非商用） |
| `live` | LIVE Image Quality Assessment Database Release 2 | 全参考失真图 + DMOS | 整体许可宽松但含 Visual Delights 限制图片；Release 2 需表单密码 | 未下载 |
| `tid2013` | TID2013 v1.0 | 全参考失真图 + MOS | 官网无明确开放许可；UPIQ 镜像标 CC BY 4.0 但有上游/Kodak 保留 | 未下载 |
| `kadid10k` | KADID-10k | 人工失真图 + DMOS | 对研究社区免费并需引用；无明确开放/商用/再分发许可 | 未下载 |
| `dtd` | Describable Textures Dataset r1.0.1 | 纹理属性数据集 | 仅研究用途；图源 Google/Flickr，无开放许可 | 未下载 |
| `div2k` | DIV2K | 2K 自然图/超分 | 仅学术研究；版权归原 owners | 未下载 |
| `wikimedia-cc` | Wikimedia Commons ColorChecker / Color Checker 靶标文件 | 真实/合成/矢量色彩靶标 | 逐文件 PD / CC0 / CC BY-SA 4.0 | **已下载 1 个 PNG（ColorChecker Passport，CC BY-SA 4.0）** |
| `babelcolor` | BabelColor ColorChecker 数据与合成图像 | 色彩靶标参考数据 | 需书面许可；禁止未经许可复制再分发 | 未下载 |
| `upiq` | UPIQ（University of Cambridge） | 统一光度 FR-IQA 参考/失真 + 标签 | 条目声明 CC BY 4.0（“Except where otherwise noted”）；上游 TID2013/LIVE 权利需另核 | 未下载（2.35 GB） |

## 3. 候选集逐项核对

### 3.1 `skimage-data`：scikit-image `skimage.data` 单文件样本（已选 4 个）

- **一手来源**：GitHub 固定标签 `v0.26.0` 的数据目录 <https://github.com/scikit-image/scikit-image/tree/v0.26.0/src/skimage/data>；API 文档 <https://scikit-image.org/docs/stable/api/skimage.data.html>（当前稳定版为 0.26.0）；逐文件许可/来源说明在 `src/skimage/data/_fetchers.py` docstring <https://github.com/scikit-image/scikit-image/blob/v0.26.0/src/skimage/data/_fetchers.py>。
- **版本**：`v0.26.0`，提交 `ee0a7a3ebd9ac8c2602f40e55bc015a3c8a81ae8`（2025-12-20）。4 个文件的 GitHub 条目 blob SHA1 与下载文件的 `git hash-object` 全部一致，大小也逐一一致。
- **许可与署名（逐文件）**：
  - `astronaut.png`：NASA Great Images 数据库照片（<https://flic.kr/p/r9qvLn>）；scikit-image 注明 “No known copyright restrictions, released into the public domain”。照片人物为 NASA 宇航员 Eileen Collins；无敏感私人信息；NASA 标识、肖像/形象权与商标权未单独评估。
  - `chelsea.png`：CC0，摄影者 Stefan van der Walt。
  - `coffee.png`：CC0，摄影者 Rachel Michetti（Pikolo Espresso Bar 提供）。
  - `text.png`：来源 Wikipedia `File:Corner.png` <https://en.wikipedia.org/wiki/File:Corner.png>（作者 Retardo，Public domain）；scikit-image 保存为裁剪/灰度 PNG。
- **格式/位深**：本次选用的 4 个文件均为无损 PNG、非交错：3 个 8-bit RGB（`astronaut`、`chelsea`、`coffee`）与 1 个 8-bit 灰度（`text`）。详细尺寸、字节数、SHA256 与实际 `pix_fmt` 见 §4。
- **改编/商用/再分发**：所选 4 个文件为 PD/CC0，允许复制、改编、商用与再分发，无法定署名义务；建议保留来源与许可说明，不暗示 NASA/scikit-image/作者背书。不得把 scikit-image 代码的 BSD-3-Clause 当作数据许可依据。
- **参考意义**：真实人物/静物/动物摄影覆盖平滑皮肤与面罩、彩色国旗/徽章边界、眼睛与背景平滑区、毛发高频纹理、陶瓷高光与木纹、金属高光；`text.png` 提供手写文字/数学笔画与横线。
- **适用与不可证明**：适合作为后续**受控失真**的干净源图（锐化、模糊、色度噪声、色度子采样、合成色边/横向色差、饱和度/色调变化等）与显示/色彩管线自检；不能证明真实 ISP、传感器或镜头表现，不能当作标定 ColorChecker 或色度计参考；`astronaut`/`chelsea`/`coffee` 可能已被上游缩放/处理（无损 PNG 容器不等于相机 RAW 或线性场景光）；`text.png` 是裁剪/灰度派生文件，不是原始扫描/相机文件。
- **未纳入的同源文件及原因**：`page.png`（无明确数据许可）、`moon.png`（无明确许可说明）、`color.png`/`colorwheel()`（无明确数据许可；0.22/0.26 文档中 `Copyright David Root` 的 CC0 说明属于 `human_mitosis`，不属于色轮图）、`rocket.jpg`（PD 但 JPEG 有损）、`brick.png`/`grass.png`/`gravel.png`（CC0 但已是灰度/透视处理版本，改选更原始且彩色的 Poly Haven 材质）、`retina.png`/`skin.png`（CC0/PD 但为医疗/人体组织图，且对色彩/纹理任务非必要）。

### 3.2 `polyhaven`：Poly Haven 1K diffuse PNG 纹理（已选 2 个）

- **一手来源与许可**：许可页 <https://polyhaven.com/license> 明确写明所有资产（HDRI、纹理、3D 模型）均为 **CC0**，可商用、免署名、可再分发；公共 API 条款 <https://github.com/Poly-Haven/Public-API/blob/master/ToS.md> 说明 CC0 资产本身无署名要求，仅在实时 API 服务调用时要求标识来源与独立 user-agent（本次已使用独立研究 user-agent，未抓取全站）。资产页：<https://polyhaven.com/a/brick_wall_001>、<https://polyhaven.com/a/cobblestone_floor_02>。
- **版本与署名**（API 快照 2026-12-26）：
  - `brick_wall_001`：Brick Wall 001；作者 Rob Tuytel（Processing）、Dimitrios Savva（Photography）；发布日期 2021-03-13；`files_hash=fd60577b22b011e4f5ae6ac5b2ffddd8dacf9b3d`，`img_version=99965586`。
  - `cobblestone_floor_02`：Cobblestone Floor 02；作者 Rob Tuytel；发布日期 2018-06-18；`files_hash=a90c0a7eb5cb36d3366d3bf4362f8cbce3f85c3c`，`img_version=384f374d`。
- **格式/位深**：下载的是 1K Diffuse PNG（直接 PNG 单文件，非 ZIP）：`brick_wall_001_diffuse_1k.png` 为 1024×1024、8-bit RGB、非交错；`cobblestone_floor_02_diff_1k.png` 为 1024×1024、16-bit RGB、非交错；两者离线 MD5 均与 API `files/<id>` 返回的 `1k` Diffuse PNG MD5 完全一致。详细字节/SHA256 见 §4。
- **改编/商用/再分发**：CC0 1.0，允许复制、修改、商用、再分发，无强制署名；推荐但非必须标注 Poly Haven 与作者。不得暗示 Poly Haven 背书；如后续把实时 API 嵌入服务，另遵守 API 条款（本次仅下载 2 个文件，不涉及嵌入）。
- **参考意义**：已渲染/烘焙的高频 PBR diffuse 材质图，含强纹理、裂缝、砖缝/砂浆、较多彩色边界与低饱和石块；同时提供 8-bit 与 16-bit RGB 样本，适合纹理保持、锐化/降噪、色度噪声、色度子采样与 16-bit 管线自检。
- **适用与不可证明**：属于 diffuse/albedo 贴图（部分已做去光/调色/烘焙/裁剪等处理），不是相机原始场景辐亮度；无传感器噪声、CFA、镜头 PSF、色差或光照/白平衡真值，不能证明真实 ISP/相机色彩准确度；源文件含 ICC/元数据（如 sRGB profile），本次未做色彩管理转换，仅按原始像素字节解码验证。
- **未选的同源纹理**：`large_grey_tiles`（1K PNG 6,168,518 字节）、`wood_table_001`（5,293,264 字节）、`painted_plaster_wall`（5,617,058 字节）等未下载以控制小样体积与重复度；需要时可按同样方法追加并登记 SHA256。

### 3.3 `ambientcg`：ambientCG 材质/照片纹理（候选，未下载）

- **一手来源与许可**：<https://ambientcg.com/license> → <https://docs.ambientcg.com/license/>；所有 ambientCG 资产（含可下载资产文件与各资产预览 render）均为 **CC0 1.0 Universal**，可复制、修改、分发、商用、把原始文件放进项目，无需许可；可署名为 `Created using <asset name> from ambientCG.com, licensed under the Creative Commons CC0 1.0 Universal License.`（非强制）。
- **版本**：无全站固定版本号；许可页/文档核对日期 2026-12-26；资产按 ID/分辨率/格式提供 ZIP 下载（API v2 示例显示 `Facade021A_1K-JPG.zip` 等，具体资产的位深/格式需下载时逐项核验）。本次未下载，未记录本地 SHA256。
- **格式/位深**：按资产提供 PBR Material、Photo Texture (Plain)、Atlas、Decal、HDRI 等类型；下载为按分辨率/格式打包的 ZIP；本次未核验具体文件像素格式与位深。
- **改编/商用/再分发**：CC0，商用/改编/再分发均允许，署名可选；不得暗示 ambientCG 背书。
- **适用与不可证明**：可作为 Poly Haven 之外的第二个 CC0 高频纹理/彩色图来源，适合材质与去噪/锐化测试；制作方法包含程序化、摄影测量、Plain Photo 等（不同资产真实性与处理不同），不能把程序化材质当真实摄影；无相机/ISP 真值，未下载无法给出具体 SHA256/位深/场景标签。
- **决策**：候选保留，本次小样未选；Poly Haven 已覆盖 8/16-bit 材质与体积需求。

### 3.4 `testimages`：TESTIMAGES（候选，因非商用不下载）

- **一手来源与许可**：官网 <https://testimages.org/>、COLOR 说明 <https://testimages.org/color/>、许可页 <https://testimages.org/license/>、下载入口 <https://sourceforge.net/projects/testimages/files/>；许可为 **Creative Commons Attribution-NonCommercial-ShareAlike 4.0 Unported（CC BY-NC-SA 4.0）** <https://creativecommons.org/licenses/by-nc-sa/4.0/>。版权归 Nicola Asuni；需署名、非商业用途、改编后相同方式共享，并引用 Asuni & Giachetti 论文（Journal of Graphics Tools 2015, DOI 10.1080/2165347X.2015.1024298；STAG 2014）。
- **版本与格式/位深**：COLOR 子集为按 114 种分辨率生成的 7 类合成彩色测试图（`color_bars_CMYKWRGB` 及 100IRE/75IRE/gradient、`color_rainbow`、`color_rainbow_gradient`、`color_SMPTE_RP_219_2002`），同时提供 **8bpp 与 16bpp、3 通道 RGB、PNG（OptiPNG 优化，无损）**；SAMPLING/SAMPLING_PATTERNS 已更新为 2400 像素起始分辨率，并含灰度版本。本次未下载，无本地 SHA256。
- **参考意义**：合成彩条/彩虹/SMPTE 色块与渐变、精确像素值、多分辨率与 8/16-bit 覆盖，适合色度/饱和度/位深/显示映射与重采样算法自检；确定性强，可重复。
- **改编/商用/再分发**：允许改编与再分发但仅限非商业，必须署名、标注变更并相同方式共享；不能进入商用数据管线或作为商用再分发素材。
- **适用与不可证明**：只适合合成色彩测试，不含真实纹理/噪声/镜头/CFA/ISP 输出；不能推断真实画质，也不能把其“免费”误解为可商用。**未下载（许可不符合小样“允许商用”条件）**。

### 3.5 `live`：LIVE Image Quality Assessment Database Release 2（候选，未下载）

- **一手来源与条款**：数据集页 <https://live.ece.utexas.edu/research/quality/subjective.htm>；版权声明 <https://www.live.ece.utexas.edu/research/Quality/copyright2.htm>。声明授予为任何目的使用、复制、修改、分发数据库（图像、结果、源文件与文档）的许可，但要求完整版权声明出现在副本中，并在研究发表中致谢 LIVE、CPS 与 UT Austin，且引用 Sheikh 等 2006、Wang 等 2004 与 Release 2 引用条目。
- **重要限制**：版权声明特别指出 9 张输入图来自 Visual Delights Inc. 的 “Austin and Vicinity” CD（`coinsinfountain.bmp`、`dancers.bmp`、`flowersonih35.bmp`、`studentsculpture.bmp`、`carnivaldolls.bmp`、`cemetry.bmp`、`manfishing.bmp`、`churchandcapitol.bmp`、`building2.bmp`），这些图及其失真版本**未经 Visual Delights 事先许可不得在该数据库范围外使用**；其余图来自公网 Kodak PhotoCD 图像。Release 2 下载页要求填写表单获取密码，且需同意版权声明（本次未填表/未下载）。
- **版本与格式/位深**：Release 2（含 DMOS；页面列出 JPEG、JPEG2000、Gaussian blur、white noise、JPEG2000 bit errors 等失真类型，Release 1 另含 JPEG2000/JPEG 子集）；具体文件格式、位深、分辨率与完整文件清单未在本次下载核验（页面注明以发布包 `readme.txt` 为准）。
- **参考意义**：经典全参考 IQA 与主观 DMOS 参考，适合验证 PSNR/SSIM/感知指标与人类评分的一致性；失真类型覆盖压缩、模糊、噪声。
- **改编/商用/再分发**：无法统称“全部可商用/可任意再分发”：数据库整体许可较宽松，但 Visual Delights 子集有额外范围限制；再分发须保留完整版权声明与致谢，并逐图确认权利。
- **适用与不可证明**：无色彩靶标或彩边真值；图像内容/来源混合且下载有门槛；不能替代真实 ISP 同源输出或设备闭环；**未下载**。

### 3.6 `tid2013`：TID2013 v1.0（候选，未下载）

- **一手来源**：<https://www.ponomarenko.info/tid2013.htm>；下载包 `tid2013.rar`（约 913 MB）<https://www.ponomarenko.info/tid2013/tid2013.rar>；作者 Ponomarenko 等，页面要求发表结果时引用指定论文（Signal Processing: Image Communication 2015 等）。
- **许可状况**：官方页面本身**没有明确写出开放许可或商用/再分发条款**，仅说明用途与引用要求；上游参考图裁剪自 **Kodak Lossless True Color Image Suite**（<http://r0k.us/graphics/kodak/>），需另行核对 Kodak 条款。第三方聚合镜像 **UPIQ**（DOI <https://doi.org/10.17863/CAM.68372>，Cambridge 条目 <https://www.repository.cam.ac.uk/items/c2d00e29-07b5-4b67-bcfc-80893b17fa53>）标注条目许可为 **CC BY 4.0**，但注明 “Except where otherwise noted”，不能自动覆盖 TID2013 原站/Kodak 上游权利。
- **版本与格式/位深**：TID2013 version 1.0（页面最后更新 2015-03-23）；25 张参考图 + 3000 张失真图（25 × 24 类失真 × 5 级），**BMP 无压缩**（页面声明），`mos.txt` 提供 MOS（971 位观察者）；位深与具体分辨率未在本次核验（未下载）。
- **参考意义**：全参考图像质量评价 + MOS；24 类失真包括颜色噪声、饱和度变化、颜色量化抖动、**色差（chromatic aberrations，第 23 类）**、模糊、JPEG/JPEG2000、稀疏采样等，与色彩/彩边/锐化/噪声主题高度相关；但完整包体积大。
- **改编/商用/再分发**：许可未明确；若用于商用或再分发，须先确认官方条款及 Kodak 上游限制；不建议直接纳入可商用小样。
- **适用与不可证明**：可作外部指标校验与失真类型参考；没有原始 RAW/ISP 过程，不能证明真实 ISP 或镜头色差来源；**未下载**，无本地 SHA256/像素验证。

### 3.7 `kadid10k`：KADID-10k（候选，未下载）

- **一手来源**：<https://database.mmsp-kn.de/kadid-10k-database.html>；下载 `kadid10k.zip`（约 3.1 GB）<https://datasets.vqa.mmsp-kn.de/archives/kadid10k.zip>；原始评分数据 CSV（约 68.5 MB）<https://datasets.vqa.mmsp-kn.de/archives/kadid10k_raw_data.csv>；作者 Lin、Hosu、Saupe；要求引用 QoMEX 2019 论文（标题 `KADID-10k: A Large-scale Artificially Distorted IQA Database`）及 DeepFL-IQA 论文。
- **许可状况**：页面仅写 “KADID-10k is freely available to the research community.” 并要求引用；页面文本中没有明确的开放许可、商用许可或再分发许可条款。应按“研究免费、许可未核实/未授予商用”处理；81 张 pristine 参考图的原始版权与来源未在页面逐图说明，也需另行核对。
- **版本与格式/位深**：81 张参考图 + 10,125 张失真图（25 类失真 × 5 级），页面说明全部保存为 **PNG**；`dmos.csv` 含 DMOS（范围 1–5，高值更佳）与方差；每图 30 个 DCR 众包评分。具体位深/分辨率未在本次核验（未下载）。
- **失真类型**：包括模糊、镜头/运动模糊、颜色扩散、颜色偏移、颜色量化抖动、颜色饱和度 1/2、JPEG/JPEG2000、白/色/脉冲/乘性噪声、像素化、量化、颜色块、高锐化、对比度变化等，覆盖色彩与锐化主题。
- **参考意义**：大规模人工失真 + 主观 DMOS，适合校准全参考指标、比较颜色/锐化失真敏感度；但只适合研究用途且有许可不确定性。
- **改编/商用/再分发**：未获明确许可；不能默认可商用或再分发。
- **适用与不可证明**：失真由算法合成，不等于真实 ISP 或相机缺陷；无设备/RAW 真值；**未下载**。

### 3.8 `dtd`：Describable Textures Dataset r1.0.1（候选，未下载）

- **一手来源**：<https://www.robots.ox.ac.uk/~vgg/data/dtd/>；数据集 `dtd-r1.0.1.tar.gz`（625 MB）；论文 Cimpoi 等 “Describing Textures in the Wild”（CVPR 2014）。
- **许可状况**：页面仅称 “This data is made available to the computer vision community for research purposes.” 未给出开放许可或商用/再分发许可；图像由 Google 与 Flickr 检索收集，第三方的逐图版权/许可未核实；不能把 VGG 网站可下载等同于可商用。
- **版本与格式/位深**：r1.0.1；5,640 张图像、47 个纹理类别、每类 120 张，图像边长 300–640，带 key/joint attribute 标注与 train/val/test 划分；具体图像编码格式/位深未在本次核验（未下载；归档为 tar.gz）。
- **参考意义**：真实场景中的纹理图与人类感知属性标签（47 类及联合属性），适合纹理描述、去噪/锐化/材质保持评测；不含主观质量分数（非 IQA MOS 库）。
- **改编/商用/再分发**：仅研究用途；商用/再分发/改编许可未明确，逐图版权未核实，不纳入小样。
- **适用与不可证明**：不能当作色彩标定数据或真实 ISP 真值；图源与许可链条不完整；**未下载**。

### 3.9 `div2k`：DIV2K（候选，未下载）

- **一手来源**：<https://data.vision.ee.ethz.ch/cvl/DIV2K/>；论文 Agustsson & Timofte NTIRE 2017 等；1000 张 2K 图像（800 train、100 valid、100 test），高分辨率训练/验证 zip 可从页面获取。
- **许可状况**：页面明确写明 “this dataset is made available for academic research purpose only. All the images are collected from the Internet, and the copyright belongs to the original owners.” 需引用论文，且原作者可要求移除；不是可商用/可再分发开放许可。
- **格式/位深**：页面说明为 RGB PNG，2K 高分辨率；具体位深/颜色配置未在本次核验（未下载）。
- **参考意义**：高分辨率自然摄影内容多样性好，适合锐化、超分、纹理细节与色彩测试的候选；但无主观质量标签，且许可限于学术研究、版权归原 owners。
- **改编/商用/再分发**：仅学术研究；商用/再分发需自行获得原 owners 许可，不作为开放小样。
- **适用与不可证明**：不能证明真实 ISP 或传感器表现；**未下载**。

### 3.10 `wikimedia-cc`：Wikimedia Commons 色彩靶标文件（已选 ColorChecker Passport PNG）

- **一手来源**：Wikimedia Commons 文件页；元数据于 2026-12-26 通过 Commons API 核对。代表文件：
  - `File:Gretag-Macbeth_ColorChecker.jpg`：<https://commons.wikimedia.org/wiki/File:Gretag-Macbeth_ColorChecker.jpg>；作者 Richard F. Lyon；**Public domain（PD-self）**；538×439、JPEG（有损）、156,793 字节；真实拍摄的 ColorChecker 肖像场景，无署名要求，可改编/商用。
  - `File:PHB02220 – Color checker – Rostock Arches (Greg Zaal via Poly Haven).tif`：<https://commons.wikimedia.org/wiki/File:PHB02220_%E2%80%93_Color_checker_%E2%80%93_Rostock_Arches_(Greg_Zaal_via_Poly_Haven).tif>；作者 Greg Zaal via Poly Haven；**CC0**；9592×6368 TIFF、366,495,458 字节（约 349.5 MiB）；真实场景中的 ColorChecker 校准照片，源自 <https://polyhaven.com/a/rostock_arches>；因单文件体积过大未下载，位深未核验。
  - `File:Color Checker.svg`：<https://commons.wikimedia.org/wiki/File:Color_Checker.svg>；作者 Glrx；**CC0**；512×354 SVG 矢量合成 ColorChecker 靶标（1,782 字节）；非栅格照片，本次未下载/未栅格化。
  - `File:ColorChecker_Passport.png`：<https://commons.wikimedia.org/wiki/File:ColorChecker_Passport.png>；作者 Cole Bryant（Own work）；**CC BY-SA 4.0** <https://creativecommons.org/licenses/by-sa/4.0/>；1104×880、8-bit RGB PNG（无损，1,379,404 字节）；真实 X-Rite ColorChecker Passport 产品照片（Commons 说明：EOS 20D，ISO1600、f/2.8、1/30s），画面含 24 色块、灰/白平衡块、标尺与“x-rite / colorchecker”文字；**本次已下载**作为本地色彩靶标（见 §4）。改编/商用须署名、附许可链接、注明变更并相同方式共享（建议署名：`Cole Bryant, CC BY-SA 4.0, via Wikimedia Commons`）。
- **参考意义**：ColorChecker 24 色块与灰阶可用于白平衡/CCM/色差/饱和度测试；同时提供高饱和与低饱和色块边界、灰阶、标尺线条与品牌文字；矢量/合成靶标可无损缩放生成；真实靶标照片含未知光照、镜头与拍摄处理。
- **改编/商用/再分发**：逐文件不同：PD/CC0 文件可商用/改编/再分发（无强制署名）；本次选用的 CC BY-SA 4.0 PNG 允许商用/改编，但必须署名（Cole Bryant，via Wikimedia Commons）、附许可链接、注明是否修改，并以相同方式共享改编作品；ColorChecker 名称/外观可能涉及 X-Rite/Munsell/Calibrite 商标，图片版权许可不等于商标或产品背书许可。
- **适用与不可证明**：没有随图提供标准色度值/光谱真值；真实照片不是色度计标定，不能证明相机/ISP 色准；TIFF 超大、JPEG 有损、SVG 非栅格，均未下载；Passport PNG 已下载但具有 share-alike 义务、未知光照/相机设置（高 ISO、浅景深/虚化背景）。其余未下载文件的位深/像素格式未做本地核验。

### 3.11 `babelcolor`：BabelColor ColorChecker 数据与合成图像（候选，需许可，不下载）

- **一手来源**：<https://babelcolor.com/colorchecker.htm> 与 <https://babelcolor.com/colorchecker-2.htm>；提供 30 张图表平均光谱/RGB 数据（2014 年 11 月前配方）、X-Rite/GretagMacbeth L*a*b* D50 参考数据（含 2014 年 11 月后新配方）、CGATS/CxF/Excel 文件及 8/16-bit TIFF/BMP/PNG 合成 ColorChecker 图像；页面还讨论图表老化与不同型号差异。
- **许可状况**：法律信息页 <https://babelcolor.com/legal_information.htm>（2025-01-01 更新）禁止未经书面许可复制/再分发站点内容、复制软件或创建衍生作品；第三方 `colour-science` 仓库仅注明 “BabelColor ColorChecker data: Copyright (C) 2004-2012 Danny Pascale (www.babelcolor.com); used by permission.”（提交 <https://github.com/colour-science/colour/commit/c15fe8b8e603192a0e790672f5caa37b41316ef3>），说明是**个案许可**而非开放许可。ColorChecker 为 X-Rite/Munsell 商标。
- **格式/位深**：合成图像为 8/16-bit TIFF/BMP/PNG（页面说明），数据表为 Excel/CGATS/CxF；本次未下载，未做 SHA256/像素验证。
- **参考意义**：ColorChecker 测量平均与参考色度数据是常见色彩校准/CCM 对照源，具有明确的配方版本（2014-11 前后）差异说明；适合需要标准色块数值参考的项目（若获得许可）。
- **改编/商用/再分发**：需 BabelColor/权利人书面许可；不能因公开可下载就视为可再分发或可商用；不能纳入开放小样。
- **适用与不可证明**：合成图不是真实拍摄，不包含光照/传感器非均匀性；数值需对应正确配方版本；**未下载**。

### 3.12 `upiq`：UPIQ 统一光度图像质量数据集（候选，未下载）

- **一手来源**：<https://doi.org/10.17863/CAM.68372>；Cambridge 条目 <https://www.repository.cam.ac.uk/items/c2d00e29-07b5-4b67-bcfc-80893b17fa53>；`upiq_dataset.zip` 2.35 GB；包含 84 张参考图与 4159 张失真图，聚合 TID2013（SDR）、LIVE（SDR）与两个 HDR 数据集，并提供统一尺度质量分数与绝对光度/色度单位（显示发射光）；作者 Mikhailiuk 等。
- **许可状况**：条目标注 “Except where otherwise noted, this item's license is described as Attribution 4.0 International (CC BY 4.0)”；但数据包含 TID2013/LIVE 上游图像，LIVE 的 Visual Delights 限制与 TID2013/Kodak 上游条款可能继续适用，商用/再分发前须逐项确认。
- **格式/位深**：ZIP 数据集（2.35 GB），具体图像格式/位深/分辨率未在本次核验（未下载）；页面说明含 README 与绝对光度/色度数值。
- **参考意义**：统一主观质量尺度 + HDR 光度数据，可用于跨数据集 IQA 指标校准；但对色彩/纹理/锐化/失真调研而言体积大、且包含 HDR 数据，无单独色彩靶标。
- **适用与不可证明**：不能替代真实 ISP 同源数据；不提供本地样本 SHA256/像素格式验证（未下载）；**未下载**。

## 4. 已下载本地小样与校验元数据

所有文件保存在已忽略目录 `build/external/color/`，**不提交到 Git**。文件未改名（保留上游文件名）并按来源分目录；仅供本地只读核验。下载/验证时间：2026-12-26。

### 4.1 实际像素格式、大小与 SHA256

| 本地相对路径 | 字节数 | 宽×高 | 位深 | PNG 色彩类型/通道 | 交错 | ffprobe `pix_fmt` | 本地 SHA256 |
|---|---:|---:|---:|---|---|---|---|
| `build/external/color/skimage-v0.26.0/astronaut.png` | 791,555 | 512×512 | 8 | color type 2 / RGB / 3 通道 | 非交错 | `rgb24` | `88431cd9653ccd539741b555fb0a46b61558b301d4110412b5bc28b5e3ea6cb5` |
| `build/external/color/skimage-v0.26.0/chelsea.png` | 240,512 | 451×300 | 8 | color type 2 / RGB / 3 通道 | 非交错 | `rgb24` | `596aa1e7cb875eb79f437e310381d26b338a81c2da23439704a73c4651e8c4bb` |
| `build/external/color/skimage-v0.26.0/coffee.png` | 466,706 | 600×400 | 8 | color type 2 / RGB / 3 通道 | 非交错 | `rgb24` | `cc02f8ca188b167c775a7101b5d767d1e71792cf762c33d6fa15a4599b5a8de7` |
| `build/external/color/skimage-v0.26.0/text.png` | 42,704 | 448×172 | 8 | color type 0 / 灰度 / 1 通道 | 非交错 | `gray` | `bd84aa3a6e3c9887850d45d606c96b2e59433fbef50338570b63c319e668e6d1` |
| `build/external/color/wikimedia/ColorChecker_Passport.png` | 1,379,404 | 1104×880 | 8 | color type 2 / RGB / 3 通道 | 非交错 | `rgb24` | `8205f4dee9a461a01f503b82b5530fea734a12762156c7cc9f0b235470738329` |
| `build/external/color/polyhaven/brick_wall_001/brick_wall_001_diffuse_1k.png` | 1,782,607 | 1024×1024 | 8 | color type 2 / RGB / 3 通道 | 非交错 | `rgb24` | `903f042853052b3b4dcbf9a511d688b77983f5af641a3effbb2e130d159daed0` |
| `build/external/color/polyhaven/cobblestone_floor_02/cobblestone_floor_02_diff_1k.png` | 5,598,931 | 1024×1024 | 16 | color type 2 / RGB / 3 通道 | 非交错 | `rgb48be` | `464775bce7f54d24831ceb2d3521732cd91bd6ec08b6715bb1624a68ebe3c2a4` |

**合计：7 个文件，10,302,419 字节 = 9.8252 MiB。**

### 4.2 来源、上游校验、许可与场景角色

| 本地文件 | 上游来源 URL（固定版本/文件） | 上游校验与匹配结果 | 许可与署名 | 场景/覆盖角色 |
|---|---|---|---|---|
| `skimage-v0.26.0/astronaut.png` | <https://raw.githubusercontent.com/scikit-image/scikit-image/v0.26.0/src/skimage/data/astronaut.png> | GitHub blob SHA1 `834cda0012478c5edc8d43bade96d315dedeaab4` = 本地 `git hash-object`；大小 791,555 一致 | Public domain（NASA；scikit-image 注明 no known copyright restrictions）；无强制署名 | 真实官方 NASA 照片：平滑面部/金色面罩、美国国旗与任务徽章的高对比彩边、高光反射；覆盖平滑区与彩边 |
| `skimage-v0.26.0/chelsea.png` | <https://raw.githubusercontent.com/scikit-image/scikit-image/v0.26.0/src/skimage/data/chelsea.png> | Git blob SHA1 `fae212d2befa8926f05d7cf06c799f06b81545ab` = 本地；大小 240,512 一致 | CC0，Stefan van der Walt；无强制署名 | 真实猫摄影：毛发高频纹理、眼睛/背景平滑区、斜向边缘；覆盖纹理与平滑区 |
| `skimage-v0.26.0/coffee.png` | <https://raw.githubusercontent.com/scikit-image/scikit-image/v0.26.0/src/skimage/data/coffee.png> | Git blob SHA1 `f8350bf7e6e22734667f8c86fd230a741370fbcb` = 本地；大小 466,706 一致 | CC0，Rachel Michetti（Pikolo Espresso Bar 提供）；无强制署名 | 真实静物摄影：白瓷杯平滑高光、红棕杯盘高饱和色块边界、木纹材质、金属勺高光；覆盖平滑区、材质与彩边 |
| `skimage-v0.26.0/text.png` | <https://raw.githubusercontent.com/scikit-image/scikit-image/v0.26.0/src/skimage/data/text.png>；上游 <https://en.wikipedia.org/wiki/File:Corner.png> | Git blob SHA1 `9f6726afc3d4ba1e3cd7726db5ff10198d1a9d8c` = 本地；大小 42,704 一致 | Public domain（Wikipedia `File:Corner.png`，作者 Retardo）；scikit-image 裁剪/灰度处理；无强制署名 | 真实手写数学/文字与横线、倾斜笔画、背景亮度不均；覆盖文字与锐度 |
| `wikimedia/ColorChecker_Passport.png` | <https://upload.wikimedia.org/wikipedia/commons/2/21/ColorChecker_Passport.png>；文件页 <https://commons.wikimedia.org/wiki/File:ColorChecker_Passport.png> | Commons API SHA1 `e90346a3d3ae65cee38ebb1b285bec30ecab6953` = 本地 SHA1；大小 1,379,404 一致 | CC BY-SA 4.0，Cole Bryant（Own work，via Wikimedia Commons）；须署名、注明变更、相同方式共享 | 真实 ColorChecker Passport 色彩靶标照片：24 色块、灰/白平衡块、标尺与品牌文字、浅景深虚化背景；覆盖色彩靶标、文字与颜色边界 |
| `polyhaven/brick_wall_001/brick_wall_001_diffuse_1k.png` | <https://dl.polyhaven.org/file/ph-assets/Textures/png/1k/brick_wall_001/brick_wall_001_diffuse_1k.png>；资产页 <https://polyhaven.com/a/brick_wall_001> | Poly Haven API `files/brick_wall_001` 的 1k Diffuse PNG MD5 `0fb8052e42bd6bc7141b28c481437a8b` = 本地 MD5；大小 1,782,607 一致 | CC0，Poly Haven；Rob Tuytel（Processing）、Dimitrios Savva（Photography）；无强制署名 | 已渲染/烘焙高频材质贴图：红砖、灰缝、裂纹、烟熏色块与彩色边界；覆盖材质、高频纹理与彩边；8-bit RGB |
| `polyhaven/cobblestone_floor_02/cobblestone_floor_02_diff_1k.png` | <https://dl.polyhaven.org/file/ph-assets/Textures/png/1k/cobblestone_floor_02/cobblestone_floor_02_diff_1k.png>；资产页 <https://polyhaven.com/a/cobblestone_floor_02> | API `files/cobblestone_floor_02` 的 1k Diffuse PNG MD5 `314ab83e1e99bb75b2e82bdf329bc1aa` = 本地 MD5；大小 5,598,931 一致 | CC0，Poly Haven；Rob Tuytel；无强制署名 | 已渲染/烘焙高频材质贴图：灰褐石块、浅灰砂浆、细裂纹与粗糙表面；覆盖材质与 16-bit RGB 管线 |

### 4.3 验证方法与隐私检查

- **实际格式核验**：逐个读取 PNG 签名与 `IHDR`（宽、高、位深、色彩类型、压缩/滤波/交错），解析全部 PNG 块至 `IEND`；再用系统 `file` 与 `ffprobe` 交叉核验；最后用 `ffmpeg -v error -i <file> -f null -` 对每个文件做完整解码，7/7 退出码 0。上表列出的宽高/位深/色彩类型/`pix_fmt` 均来自实际文件，而非仅采信上游描述。
- **完整性核验**：计算每个文件字节数与本地 SHA256（见 §4.1）；scikit-image 4 个文件用 `git hash-object` 计算 Git blob SHA1，与 GitHub `v0.26.0` 条目 blob SHA1 全部一致且大小一致；Poly Haven 2 个文件 MD5 与 API 返回 MD5 全部一致且大小一致；Wikimedia 1 个文件 SHA1 与 Commons API 返回值全部一致且大小一致。上游未提供 SHA256 时，表中的 `upstream_checksum` 明确标为 Git blob SHA1、MD5 或 SHA1，不冒充上游 SHA256。
- **隐私/元数据检查**：检查 PNG 文本/EXIF/XMP 块；未发现 GPS 坐标、私人邮箱、住址或敏感个人信息。`chelsea.png` 的 3,122 字节 XMP 仅含相机型号、曝光/焦距、软件等拍摄参数；`astronaut.png` 仅含 Photoshop 注释；Poly Haven 文件含日期/ICC/sRGB/软件等制作元数据；`ColorChecker_Passport.png` 仅含 gAMA/cHRM/bKGD/pHYs 等色彩/分辨率块，无文本/EXIF/XMP 隐私块；`text.png` 与 `coffee.png` 无文本隐私块。保留原始文件内嵌 ICC/元数据未改动；“无敏感隐私”结论针对文件内容与元数据检查，不构成肖像/商标法律意见（`astronaut.png` 为 NASA 公开官方人物照片，形象/背书权未评估；`ColorChecker_Passport.png` 含 X-Rite/ColorChecker 商标文字，商标/背书权未评估）。
- **下载边界**：只通过 HTTPS 直接获取上述 7 个图片文件；未下载或运行任何来自外部的可执行程序/脚本，未安装软件，未填写表单或绕过登录；验证只使用现有 `file`、`ffprobe`、`ffmpeg` 与 Python 标准库；未修改仓库程序、指标、测试或构建脚本。

### 4.4 覆盖矩阵与“不可证明”边界

| 需求维度 | 对应本地小样 | 说明 |
|---|---|---|
| 平滑区 | `astronaut` 面部/面罩、`chelsea` 眼睛/背景、`coffee` 白瓷高光、`cobblestone` 石块面、`ColorChecker_Passport` 虚化背景 | 含低纹理渐变和镜面高光，适合色带/噪声/平滑度测试 |
| 文字 | `text.png`（448×172 灰度）；`ColorChecker_Passport.png` 含标尺刻度与品牌文字 | 手写数学/文字与横线，倾斜且背景不均；Passport 的小字/标尺可作为彩色画面中的细文字补充 |
| 材质/高频纹理 | `brick_wall_001`、`cobblestone_floor_02`、`chelsea` 毛发、`coffee` 木纹 | 8-bit 与 16-bit 材质；含裂纹/砂浆/粗糙表面 |
| 彩边/颜色边界 | `astronaut` 国旗/徽章、`coffee` 红棕/白/金属边界、`brick_wall_001` 彩色砖缝、`ColorChecker_Passport` 彩色色块边界 | “彩边”素材用于后续**受控派生**色边/横向色差/色度子采样失真；原图不含已测镜头色差真值 |
| 色彩靶标 | `ColorChecker_Passport.png`（CC BY-SA 4.0 真实 ColorChecker Passport 照片） | 含 24 色块+灰/白平衡块；无随图 L*a*b*/光谱参考值，未知光照/相机处理，需署名与相同方式共享；其他物理/矢量靶标见 §3.10、§3.11，因体积/格式/许可未下载 |
| 位深覆盖 | 5×8-bit RGB、1×8-bit 灰度、1×16-bit RGB | 全部无损 PNG；无 10/12-bit、浮点、RAW/Bayer 或场景线性光 |
| 主观评价标签 | 无本地标签；TID2013/LIVE/KADID-10k/UPIQ 见 §3 | 本地小样不含 MOS/DMOS；使用外部分数库前须接受各自条款 |
| 受控失真真值 | 无 | 小样是干净源图，后续失真需自行生成并记录参数；不声称真实 ISP/传感器真值 |

**不能证明 / 未验证项（明确汇总）**：

1. 本调研没有真实 RAW/Bayer、ISP 中间输出、设备日志或同源 OFF/ON 输出；不能据此证明真实 ISP 色彩、纹理、锐化、失真或主观画质改善。
2. 本地小样是公开无损 PNG 容器与已验证像素格式，但上游可能做过缩放、裁剪、透视、灰度化、去光/烘焙或 ICC 处理；不是相机原始线性数据；“真实场景”只表示内容源自真实摄影/材质，不等于未经处理的传感器原图。
3. 各数据许可与法律条款按 2026-12-26 可访问的第一方页面/元数据记录，不构成法律意见；上游条款可能变化，部分候选集（DTD、DIV2K、KADID-10k、TID2013 的 Kodak 参考图、LIVE 的 Visual Delights 输入图、BabelColor）无法从公开页面单独证明全部图像的可商用/可再分发链。
4. `ColorChecker_Passport.png` 为 CC BY-SA 4.0：商用与改编允许，但再分发/改编须署名 Cole Bryant、附许可链接、注明变更并以相同方式共享；画面是产品照片，无逐色块色度/光谱真值、未知光照与高 ISO 拍摄条件，X-Rite/ColorChecker 商标与产品外观权未评估。`color.png` 曾作为候选但未纳入：其 docstring/文档没有明确数据许可（CC0 说明属于 `human_mitosis`）。
5. `text.png` 为 Wikipedia `Corner.png` 的裁剪/灰度派生版本；`astronaut.png` 的 NASA 公共领域说明按 scikit-image docstring 与 NASA 图源记录，但 NASA 标识、人物形象/背书/商标权未单独评估。
6. 本次未对 TID2013、LIVE、KADID-10k、DTD、DIV2K、BabelColor、ambientCG、Wikimedia 的 TIFF/JPEG/SVG 等未下载候选做实际文件级 SHA256/像素/体积验证；它们的格式/位深仅记录为来源页面或元数据所述，未下载项在 CSV 中保持空白校验字段。
7. 对小样未验证显示器渲染/ICC 色彩管理效果，也未建立任何受控失真及质量阈值；后续若派生失真或做画质判读，应单独记录脚本外参数、位深处理与许可归属，避免把派生结果当原图真值。

## 5. 复现与访问

- 本地样张位于已忽略目录 `build/external/color/`（包含 `skimage-v0.26.0/`、`polyhaven/` 与 `wikimedia/` 三个子目录）。该目录不随仓库分发；需要时按 §4.2 URL 与 SHA256 重新获取核对。
- 本地校验可复现：`Get-FileHash -Algorithm SHA256`（或 `sha256sum`）、PNG `IHDR` 解析、`ffprobe`、`ffmpeg -v error -i <file> -f null -`，以及 scikit-image 的 `git hash-object` / Poly Haven 的 MD5 对比。
- 仓库公开内容仅包含本文件与 [`datasets/catalog/color.csv`](../../datasets/catalog/color.csv) 两份资料/校验元数据；媒体、个人路径与中间数据不入库，未修改产品程序、指标或构建脚本。
