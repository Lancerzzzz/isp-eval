# 外部数据集统一索引与本地核验小样（噪声 / 色彩 / HDR / 运动）

> 核对与归档日期：2026-12-26（UTC+08:00）。
> 范围：仅整理外部数据来源、逐文件许可、元数据与本地核验小样；不修改产品程序、指标、评判规则或构建配置，不增加项目运行依赖；本次不再次联网下载媒体；对本地样本只核验哈希，不看图、不调参。
> 入库边界：仅 `docs/datasets/` 与 `datasets/catalog/` 的文档/元数据进入 Git；所有原图、视频、派生预览和独立副本都只保存在已忽略的 `build/external/` 下，**不跟踪、不上传、不公开任何原图或衍生样本**。本地核验副本根目录：`build/external/verified/`（按领域/来源分类，附 `MANIFEST.csv` 相对路径清单与 `LICENSE_AND_SOURCE.md` 授权说明）。

## 1. 四份分域文档与统一清单

| 领域 | 分域文档 | 分域候选/元数据目录 | 本地实取小样（已核验哈希） | 字节 / MiB |
|---|---|---|---:|---:|
| 噪声与低光 | [`noise.md`](noise.md) | [`noise.csv`](../../datasets/catalog/noise.csv) | 6 个文件（NIND 3 场景 × 2 ISO） | 50,927,997 / 48.57 |
| 色彩、纹理与锐化 | [`color.md`](color.md) | [`color.csv`](../../datasets/catalog/color.csv) | 7 个文件（skimage 4、Poly Haven 2、Wikimedia 1） | 10,302,419 / 9.83 |
| 逆光、HDR、去雾与夜景 | [`hdr.md`](hdr.md) | [`hdr.csv`](../../datasets/catalog/hdr.csv) | 3 个文件（Poly Haven 3 个 HDRI） | 18,206,920 / 17.36 |
| 运动、拖影与时序 | [`motion.md`](motion.md) | [`motion.csv`](../../datasets/catalog/motion.csv) | 5 个文件（UVG-VCM 2、Xiph/TUM 3） | 78,797,050 / 75.15 |
| **合计** | 4 份文档 | [`samples.csv`](../../datasets/catalog/samples.csv)（统一逐文件清单） | **21 个文件** | **158,234,386 / 150.90** |

**计数口径（避免把多条记录说成独立数据集数）**：

- 已实取并按哈希核验的是 **21 个文件**，来自 **18 个独立场景/资产**（NIND 3 个场景；色彩 7 个资产；HDR 3 个 HDRI；运动 5 个序列）和 **6 个上游来源集合**（NIND；scikit-image `skimage.data` v0.26.0；Poly Haven；Wikimedia Commons 单文件 `ColorChecker_Passport.png`；UVG-VCM；Xiph Derf/TUM）。若按平台/机构合并（Wikimedia 的 NIND 与 ColorChecker 同平台、Poly Haven 跨色彩与 HDR 两域），机构/平台为 5 个；**不是 21 个独立数据集**。
- 四份分域文档的候选条目数和口径不同且互有交叉（例如 Poly Haven 同时出现在色彩与 HDR，Wikimedia Commons 出现在噪声与色彩，UVG/Xiph 在运动文档内按许可分组；噪声文档含 NIND、RawNIND、RELLISUR、PiLLVD、SID、ELD、DND、Aydin 等候选），**不能把各文档候选数相加当作独立数据集总数**。逐项来源、版本与许可字段以四份分域文档/CSV 和统一 [`samples.csv`](../../datasets/catalog/samples.csv) 为准。

### 1.1 许可分类（来源与实际许可）

| 统一许可分类 | 含义 | 本地实取文件 | 字节 / MiB | 主要义务与边界 |
|---|---|---:|---:|---|
| `cc0_or_public_domain` | CC0 / 公有领域 / No Copyright（来源特定声明） | 14 | 75,171,979 / 71.69 | 可商用、改编、再分发；无强制署名；建议保留来源/许可说明且不暗示背书。NASA、Wikipedia、Xiph Derf、TUM 的 PD/No Copyright 是来源特定声明，不等同于统一 CC0 契约；视频人物/品牌（如 Vidyo）权利未清。 |
| `attribution` | 需署名（CC BY 4.0，无 ShareAlike） | 6 | 81,683,003 / 77.90 | 可商用、改编、再分发；须署名、附许可链接、注明改动；UVG-VCM 另要求引用其论文。 |
| `attribution_sharealike` | 需署名 + 相同方式共享（CC BY-SA 4.0） | 1 | 1,379,404 / 1.32 | 可商用；须署名、附许可链接、注明改动，改编作品须以相同许可共享。 |
| `research_only` | 仅研究/非商用/受限挑战条款 | 0（仅候选） | — | **不纳入本地副本**；候选见各分域文档（如 TESTIMAGES NC、DIV2K、DTD、UVG 4K NC、UVG-VPC/VM/GS MTA、NT-HAZE/NTIRE 挑战、Fairchild、NightOwls、NightCity、DND、ELD、Xiph 受限组等）。 |
| `unclear` | 许可不明确/需许可/仅代码许可 | 0（仅候选） | — | **不纳入本地副本**；如 TID2013、KADID-10k、BabelColor、RESIDE、DAVIS、UVG-CWI-DQPC、Xiph 40 段无显式许可序列、SID（仓库 MIT 仅为代码许可）等；不得以代码许可替代图像数据许可。 |
| **合计** | | **21** | **158,234,386 / 150.90** | 详细逐文件许可、署名、链接与限制见 §2 与 `samples.csv`。 |

> 说明：Aydin Example Datasets 为 CC BY 4.0 但噪声为合成 Poisson+Gaussian，已按“非真实噪声”在噪声文档单列，不纳入本表本地小样；`research_only`/`unclear` 的分类与完整候选见各分域文档，避免重复计数。

## 2. 逐文件实取清单（21 个，均核验哈希）

完整字段（含 `license_category_label`、`source_local_relpath`、`verified_relpath`、`license_url`、`original_url`、`source_page_url`、`upstream_checksum`、`commercial_use`、`adaptation`、`redistribution`、`verification` 等完整列）见 [`datasets/catalog/samples.csv`](../../datasets/catalog/samples.csv)。下表按领域列出每个实取文件的 ID、相对核验路径、许可与链接、原始/来源链接、署名、版本/快照、字节与 SHA256、类型/位深/时长/Range 及用途限制。

### 2.1 噪声与低光（6 个文件，NIND）

| ID / verified 相对路径 | 许可分类 / 许可 / 许可链接 | 原始与来源链接 | 署名 | 版本 / 快照 | 字节 / SHA256 | 类型 / 位深 / 尺寸 / 时长 / Range | 用途限制 |
|---|---|---|---|---|---|---|---|
| **noise-nind-pen-pile-iso100**<br>`build/external/verified/noise/NIND/Pen-pile/NIND_Pen-pile_ISO100.jpg` | CC0 / 公有领域<br>CC0 1.0<br>[许可链接](https://creativecommons.org/publicdomain/zero/1.0/) | [原始](https://upload.wikimedia.org/wikipedia/commons/5/52/NIND_Pen-pile_ISO100.jpg)<br>[来源页](https://commons.wikimedia.org/wiki/File:NIND_Pen-pile_ISO100.jpg) | MB-one (Matti Blume), Natural Image Noise Dataset, CC0 1.0, via Wikimedia Commons (courtesy credit; not required) | Commons page rev 578183866 (2021-08-02); file uploaded 2019-02-10 | 7,099,368<br>`c15919bccfce564ad4a3230c8f6b4a48ff0232002b0a4308b244162f2a5440f3` | JPEG；JPEG SOF0 baseline, 4:4:4, ICC, EXIF；3996×2998；8；single frame (still image)；Range: 无（整文件直取） | Contributor scene; EXIF shows Panasonic DMC-GH1 + Lightroom Classic 8.2 (not darktable/X-T1); page rules require no denoising/sharpening but settings are not independently verifiable from file; base ISO is lower-noise reference, not noise-free GT. Not an ISP switch/OFF-ON pair; base ISO is a lower-noise reference, not noise-free GT; isp_eval accepts only NV12/PPM, not JPEG. |
| **noise-nind-pen-pile-iso3200**<br>`build/external/verified/noise/NIND/Pen-pile/NIND_Pen-pile_ISO3200.jpg` | CC0 / 公有领域<br>CC0 1.0<br>[许可链接](https://creativecommons.org/publicdomain/zero/1.0/) | [原始](https://upload.wikimedia.org/wikipedia/commons/9/9b/NIND_Pen-pile_ISO3200.jpg)<br>[来源页](https://commons.wikimedia.org/wiki/File:NIND_Pen-pile_ISO3200.jpg) | MB-one (Matti Blume), Natural Image Noise Dataset, CC0 1.0, via Wikimedia Commons (courtesy credit; not required) | Commons page rev 578183866 (2021-08-02); file uploaded 2019-02-10 | 11,912,026<br>`0b34595981d1d5a2646b5c5d47836ce4bad623f8064eac3f739c00648a65e321` | JPEG；JPEG SOF0 baseline, 4:4:4, ICC, EXIF；3996×2998；8；single frame (still image)；Range: 无（整文件直取） | Contributor scene; EXIF shows Panasonic DMC-GH1 + Lightroom Classic 8.2 (not darktable/X-T1); page rules require no denoising/sharpening but settings are not independently verifiable from file; base ISO is lower-noise reference, not noise-free GT. Not an ISP switch/OFF-ON pair; base ISO is a lower-noise reference, not noise-free GT; isp_eval accepts only NV12/PPM, not JPEG. |
| **noise-nind-droid-iso200**<br>`build/external/verified/noise/NIND/droid/NIND_droid_ISO200.jpg` | 需署名（CC BY 4.0）<br>CC BY 4.0<br>[许可链接](https://creativecommons.org/licenses/by/4.0/) | [原始](https://upload.wikimedia.org/wikipedia/commons/c/c1/NIND_droid_ISO200.jpg)<br>[来源页](https://commons.wikimedia.org/wiki/File:NIND_droid_ISO200.jpg) | Trougnouf (Benoit Brummer), Natural Image Noise Dataset, CC BY 4.0, via Wikimedia Commons | Commons page rev 578183866 (2021-08-02); file uploaded 2018-09-30 | 5,328,176<br>`77204c7174ac23d37a437a584b37ad9a9badd8f813eab16ed394f0fea165e1f4` | JPEG；JPEG SOF0 baseline, 4:4:4, ICC, EXIF；4936×3296；8；single frame (still image)；Range: 无（整文件直取） | X-T1 X-Trans; darktable raw-to-sRGB, exposure/WB matched, page rules state no sharpening/denoising; JPEG 4:4:4 with coarser quant tables than C500D/Pen-pile (lossy compression boundary); base ISO is lower-noise reference, not noise-free GT. Not an ISP switch/OFF-ON pair; base ISO is a lower-noise reference, not noise-free GT; isp_eval accepts only NV12/PPM, not JPEG. |
| **noise-nind-droid-iso6400**<br>`build/external/verified/noise/NIND/droid/NIND_droid_ISO6400.jpg` | 需署名（CC BY 4.0）<br>CC BY 4.0<br>[许可链接](https://creativecommons.org/licenses/by/4.0/) | [原始](https://upload.wikimedia.org/wikipedia/commons/5/56/NIND_droid_ISO6400.jpg)<br>[来源页](https://commons.wikimedia.org/wiki/File:NIND_droid_ISO6400.jpg) | Trougnouf (Benoit Brummer), Natural Image Noise Dataset, CC BY 4.0, via Wikimedia Commons | Commons page rev 578183866 (2021-08-02); file uploaded 2018-09-30 | 9,066,690<br>`d06da7b305960355d048ab312f7337eff71392acb1007f97732b4de4e4eb2fbb` | JPEG；JPEG SOF0 baseline, 4:4:4, ICC, EXIF；4936×3296；8；single frame (still image)；Range: 无（整文件直取） | X-T1 X-Trans; darktable raw-to-sRGB, exposure/WB matched, page rules state no sharpening/denoising; JPEG 4:4:4 with coarser quant tables than C500D/Pen-pile (lossy compression boundary); base ISO is lower-noise reference, not noise-free GT. Not an ISP switch/OFF-ON pair; base ISO is a lower-noise reference, not noise-free GT; isp_eval accepts only NV12/PPM, not JPEG. |
| **noise-nind-museel-bobo-c500d-iso100**<br>`build/external/verified/noise/NIND/MuseeL-Bobo-C500D/NIND_MuseeL-Bobo-C500D_ISO100.jpg` | 需署名（CC BY 4.0）<br>CC BY 4.0<br>[许可链接](https://creativecommons.org/licenses/by/4.0/) | [原始](https://upload.wikimedia.org/wikipedia/commons/e/e7/NIND_MuseeL-Bobo-C500D_ISO100.jpg)<br>[来源页](https://commons.wikimedia.org/wiki/File:NIND_MuseeL-Bobo-C500D_ISO100.jpg) | Trougnouf (Benoit Brummer), Natural Image Noise Dataset, CC BY 4.0, via Wikimedia Commons | Commons page rev 578183866 (2021-08-02); file uploaded 2019-02-18 | 6,020,756<br>`191fe037b02708651398ff4c227ba7667ca4787cc38d40caea6a86ec0bcc5eda` | JPEG；JPEG SOF0 baseline, 4:4:4, ICC, EXIF；2304×3014；8；single frame (still image)；Range: 无（整文件直取） | Canon EOS 500D Bayer; darktable raw-to-sRGB, exposure/WB matched, page rules state no sharpening/denoising; JPEG 4:4:4 near-lossless quant tables; base ISO is lower-noise reference, not noise-free GT. Not an ISP switch/OFF-ON pair; base ISO is a lower-noise reference, not noise-free GT; isp_eval accepts only NV12/PPM, not JPEG. |
| **noise-nind-museel-bobo-c500d-iso3200**<br>`build/external/verified/noise/NIND/MuseeL-Bobo-C500D/NIND_MuseeL-Bobo-C500D_ISO3200.jpg` | 需署名（CC BY 4.0）<br>CC BY 4.0<br>[许可链接](https://creativecommons.org/licenses/by/4.0/) | [原始](https://upload.wikimedia.org/wikipedia/commons/3/31/NIND_MuseeL-Bobo-C500D_ISO3200.jpg)<br>[来源页](https://commons.wikimedia.org/wiki/File:NIND_MuseeL-Bobo-C500D_ISO3200.jpg) | Trougnouf (Benoit Brummer), Natural Image Noise Dataset, CC BY 4.0, via Wikimedia Commons | Commons page rev 578183866 (2021-08-02); file uploaded 2019-02-18 | 11,500,981<br>`7fb665cd4d6d6886af3540bf1da619ef1497320286fa8dfa55fda47881478562` | JPEG；JPEG SOF0 baseline, 4:4:4, ICC, EXIF；2304×3014；8；single frame (still image)；Range: 无（整文件直取） | Canon EOS 500D Bayer; darktable raw-to-sRGB, exposure/WB matched, page rules state no sharpening/denoising; JPEG 4:4:4 near-lossless quant tables; base ISO is lower-noise reference, not noise-free GT. Not an ISP switch/OFF-ON pair; base ISO is a lower-noise reference, not noise-free GT; isp_eval accepts only NV12/PPM, not JPEG. |

### 2.2 色彩、纹理与锐化（7 个文件）

| ID / verified 相对路径 | 许可分类 / 许可 / 许可链接 | 原始与来源链接 | 署名 | 版本 / 快照 | 字节 / SHA256 | 类型 / 位深 / 尺寸 / 时长 / Range | 用途限制 |
|---|---|---|---|---|---|---|---|
| **color-skimage-astronaut**<br>`build/external/verified/color/skimage-v0.26.0/astronaut.png` | CC0 / 公有领域<br>Public Domain (NASA; no known copyright restrictions)<br>[许可链接](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.astronaut) | [原始](https://raw.githubusercontent.com/scikit-image/scikit-image/v0.26.0/src/skimage/data/astronaut.png)<br>[来源页](https://github.com/scikit-image/scikit-image/tree/v0.26.0/src/skimage/data) | NASA Great Images database (https://flic.kr/p/r9qvLn); photo of Eileen Collins; packaged by scikit-image v0.26.0 | scikit-image v0.26.0 commit ee0a7a3ebd9ac8c2602f40e55bc015a3c8a81ae8 (2025-12-20) | 791,555<br>`88431cd9653ccd539741b555fb0a46b61558b301d4110412b5bc28b5e3ea6cb5` | PNG；PNG RGB8 non-interlaced；512×512；8；single frame (still image)；Range: 无（整文件直取） | Real NASA photo; no RAW/ISP GT; may be resized/processed upstream; NASA insignia, personality/publicity and trademark rights not assessed; allow commercial/adaptation/redistribution, retain notice, no endorsement implication. |
| **color-skimage-chelsea**<br>`build/external/verified/color/skimage-v0.26.0/chelsea.png` | CC0 / 公有领域<br>CC0<br>[许可链接](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.chelsea) | [原始](https://raw.githubusercontent.com/scikit-image/scikit-image/v0.26.0/src/skimage/data/chelsea.png)<br>[来源页](https://github.com/scikit-image/scikit-image/tree/v0.26.0/src/skimage/data) | Stefan van der Walt (photographer); packaged by scikit-image v0.26.0 | scikit-image v0.26.0 commit ee0a7a3ebd9ac8c2602f40e55bc015a3c8a81ae8 (2025-12-20) | 240,512<br>`596aa1e7cb875eb79f437e310381d26b338a81c2da23439704a73c4651e8c4bb` | PNG；PNG RGB8 non-interlaced；451×300；8；single frame (still image)；Range: 无（整文件直取） | Real cat photo; no RAW/ISP GT; XMP camera/exposure metadata only (no GPS/private identifiers found); no calibration target; CC0 allows commercial/adaptation/redistribution, no mandatory attribution. |
| **color-skimage-coffee**<br>`build/external/verified/color/skimage-v0.26.0/coffee.png` | CC0 / 公有领域<br>CC0<br>[许可链接](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.coffee) | [原始](https://raw.githubusercontent.com/scikit-image/scikit-image/v0.26.0/src/skimage/data/coffee.png)<br>[来源页](https://github.com/scikit-image/scikit-image/tree/v0.26.0/src/skimage/data) | Rachel Michetti (photographer); Pikolo Espresso Bar; packaged by scikit-image v0.26.0 | scikit-image v0.26.0 commit ee0a7a3ebd9ac8c2602f40e55bc015a3c8a81ae8 (2025-12-20) | 466,706<br>`cc02f8ca188b167c775a7101b5d767d1e71792cf762c33d6fa15a4599b5a8de7` | PNG；PNG RGB8 non-interlaced；600×400；8；single frame (still image)；Range: 无（整文件直取） | Real still-life photo; no RAW/ISP GT; no calibration/illuminant metadata; may be resized/processed upstream; CC0 allows commercial/adaptation/redistribution, no mandatory attribution. |
| **color-skimage-text**<br>`build/external/verified/color/skimage-v0.26.0/text.png` | CC0 / 公有领域<br>Public Domain (Wikipedia File:Corner.png)<br>[许可链接](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.text) | [原始](https://raw.githubusercontent.com/scikit-image/scikit-image/v0.26.0/src/skimage/data/text.png)<br>[来源页](https://en.wikipedia.org/wiki/File:Corner.png) | Retardo (Wikipedia File:Corner.png, https://en.wikipedia.org/wiki/File:Corner.png); cropped/grayscale packaged by scikit-image v0.26.0 | scikit-image v0.26.0 commit ee0a7a3ebd9ac8c2602f40e55bc015a3c8a81ae8 (2025-12-20) | 42,704<br>`bd84aa3a6e3c9887850d45d606c96b2e59433fbef50338570b63c319e668e6d1` | PNG；PNG grayscale8 non-interlaced；448×172；8；single frame (still image)；Range: 无（整文件直取） | Cropped/grayscale derivative, not original scan/camera; only 448x172; no PSF/blur GT; PD per Wikipedia file page; permits commercial/adaptation/redistribution. |
| **color-wikimedia-colorchecker-passport**<br>`build/external/verified/color/wikimedia/ColorChecker_Passport.png` | 需署名 + 相同方式共享（CC BY-SA 4.0）<br>CC BY-SA 4.0<br>[许可链接](https://creativecommons.org/licenses/by-sa/4.0/) | [原始](https://upload.wikimedia.org/wikipedia/commons/2/21/ColorChecker_Passport.png)<br>[来源页](https://commons.wikimedia.org/wiki/File:ColorChecker_Passport.png) | Cole Bryant (Own work, via Wikimedia Commons) | Commons API metadata accessed 2026-12-26; API SHA1 matched local file | 1,379,404<br>`8205f4dee9a461a01f503b82b5530fea734a12762156c7cc9f0b235470738329` | PNG；PNG RGB8 non-interlaced；1104×880；8；single frame (still image)；Range: 无（整文件直取） | CC BY-SA 4.0 requires attribution, change notice and ShareAlike on adaptations; commercial use allowed; uncalibrated product photo (unknown illuminant/WB, EOS 20D ISO1600 f/2.8 1/30s); no per-patch spectral/colorimetric values; X-Rite/ColorChecker trademark/product appearance rights not assessed. |
| **color-polyhaven-brick-wall-001**<br>`build/external/verified/color/polyhaven/brick_wall_001/brick_wall_001_diffuse_1k.png` | CC0 / 公有领域<br>CC0 1.0 Universal<br>[许可链接](https://polyhaven.com/license) | [原始](https://dl.polyhaven.org/file/ph-assets/Textures/png/1k/brick_wall_001/brick_wall_001_diffuse_1k.png)<br>[来源页](https://polyhaven.com/a/brick_wall_001) | Rob Tuytel (Processing), Dimitrios Savva (Photography), Poly Haven (https://polyhaven.com/a/brick_wall_001) | Poly Haven API snapshot 2026-12-26; files_hash fd60577b22b011e4f5ae6ac5b2ffddd8dacf9b3d; img_version 99965586 | 1,782,607<br>`903f042853052b3b4dcbf9a511d688b77983f5af641a3effbb2e130d159daed0` | PNG；PNG RGB8 non-interlaced；1024×1024；8；single frame (still image)；Range: 无（整文件直取） | Rendered/baked diffuse/albedo map, not scene radiance; no sensor noise/lens PSF/CA/WB GT; contains PNG gAMA/cHRM/tEXt metadata; CC0 allows commercial/adaptation/redistribution; API service ToS differ from asset license. |
| **color-polyhaven-cobblestone-floor-02**<br>`build/external/verified/color/polyhaven/cobblestone_floor_02/cobblestone_floor_02_diff_1k.png` | CC0 / 公有领域<br>CC0 1.0 Universal<br>[许可链接](https://polyhaven.com/license) | [原始](https://dl.polyhaven.org/file/ph-assets/Textures/png/1k/cobblestone_floor_02/cobblestone_floor_02_diff_1k.png)<br>[来源页](https://polyhaven.com/a/cobblestone_floor_02) | Rob Tuytel, Poly Haven (https://polyhaven.com/a/cobblestone_floor_02) | Poly Haven API snapshot 2026-12-26; files_hash a90c0a7eb5cb36d3366d3bf4362f8cbce3f85c3c; img_version 384f374d | 5,598,931<br>`464775bce7f54d24831ceb2d3521732cd91bd6ec08b6715bb1624a68ebe3c2a4` | PNG；PNG RGB16 non-interlaced；1024×1024；16；single frame (still image)；Range: 无（整文件直取） | Rendered/baked diffuse/albedo map, not scene radiance; no sensor noise/lens PSF/CA/WB GT; embedded iCCP/text metadata (software/date/ICC only); 16-bit PNG must be downconverted for isp_eval 8-bit NV12/PPM; CC0 allows commercial/adaptation/redistribution. |

### 2.3 逆光、HDR、去雾与夜景（3 个文件）

| ID / verified 相对路径 | 许可分类 / 许可 / 许可链接 | 原始与来源链接 | 署名 | 版本 / 快照 | 字节 / SHA256 | 类型 / 位深 / 尺寸 / 时长 / Range | 用途限制 |
|---|---|---|---|---|---|---|---|
| **hdr-polyhaven-ticknock-02**<br>`build/external/verified/hdr/polyhaven/ticknock_02_2k.hdr` | CC0 / 公有领域<br>CC0 1.0 Universal<br>[许可链接](https://polyhaven.com/license) | [原始/来源](https://polyhaven.com/a/ticknock_02) | Savva Zakharov / Poly Haven | Poly Haven API snapshot 2026-12-26; files_hash 52962268349c7d375bb4a2d93345c3eb2fa5f40e; published 2026-03-13 | 6,072,557<br>`defafa83c687d0892deb2fbeccc1c26423650eebcb922e1d1ed622b9e5e4ec67` | Radiance HDR；Radiance RGBE (.hdr), 32-bit_rle_rgbe, equirectangular 2048x1024；2048×1024；32-bit RGBE (8-bit mantissa/channel + 8-bit shared exponent)；single equirectangular image (no duration)；Range: 无（整文件直取） | CC0; equirectangular 360 stitched radiance estimate, not sensor RAW/ISP output; evs_cap=21 is not sensor DR; WB 5400 K; 2k downsample; no paired haze/A-B/noise GT; must be externally tone-mapped/exposure-scaled to 8-bit NV12/PPM before any isp_eval use. |
| **hdr-polyhaven-kloppenheim-01**<br>`build/external/verified/hdr/polyhaven/kloppenheim_01_2k.hdr` | CC0 / 公有领域<br>CC0 1.0 Universal<br>[许可链接](https://polyhaven.com/license) | [原始/来源](https://polyhaven.com/a/kloppenheim_01) | Greg Zaal / Poly Haven | Poly Haven API snapshot 2026-12-26; files_hash 30be60f492719a37ed52618b1cdfecf0d75cc4d6; published 2020-03-03 | 5,296,207<br>`24c4777deff5e2f706dba5423d8550be8cbcd714c70473e3810e68f6fc454a0c` | Radiance HDR；Radiance RGBE (.hdr), 32-bit_rle_rgbe, equirectangular 2048x1024；2048×1024；32-bit RGBE (8-bit mantissa/channel + 8-bit shared exponent)；single equirectangular image (no duration)；Range: 无（整文件直取） | CC0; equirectangular 360 stitched radiance estimate, not sensor RAW/ISP output; evs_cap=8, no API whitebalance; morning mist scene is single frame without haze-free pair; 2k downsample; externally tone-map to 8-bit NV12/PPM before isp_eval use. |
| **hdr-polyhaven-rogland-clear-night**<br>`build/external/verified/hdr/polyhaven/rogland_clear_night_2k.hdr` | CC0 / 公有领域<br>CC0 1.0 Universal<br>[许可链接](https://polyhaven.com/license) | [原始/来源](https://polyhaven.com/a/rogland_clear_night) | Greg Zaal / Poly Haven | Poly Haven API snapshot 2026-12-26; files_hash ade06803bec719e9333da83cfa8df0973ad66bfc; published 2024-10-08 | 6,838,156<br>`6f4f09d4385c5774a0d093882b053d97eb63fa331b3878c8e66707426eb031b9` | Radiance HDR；Radiance RGBE (.hdr), 32-bit_rle_rgbe, equirectangular 2048x1024；2048×1024；32-bit RGBE (8-bit mantissa/channel + 8-bit shared exponent)；single equirectangular image (no duration)；Range: 无（整文件直取） | CC0; equirectangular 360 stitched/denoised night radiance estimate, not handheld sensor noise/RAW/ISP output; evs_cap=12, WB 4176 K; no paired GT; 2k downsample; externally tone-map to 8-bit NV12/PPM before isp_eval use. |

### 2.4 运动、拖影与时序（5 个文件）

| ID / verified 相对路径 | 许可分类 / 许可 / 许可链接 | 原始与来源链接 | 署名 | 版本 / 快照 | 字节 / SHA256 | 类型 / 位深 / 尺寸 / 时长 / Range | 用途限制 |
|---|---|---|---|---|---|---|---|
| **motion-uvg-vcm-underpark-0000-0005**<br>`build/external/verified/motion/uvg_vcm/UnderPark_left_1920x1080_30fps_yuv422_8bit_frames0000-0005.yuv` | 需署名（CC BY 4.0）<br>CC BY 4.0<br>[许可链接](https://creativecommons.org/licenses/by/4.0/) | [原始](https://ultravideo.fi/UVG-VCM/UnderPark/UnderPark_1920x1080_30fps_yuv422_8bits_300.yuv)<br>[来源页](https://ultravideo.fi/UVG-VCM/) | Ultra Video Group, Tampere University: T. Partanen, M. Anttila, K. Kortelahti, G. Gautier, A. Mercat, J. Vanne; UVG-VCM; CC BY 4.0; cite QoMEX 2026 DOI 10.1109/QoMEX69967.2026.11618360 | UVG-VCM page modified 2026-12-14; README accessed 2026-12-26; source file 300 frames | 24,883,200<br>`9a8240a7659d0b7d7f88ac1aa1b363fb805c8502e21c6339bac7df2ee182cb8d` | raw YUV；raw planar YUV 4:2:2 8-bit, no header, no audio；1920×1080；8；6 frames (frames 0-5; 0.20 s nominal at 30 fps; raw stream has no timestamps)；fps 30 nominal (raw no timestamps)；Range: bytes=0-24883199 | CC BY 4.0: attribution, license link, change notice, cite paper; raw planar YUV422 8-bit, no header/audio; range/matrix not declared (observed Y 0..255); stereo left/right are different viewpoints and must not be used as OFF/ON A/B arms; frames 0-5 only; convert 4:2:2 to 4:2:0 NV12 externally and declare range/matrix; no ISP switch/OFF-ON or clean GT. |
| **motion-uvg-vcm-auditoriumwalk-0000-0005**<br>`build/external/verified/motion/uvg_vcm/AuditoriumWalk_left_1920x1080_30fps_yuv422_8bit_frames0000-0005.yuv` | 需署名（CC BY 4.0）<br>CC BY 4.0<br>[许可链接](https://creativecommons.org/licenses/by/4.0/) | [原始](https://ultravideo.fi/UVG-VCM/AuditoriumWalk/AuditoriumWalk_1920x1080_30fps_yuv422_8bits_300.yuv)<br>[来源页](https://ultravideo.fi/UVG-VCM/) | Ultra Video Group, Tampere University: T. Partanen, M. Anttila, K. Kortelahti, G. Gautier, A. Mercat, J. Vanne; UVG-VCM; CC BY 4.0; cite QoMEX 2026 DOI 10.1109/QoMEX69967.2026.11618360 | UVG-VCM page modified 2026-12-14; README accessed 2026-12-26; source file 300 frames | 24,883,200<br>`57a9192366f10c9a781a869214910aa9670857a1af054f6e4a31040f9dc4022a` | raw YUV；raw planar YUV 4:2:2 8-bit, no header, no audio；1920×1080；8；6 frames (frames 0-5; 0.20 s nominal at 30 fps; raw stream has no timestamps)；fps 30 nominal (raw no timestamps)；Range: bytes=0-22607934 and bytes=22607935-24883199 (two Range requests, concatenated) | CC BY 4.0: attribution, license link, change notice, cite paper; raw planar YUV422 8-bit, no header/audio; range/matrix not declared (observed Y 0..255); stereo left/right are different viewpoints and must not be used as OFF/ON A/B arms; frames 0-5; convert 4:2:2 to 4:2:0 NV12 externally and declare range/matrix; no ISP switch/OFF-ON or clean GT. |
| **motion-xiph-fourpeople-0000-0005**<br>`build/external/verified/motion/xiph_derf/FourPeople_1280x720_60_frames0000-0005.y4m` | CC0 / 公有领域<br>Public domain (Derf page statement)<br>[许可链接](https://media.xiph.org/video/derf/) | [原始](https://media.xiph.org/video/derf/y4m/FourPeople_1280x720_60.y4m)<br>[来源页](https://media.xiph.org/video/derf/) | Xiph.org Derf Test Media Collection; authors not stated on Derf page; public domain per page; Vidyo branding visible | Xiph Derf file Last-Modified 2015-11-24 21:16:36 GMT; page lists 600 frames, file length gives 601 complete frames | 8,294,495<br>`5cd408d98b1cf1c06d41fa6797c0f1c7bb92b7b279c85194148ffd807296bb2c` | Y4M video；Y4M YUV4MPEG2 C420jpeg, 8-bit 4:2:0, no audio；1280×720；8；6 frames (frames 0-5; 0.10 s nominal at 60 fps; frames 0 and 1 identical)；fps 60 (Y4M header F60:1; Derf warns fps may be guessed/inferred)；Range: bytes=0-8294494 | Public domain per Derf page; Y4M C420jpeg 4:2:0 8-bit, no audio; frames 0-1 identical (no motion between them); ~98% static control; page 600 vs file 601 frames; frame rate inferred; residual brand/trademark (Vidyo) and personality/venue rights not cleared; Y4M->NV12 byte repack needed for isp_eval 3dnr; no OFF/ON or clean GT. |
| **motion-xiph-johnny-0000-0005**<br>`build/external/verified/motion/xiph_derf/Johnny_1280x720_60_frames0000-0005.y4m` | CC0 / 公有领域<br>Public domain (Derf page statement)<br>[许可链接](https://media.xiph.org/video/derf/) | [原始](https://media.xiph.org/video/derf/y4m/Johnny_1280x720_60.y4m)<br>[来源页](https://media.xiph.org/video/derf/) | Xiph.org Derf Test Media Collection; authors not stated on Derf page; public domain per page | Xiph Derf file Last-Modified 2015-11-24 21:16:43 GMT; page lists 600 frames, file length gives 601 complete frames | 8,294,495<br>`2e4c9a3881c91ad8e652ee34feafa0a053214b2c210dd6a786081e5c41288704` | Y4M video；Y4M YUV4MPEG2 C420jpeg, 8-bit 4:2:0, no audio；1280×720；8；6 frames (frames 0-5; 0.10 s nominal at 60 fps; frames 0 and 1 identical)；fps 60 (Y4M header F60:1; Derf warns fps may be guessed/inferred)；Range: bytes=0-8294494 | Public domain per Derf page; Y4M C420jpeg 4:2:0 8-bit, no audio; frames 0-1 identical (no motion between them); ~97.4% static control; page 600 vs file 601 frames; frame rate inferred; personality/brand rights not cleared; Y4M->NV12 byte repack needed for isp_eval 3dnr; no OFF/ON or clean GT. |
| **motion-xiph-tum-pedestrian-area-0000-0003**<br>`build/external/verified/motion/xiph_derf/pedestrian_area_1920x1080_25fps_tum_frames0000-0003.y4m` | CC0 / 公有领域<br>No restrictions / No Copyright (TUM ReadMe_1080p.txt)<br>[许可链接](https://media.xiph.org/video/derf/ftp.ldv.e-technik.tu-muenchen.de/pub/test_sequences/1080p/ReadMe_1080p.txt) | [原始](https://media.xiph.org/video/derf/y4m/pedestrian_area_1080p25.y4m)<br>[来源页](https://media.xiph.org/video/derf/) | TUM/Taurus Media Technik per ReadMe_1080p.txt (producer Martin Kreitl); Xiph Derf mirror | Xiph Derf file Last-Modified 2009-02-16 18:21 GMT; ReadMe_1080p.txt; source 375 frames | 12,441,660<br>`d17d67b6ee05918f00f2d21b9dd5ef892e1e6333faf066cd8051c848c9256264` | Y4M video；Y4M YUV4MPEG2; header has no C tag (default 4:2:0), 8-bit, no audio；1920×1080；8；4 frames (frames 0-3; 0.16 s nominal at 25 fps; static camera pedestrians)；fps 25 (readme says 25 fps progressive)；Range: bytes=0-12441659 | No restrictions / No Copyright per ReadMe_1080p.txt; Y4M no C tag (default 4:2:0) 8-bit, no audio; readme says BT.709 but no explicit range; static camera pedestrians (people/privacy rights not cleared); slice frames 0-3 only; Y4M->NV12 byte repack needed for isp_eval 3dnr; no OFF/ON or clean GT. |

## 3. 逐来源许可、署名义务与用途限制

- **NIND（噪声，6 个文件）**：`Pen-pile` ISO100/3200 为 **CC0 1.0**（作者 MB-one / Matti Blume，建议礼貌署名）；`droid` ISO200/6400 与 `MuseeL-Bobo-C500D` ISO100/3200 为 **CC BY 4.0**（作者 Trougnouf / Benoit Brummer，需署名、许可链接、改动说明，无 ShareAlike）。均为 Wikimedia Commons 原图；低 ISO 图是较低噪声参考，**不是无噪声 GT**；JPEG 有损（Pen-pile 为贡献者 Lightroom 流程，droid 量化表较粗），不可当 RAW/ISP 真值。**ISO 配对不是 ISP 开关**（详见 §4 与 `noise.md`）。
- **Poly Haven（色彩 2 个贴图 + HDR 3 个 HDRI，共 5 个文件）**：统一 **CC0 1.0**，可商用/改编/再分发、无强制署名（建议保留作者与来源）；纹理为已渲染/烘焙 diffuse/albedo 贴图，非场景辐射度；HDRI 为 360° 等距柱状拼接辐射估计，非传感器 RAW/噪声/动态范围真值。资产许可 CC0 与实时 API 服务条款（唯一 User-Agent 等）不同，本次仅取公开静态文件。
- **scikit-image `skimage.data` v0.26.0（色彩，4 个文件）**：逐文件 **Public Domain / CC0**（`astronaut` NASA PD、`chelsea` CC0 Stefan van der Walt、`coffee` CC0 Rachel Michetti、`text` Wikipedia `Corner.png` PD 的裁剪/灰度派生物）；**scikit-image 代码 BSD-3-Clause 不用于推断数据许可**。文件可能已被上游缩放/裁剪/处理，非 RAW/ISP 真值；`astronaut` 为 NASA 公开宇航员照片（公开人物姓名仅作出处/署名，形象/背书/商标权未评估）。
- **Wikimedia Commons `ColorChecker_Passport.png`（色彩，1 个文件）**：**CC BY-SA 4.0**，作者 Cole Bryant（Own work，via Wikimedia Commons）；需署名、许可链接、改动说明，改编作品相同方式共享；可商用。为无标定产品/色彩靶标照片，未知光照与相机处理，无逐色块光谱/色度值；X-Rite/ColorChecker 商标与产品外观权未评估。
- **UVG-VCM（运动，2 个文件）**：数据与标注 **CC BY 4.0**（Tampere University Ultra Video Group：Partanen、Anttila、Kortelahti、Gautier、Mercat、Vanne；仓库代码 BSD-3-Clause-Clear 仅为代码许可）；需署名、许可链接、改动说明，页面要求引用 QoMEX 2026 论文（DOI `10.1109/QoMEX69967.2026.11618360`）。样本为原始平面 YUV422 8-bit、无头无音轨；源页未声明 range/matrix；**立体左/右目是不同视角，不能作 A/B 臂**；仅取帧 0–5。
- **Xiph Derf / TUM（运动，3 个文件）**：`FourPeople`、`Johnny` 为 Derf 页面逐项标注 **public domain**；`pedestrian_area` 依据 TUM `ReadMe_1080p.txt` 的 **No restrictions / No Copyright**。均为无音轨 Y4M 4:2:0 8-bit；`FourPeople`/`Johnny` 帧 0–1 相同、页面 600 帧与实际 601 帧不一致；`pedestrian_area` 静态机位行人、readme 写 BT.709 但未声明 range；视频含人物/场景及 FourPeople 的 Vidyo 品牌，肖像/隐私/商标权未清。建议保留 Derf/TUM 来源与 readme 出处；转 NV12 属于改动，需注明。

## 4. 哪些能直接跑、哪些需要转换到 NV12 或 PPM

**结论：21 个实取文件均不能直接作为 `isp_eval run` 输入（0 个可直接跑）。** `isp_eval run` 只接受 **NV12 8-bit** 或 **PPM P6 RGB8**，不读取 JPEG/PNG/HDR/RAW/Y4M/裸 YUV；并且本仓库只评估**外部已有 OFF/ON 输出**，不启动 ISP、不把源素材变成 A/B 臂。

| 本地类型（域） | 可直接跑？ | 转换到 NV12 或 PPM 的必要处理 | 可用模块/接入注意 |
|---|---|---|---|
| 8-bit sRGB JPEG（噪声，6） | 否 | 外部解码 → PPM P6 RGB8，或转 NV12 8-bit 并显式声明 range/matrix；JPEG 有损且 4:4:4 | NV12 单帧无参考模块 `luma_nr`、`chroma_nr`、`sharpness`（需按模块定义 ROI）；`3dnr` 需 ≥2 帧 NV12 时序，单张静态图不可直接满足；无 RAW/Bayer 模块 |
| 8-bit/16-bit PNG（色彩，7） | 否 | 8-bit RGB → PPM/NV12；8-bit 灰度 → 转 RGB PPM 或定义 UV 后转 NV12；**16-bit PNG 必须外部降到 8-bit** 才能进 PPM/NV12（损失位深） | PPM 的 `demosaic`（需 `ref.full_color`）等；NV12 单帧模块按 ROI/格式要求；无 RAW/ISP GT；PNG 贴图非场景线性光 |
| Radiance `.hdr` RGBE（HDR，3） | 否 | 外部曝光缩放/色调映射 → 8-bit NV12 或 PPM；`isp_eval` 不接受 EXR/HDR 辐射图 | `hdrwdr` 评估转换后的 8-bit A/B 输出与 dark/bright ROI，不测原始 HDR EV；全景投影/拼接边界；无配对 GT |
| 原始平面 YUV422 8-bit（运动，2） | 否 | 色度 4:2:2→4:2:0 下采样并重排交错的 UV → NV12 8-bit；显式声明 width/height/frames/range/matrix | 供 `3dnr` 等 NV12 时序模块的外部输入素材；源无头/无 range 声明；左右目不可作 A/B |
| Y4M 4:2:0 8-bit（运动，3） | 否 | 去掉 Y4M 头与 `FRAME` 帧头，Y 平面保留、U/V 交织成 UV → NV12 8-bit；显式声明 range/matrix | 供 `3dnr`（≥2 帧）等；FourPeople/Johnny 帧 0–1 相同；TUM 静态机位行人；源无 OFF/ON/干净 GT |

**不要把 ISO 配对当成 ISP 开关**：NIND 的 ISO100/3200、ISO200/6400、ISO100/3200 是同场景不同 ISO/快门/噪声的两次拍摄，不是 ISP 模块 OFF/ON 输出，也不是 A/B 臂；不得在清单写 `switch_confirmed = yes`，不得直接作为 `isp_eval run` 的 A/B 输出。低 ISO 图只能作为较低噪声参考，不能标称无噪声 GT。若需评估 ISP/降噪链，必须由外部管线另行生成同源 OFF/ON NV12/PPM 输出，并遵守清单 A/B 同源、同尺寸、同帧要求；目标参考需独立的 PPM `ref.*` 且不能与 A 臂逐像素相同。

**其余类别同样不是同源开关对**：色彩/纹理 PNG、ColorChecker 照片、HDR 全景 `.hdr` 与运动 YUV/Y4M 视频均不是同源 ISP OFF/ON 开关对，也不构成 `isp_eval run` 的 A/B 臂；运动样本的立体左/右目是不同视角，帧序列只是同一机位的连续帧，均不得写成 `switch_confirmed = yes`，只能作为外部管线生成同源 OFF/ON 输出时的输入素材。

## 5. 可重复取样 / 核验 / 转换示例

> 以下示例仅用于后续复现；本次未再次联网下载媒体。示例只用现有 PowerShell/curl 或 Python 3 标准库（无新项目运行依赖）；`isp_eval` 本身不改动。派生文件必须写入已忽略的 `build/` 下，不得入 Git。

### 5.1 取样示例（Range 切片，以 FourPeople 为例）

```powershell
# 复现命令示例（文档给出；本次未重新执行）。输出到已忽略目录。
$out = "build\external\tmp_repro\FourPeople_1280x720_60_frames0000-0005.y4m"
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null
curl.exe -sS -H "Range: bytes=0-8294494" -o $out `
  "https://media.xiph.org/video/derf/y4m/FourPeople_1280x720_60.y4m"
Get-FileHash -Algorithm SHA256 $out
# 期望：8,294,495 字节，SHA256 5cd408d98b1cf1c06d41fa6797c0f1c7bb92b7b279c85194148ffd807296bb2c
```

- 其余运动切片 Range：UnderPark `bytes=0-24883199`；AuditoriumWalk 分两段 `bytes=0-22607934` + `bytes=22607935-24883199`；Johnny `bytes=0-8294494`；pedestrian_area `bytes=0-12441659`。NIND/色彩/HDR 为整文件直取、无 Range；所有 Range/原始 URL 见 [`samples.csv`](../../datasets/catalog/samples.csv)。

### 5.2 核验示例（纯 Python 3 标准库，逐文件哈希/字节校验）

```python
# 在仓库根目录运行：核验 datasets/catalog/samples.csv 中所有 verified_relpath 本地副本
import csv, hashlib
from pathlib import Path
rows = list(csv.DictReader(open("datasets/catalog/samples.csv", encoding="utf-8", newline="")))
ok = 0
for r in rows:
    p = Path(r["verified_relpath"])
    h = hashlib.sha256(p.read_bytes()).hexdigest()
    assert p.stat().st_size == int(r["bytes"]) and h == r["sha256"], r["sample_id"]
    ok += 1
print(f"verified {ok}/{len(rows)} files (hash + bytes only; no image viewing)")
```

### 5.3 转换示例（Y4M 4:2:0 8-bit → NV12 8-bit，纯 Python 标准库）

```python
# y4m420_to_nv12.py <in.y4m> <out.nv12>
import sys
src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
header_end = data.index(b"\n") + 1
parts = data[:header_end].split()
w = int(next(p[1:] for p in parts if p.startswith(b"W")))
h = int(next(p[1:] for p in parts if p.startswith(b"H")))
assert w % 2 == 0 and h % 2 == 0
u_len = (w // 2) * (h // 2)
out, i = bytearray(), header_end
while i < len(data):
    assert data[i:i+6] == b"FRAME\n", data[i:i+12]
    i += 6
    y = data[i:i + w * h]; i += w * h
    u = data[i:i + u_len]; i += u_len
    v = data[i:i + u_len]; i += u_len
    uv = bytearray(u_len * 2)
    uv[0::2] = u
    uv[1::2] = v
    out += y + uv
assert i == len(data)
open(dst, "wb").write(out)
```

- 该示例只做 4:2:0 8-bit 字节重排（不重采样、不改变 range/matrix/色彩）；已在合成的 4×4、2 帧 Y4M 夹具上验证（输出 48 字节，未使用本地数据样本）。转换谱系必须记录为改编并保留署名/改动说明；`isp_eval` 清单中 `width`、`height`、`frames`、`range`、`matrix` 必须显式填写且 A/B 一致，不能猜测（源页未声明的 range/matrix 需按源与转换链确认）。
- 其它格式：JPEG/PNG→PPM/NV12 与 `.hdr` 曝光/色调映射可用现有外部工具（如 `ffmpeg`，不是项目运行依赖）在忽略目录完成；16-bit PNG 与 `.hdr` 无法无损放入 8-bit NV12/PPM，必须记录降位深/映射参数。转换产物不提交。

## 6. 本地样本核验、独立副本与限制

- **只读与只核验哈希**：本地样本原件全程只读，未修改、移动或删除；对 21 个实取样本仅核对文件字节与 SHA256（与四份分域 catalog 逐一比对一致），核验副本位于已忽略的 `build/external/verified/` 并复核副本哈希；**未看图、未解码像素、未调参、未重新联网下载媒体**。原始样本的格式/帧统计/像素测量证据仍以四份分域文档记录为准。
- **独立副本布局（按领域/来源分类，全部 ignored）**：`build/external/verified/noise/NIND/<scene>/`（6）、`color/skimage-v0.26.0/`（4）、`color/polyhaven/`（2）、`color/wikimedia/`（1）、`hdr/polyhaven/`（3）、`motion/uvg_vcm/`（2）、`motion/xiph_derf/`（3）；共 21 个文件、158,234,386 字节（150.90 MiB）。同目录附 `MANIFEST.csv`（相对路径、来源、许可、署名、URL、字节、SHA256、用途限制）与 `LICENSE_AND_SOURCE.md`（授权说明、署名样例和边界）。原件目录中的预览/裁剪/脚本/PDF 等派生或元数据文件**不属于实取小样**，未复制。
- **本地样本根目录**：`build/external/verified/`（相对仓库根，已被 `.gitignore` 忽略，不随仓库分发）。
- **限制**：所有 21 个文件都是外部源素材/参考素材，不是 ISP OFF/ON 输出，没有 clean noise/haze-free/ISP GT；HDRI/贴图/ColorChecker/视频均有各自物理或处理边界；视频含人物/品牌；采样源页/许可条款截止 2026-12-26 核对，不构成法律意见；未验证肖像/隐私/商标/场地权；未进行任何 ISP 运行或画质/参数调优。

## 7. 链接、隐私与下载授权审查摘要

- 四份分域文档与统一/分域 CSV 中只包含仓库相对路径、公开来源 URL 与公开署名；未检出绝对路径、邮箱、IP、令牌或凭据。文档内相对链接与引用的 `docs/*.md`、`datasets/catalog/*.csv` 均存在。
- 外部链接与许可状态按 2026-12-26 核对；已知不可达、需注册/表单/申请或仅研究/非商用的来源均按原状注明，未绕过任何限制，未下载受限媒体，未运行外部脚本或可执行文件。
- 许可边界：NIND 逐文件 CC0/CC BY 4.0；RawNIND 为 CC BY-SA 4.0 但含 4 个仅研究场景；scikit-image 代码 BSD-3-Clause 不用于推断数据许可；LIVE、TESTIMAGES、DIV2K、DTD、TID2013、KADID-10k、BabelColor、RESIDE、SID、ELD、DND、NightOwls、NightCity、Fairchild、NTIRE 挑战等受限或不明候选均未纳入本地样本；Poly Haven 资产 CC0 与 API ToS 分开记录。
- 隐私与商标：公开作者名仅用于署名；`astronaut` 为 NASA 公开人物照片并已注记形象/背书/商标边界；视频样本含人物/品牌（FourPeople/Johnny/pedestrian_area、Vidyo）；所选 3 个 HDRI 未见人物/私人信息；上述权利均未作法律评估。

## 8. 资料边界与后续使用

- **公开资料**：`docs/datasets/`（5 个 Markdown）与 `datasets/catalog/`（5 个 CSV）可随仓库公开分发，不含任何媒体文件或绝对路径。
- **本地样本根目录**：`build/external/verified/`（21 个独立副本、`MANIFEST.csv`、`LICENSE_AND_SOURCE.md`）；按领域数量/大小见 §1（noise 6 / 48.57 MiB；color 7 / 9.83 MiB；hdr 3 / 17.36 MiB；motion 5 / 75.15 MiB；总计 150.90 MiB）。
- **仓库边界**：媒体、派生预览与独立副本均留在 `.gitignore` 的 `build/` 下，不随仓库分发；需要时按 URL 与 SHA256 重新获取核对。
