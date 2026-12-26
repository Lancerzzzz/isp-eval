# 外部真实噪声与低光图像数据：候选核对、逐文件许可与小样清单

> 范围：只评估外部已有输出所用的**真实同场景多 ISO / 真实低光配对图像候选**；不启动被测 ISP、不运行数据方脚本、不安装或下载可执行程序、不绕过认证/限制、不提交原始媒体或变换产物。
> 核对日期：2026-12-26。
> 统一归档：跨域入口见 [README.md](README.md)，逐文件汇总见 [`../../datasets/catalog/samples.csv`](../../datasets/catalog/samples.csv)。本地样本与派生复核文件在已忽略的 `build/external/noise/`，独立核验副本在 `build/external/verified/noise/`。

## 1. 结论摘要

| 项 | 结论 |
|---|---|
| 首选来源 | **NIND**（Natural Image Noise Dataset，Wikimedia Commons）：逐文件明确许可，同场景多 ISO，已渲染 sRGB，原图可逐文件直接下载，无需认证。 |
| 已下载合法小样 | 3 个场景 × 2 档 ISO = **6 个 8-bit sRGB JPEG 原图**，共 **50,927,997 B（48.57 MiB）**；全部 HTTP 200，本地 SHA1 与 Commons API 一致。 |
| 场景构成 | `Pen-pile`（CC0，Panasonic DMC-GH1，Lightroom 8.2，ISO100/3200）；`droid`（CC BY 4.0，Fujifilm X-T1，darktable，ISO200/6400）；`MuseeL-Bobo-C500D`（CC BY 4.0，Canon EOS 500D，darktable，ISO100/3200）。 |
| 实测结果 | 6 文件均为 JPEG SOF0 baseline、8-bit、3 分量、4:4:4、含 ICC/EXIF；尺寸/字节数与 Commons 元数据一致。配对中心 384×384 灰度裁剪 ±4 px 整数位移搜索最佳位移均为 `(0,0)`，视觉确认同场景；高 ISO 高频残差标准差均高于低 ISO（1.693×–4.464×）。 |
| 许可结论 | 4 个 CC BY 4.0 文件可商用、改编、再分发（需署名、许可链接、改动说明，无 ShareAlike）；2 个 CC0 文件无强制条件（建议保留礼貌署名）。全部为**图像数据许可**，逐文件从 Commons `imageinfo` 与文件页核实，未用代码许可代替。 |
| 其他核对候选 | RawNIND（Dataverse，CC BY-SA 4.0，但逐场景许可有 4 个仅研究/合理使用例外）、RELLISUR（Zenodo，CC BY 4.0）、PiLLVD（Zenodo，CC BY 4.0 部分核实）；均因体积/粒度/格式限制未下载样本。 |
| 另列不纳入样本 | SID（仅代码库 MIT，图像数据许可不明）、ELD（仅研究，禁止商用）、DND（仅非商用，禁再分发）、Aydin（CC BY 4.0 但为合成噪声）、SIDD/CRVD（既往已列，不重复计入）。 |
| 流量实测 | curl 直接下载合计 **53,849,945 B（51.36 MiB）** = 样本图 50,927,997 B + 元数据/许可文本 2,921,948 B；另有小体积网页/检索读取，未逐字节计量；直接下载总量 51.36 MiB。 |
| 未做 | 未运行 `isp_eval`、任何 ISP 或降噪器，未生成 OFF/ON 清单；未下载 16-bit PNG、RawNIND raw、RELLISUR、PiLLVD、SID/ELD/DND/Aydin；未做亚像素/透视/尺度配准或噪声模型拟合。 |

## 2. 候选总表（联网核对至少四个新候选）

记号：`逐图`=可按文件直接下载；`isp-eval 可用`仅指接入本仓库现有模块所需的外部格式/参考条件，**本仓库不读 JPEG/PNG/RAW**。

| 候选（官方 URL / 版本） | 原作者 / 署名 | 许可（图像数据，非代码） | 格式 / 位深 | 采集与处理 | 配准与噪声 GT 边界 | 商用 / 改编 / 再分发 | 逐图下载 | 可用模块 / 接入边界 | 本次处置 |
|---|---|---|---|---|---|---|---|---|---|
| **NIND** — [Wikimedia Commons 数据集页](https://commons.wikimedia.org/wiki/Natural_Image_Noise_Dataset)，页面修订 `578183866`（2021-08-02T22:46:52Z）；论文 [CVPRW 2019](https://openaccess.thecvf.com/content_CVPRW_2019/html/NTIRE/Brummer_Natural_Image_Noise_Dataset_CVPRW_2019_paper.html) | Benoit Brummer（Trougnouf）/ UCLouvain；贡献者含 MB-one（Matti Blume）、Peter Wemmert、Iain Fergusson 等 | **逐文件**：CC BY 4.0 或 CC0（本次 6 文件已核实）；图像数据许可 | 8-bit sRGB JPEG（baseline，4:4:4，含 ICC）与 16-bit 无损 PNG；本次实测 6 个 JPEG；16-bit 仅核对 Commons API 元数据 | 静态三脚架/遥控，同光圈同焦点，基座 ISO+中间 ISO+高 ISO，快门补偿曝光；官方 darktable raw→sRGB，不锐化、不做降噪，页面要求同场景曝光/白平衡一致；部分 High ISO 为欠曝后软件提亮；**Pen-pile 为贡献者 Lightroom 流程** | 作者用 Hugin `align_image_stack` 对齐；低 ISO 图是**较低噪声参考，不是无噪声 GT**；8-bit JPEG 有损，16-bit PNG 无损；NIND 各文件处理/压缩参数并不完全一致（见 §3.3） | **可商用/改编/再分发**：CC BY 4.0 需署名+许可链接+改动说明，无 ShareAlike；CC0 无强制条件 | **可逐图**：Commons API 给出原图 URL，无需认证；8-bit JPEG 约 5–13 MiB/个，16-bit PNG 约 27.8–145 MiB/个 | `isp-eval run` 只收 NV12 8-bit 或 PPM P6 RGB8；需在外部转成 PPM/NV12（产物不入 Git）。NV12 单帧无参考模块：`luma_nr`、`chroma_nr`、`sharpness`；`3dnr` 需 ≥2 帧 NV12 时序，单张静态图不能直接满足；`demosaic` 需 PPM + `ref.full_color`，v0.4 目标参考模块为 NV12 + PPM `ref.*`，均需特定 ROI 与参考；不读 RAW/Bayer | **已采样** 3 场景 × 2 ISO（§3） |
| **RawNIND** — [Dataverse doi:10.14428/DVN/DEQCIM](https://doi.org/10.14428/DVN/DEQCIM)，v1.0（2025-01-15T20:46:22Z）；论文 [arXiv:2501.08924](https://arxiv.org/abs/2501.08924) | Benoit Brummer、Christophe De Vleeschouwer（UCLouvain） | 数据集级 **CC BY-SA 4.0**；`permissions.txt` 141 个场景：135 CC0、2 CC-BY、**4 个 fair-use/仅研究**；`dataset.yaml` 共 307 场景（166 个无逐场景许可行） | 相机 raw：ARW 1784、RAF 677、CR2 298、NEF 60、CRW 15、DNG 6（合计 2840）；共 2845 文件/111.92 GiB（另 JPG 1、元数据 4）；`dataset.yaml` 登记 307 场景：567 clean + 2270 noisy = 2837 张（另有 3 个 raw 未登记在 YAML）；raw 文件 5.27–48.12 MiB（中位 46.86 MiB） | raw Bayer/X-Trans 拍摄；`dataset.yaml` 按场景列 `clean_images`（`GT_ISO*`）与 `noisy_images`；不含 sRGB 渲染（仅 1 个 6.39 MiB JPG 与元数据） | 配对关系在 `dataset.yaml` 显式列出；需外部 raw 管线；4 个仅研究场景不得混入商用/再分发；166 场景缺逐场景许可行 | 数据集级 CC BY-SA 4.0 允许商用/改编/再分发但需署名+**相同方式共享**；4 个仅研究场景除外；CC0/CC-BY 逐场景声明与数据集级条款并存，商用再分发前需法务核对 | **可逐图**：Dataverse `/api/access/datafile/<id>`，无需认证（已实测下载 `permissions.txt` 5,636 B、`dataset.yaml` 456,897 B）；raw 单文件 5–48 MiB | **无直接模块**：`isp-eval` 不读取 RAW/Bayer，需外部 raw→sRGB 转换（不在本仓库做）；raw 噪声 GT 边界与输出域评估不同 | 未下载样本（体积/无 sRGB/ShareAlike 与逐场景例外）；已核对元数据与许可文本 |
| **RELLISUR** — [Zenodo doi:10.5281/zenodo.5234969](https://doi.org/10.5281/zenodo.5234969)，v1.0.0（2021-08-23） | Andreas Aakerberg、Kamal Nasrollahi、Thomas B. Moeslund | **CC BY 4.0**（Zenodo 官方元数据 `license=cc-by-4.0`） | 记录仅 1 个 `RELLISUR.zip`（8,446.29 MiB，MD5 `f3b94e144ffd6ec906cf568c5e7ec00b`）；描述为 12,750 对图像；**格式/位深未下载实测**；论文/二手资料称 DSLR 采集 | 真实低光低分辨率图与正常光高分辨率参考图配对；非同一相机多 ISO 降噪集；论文/二手资料称约 850 组场景 × 5 档曝光 | 低光 LR 与正常光 HR 分辨率不同、需 SR/配准；正常光 HR 是增强参考，**不是噪声无关 GT** | 可商用/改编/再分发（CC BY 4.0，需署名/许可链接/改动说明） | **不可逐图**：仅单个 8.25 GiB ZIP，体积大且无逐图，未下载 | 外部转 PPM/NV12 后或可作低光增强/色调参考，但分辨率不匹配、无同场景多 ISO、无噪声 GT；不推荐作噪声 GT 样本 | 未采样（单包 8.25 GiB，无逐图，体积大）；官方元数据已核对 |
| **PiLLVD** — Zenodo `23015904`（据第三方引用；本次未直连官方记录）；[arXiv:2611.16515](https://arxiv.org/html/2611.16515)（2026-11-12） | Yaser Abu Awwad、Paul L. Rosin、Oktay Karakus（Cardiff University） | 第三方/索引称 **CC BY 4.0**；官方 Zenodo 记录未直连复核（DNS 不可达），**许可部分核实** | RGB 视频帧；位深/容器未核实；24 序列、4,531 低光帧 + 4,531 参考帧；分辨率 1700×1400–3110×2160 | 双 Arducam IMX519 + 分光镜（30% 低光/70% 正常光），NTP/脉冲同步，帧间时差 <1 ms；动态室内外场景；直方图匹配后光流对齐 | 正常光参考经光流 warp 对齐到低光帧；对齐后平均特征位移 0.560 px（归一化 0.017%），仍有残差；非多 ISO 静态同场景；参与者同意书措辞为 research purposes | CC BY 4.0 名义上允许商用/改编/再分发；但同意书“research purposes”限制与 CC BY 商用授权存在张力，商用前需法务确认 | 视频片段（第三方称 7 段约 9 GB）；非逐图；未下载 | 视频帧需外部抽帧/转 NV12；`3dnr` 需静态时域噪声序列，动态低光场景不等价；不作为噪声 GT 首选 | 未采样（视频、大体积、许可/同意边界）；部分核实 |

> 既往清单中的 SIDD/CRVD 不重复展开，也不计入上述“至少四个新候选”。本次重点核对的主候选为 NIND、RawNIND、RELLISUR、PiLLVD，并另核对 SID、ELD、DND、Aydin（见 §4）。

## 3. NIND 合法小样（已下载并实测）

### 3.1 文件清单与校验值

本地只读路径均在已忽略目录下（相对仓库根）：`build/external/noise/samples/NIND/<scene>/<file>`。完整字段（来源 URL、许可链接、署名文本、SHA1/SHA256、EXIF、配对指标）见 [`noise.csv`](../../datasets/catalog/noise.csv)。

| catalog_id | 场景 / ISO | 相机 / 镜头 / 软件（EXIF 实测） | 许可 / 作者（逐文件核实） | 字节数（MiB） | 尺寸 / 格式 | SHA256（本地实测） | SHA1（本地 = Commons API） |
|---|---|---|---|---|---|---|---|
| `NIND-Pen-pile-ISO100` | Pen-pile / 100 | Panasonic DMC-GH1；LUMIX G VARIO 14-140/F4.0-5.8；Adobe Photoshop Lightroom Classic 8.2 (Windows) | CC0 1.0 / MB-one（Matti Blume） | 7,099,368（6.77） | 3996×2998；JPEG SOF0 baseline 8-bit 4:4:4 | `c15919bccfce564ad4a3230c8f6b4a48ff0232002b0a4308b244162f2a5440f3` | `e183ec23d1924bcd72f94a9cfa8d40915fef714a` |
| `NIND-Pen-pile-ISO3200` | Pen-pile / 3200 | 同上 | CC0 1.0 / MB-one（Matti Blume） | 11,912,026（11.36） | 3996×2998；JPEG SOF0 baseline 8-bit 4:4:4 | `0b34595981d1d5a2646b5c5d47836ce4bad623f8064eac3f739c00648a65e321` | `c93718425f2158931a674e93b07f857bd1cd44fa` |
| `NIND-droid-ISO200` | droid / 200 | FUJIFILM X-T1；XF18-55mmF2.8-4 R LM OIS；darktable 2.5.0+505~gccd2e8cac | CC BY 4.0 / Trougnouf（Benoit Brummer） | 5,328,176（5.08） | 4936×3296；JPEG SOF0 baseline 8-bit 4:4:4 | `77204c7174ac23d37a437a584b37ad9a9badd8f813eab16ed394f0fea165e1f4` | `402a5b60bde9b70568d58d1c4d132ee48d5f38ee` |
| `NIND-droid-ISO6400` | droid / 6400 | 同上 | CC BY 4.0 / Trougnouf（Benoit Brummer） | 9,066,690（8.65） | 4936×3296；JPEG SOF0 baseline 8-bit 4:4:4 | `d06da7b305960355d048ab312f7337eff71392acb1007f97732b4de4e4eb2fbb` | `a7422eb4f761817444df803d6a90d117b15615b7` |
| `NIND-MuseeL-Bobo-C500D-ISO100` | MuseeL-Bobo-C500D / 100 | Canon EOS 500D；EF-S18-135mm f/3.5-5.6 IS；darktable 2.7.0+490~g46812247a | CC BY 4.0 / Trougnouf（Benoit Brummer） | 6,020,756（5.74） | 2304×3014；JPEG SOF0 baseline 8-bit 4:4:4 | `191fe037b02708651398ff4c227ba7667ca4787cc38d40caea6a86ec0bcc5eda` | `9694cbd48f55cab6e5896cb3f545a26d3d784dee` |
| `NIND-MuseeL-Bobo-C500D-ISO3200` | MuseeL-Bobo-C500D / 3200 | 同上 | CC BY 4.0 / Trougnouf（Benoit Brummer） | 11,500,981（10.97） | 2304×3014；JPEG SOF0 baseline 8-bit 4:4:4 | `7fb665cd4d6d6886af3540bf1da619ef1497320286fa8dfa55fda47881478562` | `2fef9c23ed7769530cab04eff2c8a0d2e43cd299` |

**来源页与许可链接（逐文件）**

- Pen-pile（CC0 1.0，<https://creativecommons.org/publicdomain/zero/1.0/>）：[File:NIND Pen-pile ISO100.jpg](https://commons.wikimedia.org/wiki/File:NIND_Pen-pile_ISO100.jpg)、[File:NIND Pen-pile ISO3200.jpg](https://commons.wikimedia.org/wiki/File:NIND_Pen-pile_ISO3200.jpg)。原始文件：`https://upload.wikimedia.org/wikipedia/commons/5/52/NIND_Pen-pile_ISO100.jpg`、`https://upload.wikimedia.org/wikipedia/commons/9/9b/NIND_Pen-pile_ISO3200.jpg`。
- droid（CC BY 4.0，<https://creativecommons.org/licenses/by/4.0/>）：[File:NIND droid ISO200.jpg](https://commons.wikimedia.org/wiki/File:NIND_droid_ISO200.jpg)、[File:NIND droid ISO6400.jpg](https://commons.wikimedia.org/wiki/File:NIND_droid_ISO6400.jpg)。原始文件：`https://upload.wikimedia.org/wikipedia/commons/c/c1/NIND_droid_ISO200.jpg`、`https://upload.wikimedia.org/wikipedia/commons/5/56/NIND_droid_ISO6400.jpg`。
- MuseeL-Bobo-C500D（CC BY 4.0，<https://creativecommons.org/licenses/by/4.0/>）：[File:NIND MuseeL-Bobo-C500D ISO100.jpg](https://commons.wikimedia.org/wiki/File:NIND_MuseeL-Bobo-C500D_ISO100.jpg)、[File:NIND MuseeL-Bobo-C500D ISO3200.jpg](https://commons.wikimedia.org/wiki/File:NIND_MuseeL-Bobo-C500D_ISO3200.jpg)。原始文件：`https://upload.wikimedia.org/wikipedia/commons/e/e7/NIND_MuseeL-Bobo-C500D_ISO100.jpg`、`https://upload.wikimedia.org/wikipedia/commons/3/31/NIND_MuseeL-Bobo-C500D_ISO3200.jpg`。
- 许可与作者来源：Commons API `action=query&prop=imageinfo&iiprop=url|size|mime|sha1|bitdepth|timestamp|user|extmetadata` 的 `LicenseShortName`/`LicenseUrl`/`Artist`/`Credit`，并与各文件页 wikitext（`source=own work`、`author`、许可模板）交叉核对；文件上传时间：Pen-pile 2019-02-10，droid 2018-09-30，MuseeL-Bobo-C500D 2019-02-18。
- 署名建议（未修改再分发时）：`Trougnouf (Benoit Brummer), Natural Image Noise Dataset, CC BY 4.0, via Wikimedia Commons <文件页 URL>`；CC0 文件建议保留礼貌署名 `MB-one (Matti Blume), Natural Image Noise Dataset, CC0 1.0, via Wikimedia Commons <文件页 URL>`。若转换为 PPM/NV12 或裁切，属于改动，应保留署名、许可链接并注明已修改。

### 3.2 签名、位深、尺寸与配对实测

复核方法（脚本仅存于忽略目录，未入 Git）：Python 3.12 标准库解析 JPEG 标记/SOF/量化表/EXIF；`ffprobe` 核对 `mjpeg`、`yuvj444p`、8-bit；`ffmpeg` 解码中心 384×384 灰度裁剪；纯 Python 计算高频残差标准差（像素减四邻域均值）与 ±4 px 整数位移归一化互相关（NCC）；用降采样并排预览做视觉确认（预览/裁剪均在忽略目录）。

| 场景 | ISO 对 | 尺寸一致性 | 快门 / 光圈（EXIF） | 最佳整数位移（dx,dy） | 0 位移 NCC | 高频残差 std（低→高） | 高/低比 | 视觉同场景 | 处理边界 |
|---|---|---|---|---|---|---|---|---|---|
| Pen-pile | 100→3200 | 3996×2998 一致 | 0.3 s→0.01 s（30×，约 4.9 EV）；f/10 一致 | (0, 0) | 0.94552 | 3.370→15.044 | **4.464×** | 是（同一堆笔、桌面、构图） | 贡献者 Lightroom 流程；页面要求不降噪/不锐化，但无法从文件核验设置；JPEG 量化表近无损（Y min1/max2/sum86，C min1/max2/sum115） |
| droid | 200→6400 | 4936×3296 一致 | 1.4 s→0.04 s（35×，约 5.13 EV）；f/11 一致 | (0, 0) | 0.94070 | 1.585→2.684 | **1.693×** | 是（同一组安卓玩偶、背景画、地毯） | darktable 2.5.0；X-Trans；JPEG 4:4:4 但量化表明显更粗（Y min2/max19/sum592，C min3/max16/sum891），有损压缩边界更强；中心裁剪纹理较少故噪声比相对小 |
| MuseeL-Bobo-C500D | 100→3200 | 2304×3014 一致 | 4.0 s→0.1 s（40×，约 5.32 EV）；f/11 一致 | (0, 0) | 0.96678 | 1.436→4.328 | **3.015×** | 是（同一面具、展签、墙面与阴影） | darktable 2.7.0；Canon Bayer；JPEG 量化表近无损（Y min1/max2/sum86，C min1/max2/sum115） |

补充实测结论：

- 6 个文件均为 `FFD8` 开头、`FFD9` 结尾，`SOF0(baseline)`、precision=8、3 分量、3 个分量采样均 `1×1`（4:4:4），含 `APP1 Exif`、`APP2 ICC`、`APP0 JFIF`；字节数与 Commons API `size` 逐一相等；尺寸与 API `width/height`、`bitdepth=8` 一致。
- 所有高 ISO 文件的中心裁剪高频残差均高于低 ISO；快门时间按 ISO 比例（约 32×）相应缩短，光圈不变，均值亮度接近（中心裁剪均值差：Pen-pile 6.08、droid 0.40、C500D 0.80 Y 码），支持“同场景、曝光匹配、高 ISO 噪声更高”的配对判断。
- **重要边界**：低 ISO 图不是无噪声 GT（本身仍有 ISO100/200 噪声）；JPEG 是有损 8-bit，噪声与压缩伪影耦合；droid 与 C500D/Pen-pile 的量化表差异说明跨场景压缩边界不一致；配准只验证了中心 384×384、±4 px 整数位移，未做全图亚像素/尺度/透视检验，也没有独立配准真值。
- **ISO 配对不是 ISP 开关**：Pen-pile（ISO100/3200）、droid（ISO200/6400）、MuseeL-Bobo-C500D（ISO100/3200）只是同场景不同 ISO/快门/噪声的两次拍摄，**不是 ISP OFF/ON 开关输出，也不是 A/B 臂**；不得在清单中写 `switch_confirmed = yes`，不得直接当作 `isp_eval run` 的 A/B 输出。若要评估降噪/ISP 效果，必须由外部管线另行生成同源 OFF/ON NV12/PPM 输出；低 ISO 图只能作为较低噪声参考，不能标称无噪声 GT。

### 3.3 NIND 其他格式与未下载的 16-bit PNG

NIND 在 Commons 同时提供 16-bit 无损 PNG（X-T1 的 `XT1_16bit` 等子集）。本次仅通过 Commons API 核对元数据（尺寸、16-bit、字节数、许可、SHA1），**未下载**：其中最小的 16-bit 配对为 `dustyrubberduck` ISO200/ISO6400（27.79 + 30.79 = 58.58 MiB），单个文件普遍 28–145 MiB，体积较大，未纳入本地小样。

| 示例文件（Commons） | 许可（逐文件 API） | 尺寸 | 位深 | 字节数（MiB） | 备注（未下载，仅 API 元数据） |
|---|---|---|---|---|---|
| `NIND_dustyrubberduck_ISO200.png` / `...ISO6400.png` | CC BY 4.0 | 2277×2588 | 16 | 29,137,122（27.79）/ 32,287,858（30.79） | 核对到的最小 16-bit 配对；未下载，本地签名/尺寸未测 |
| `NIND_D60-1_ISO100.png` / `...ISO1037.png` | CC0 | 3080×2046 | 16 | 32,964,452（31.44）/ 36,108,642（34.44） | Peter Wemmert 贡献；CC0；未下载 |
| `NIND_Iain01_ISO200.png` / `...ISO3200.png` | CC0 | 3038×2014 | 16 | 33,767,086（32.20）/ 37,458,287（35.72） | Iain Fergusson 贡献；CC0；未下载 |
| `NIND_BruegelLibraryS1_ISO200.png` / `...ISO6400.png` | CC BY 4.0 | 4936×3296 | 16 | 82,110,567（78.31）/ 90,773,728（86.57） | 未下载 |
| `NIND_sewingmachine_ISO50.png` / `...ISO6400.png` | CC BY 4.0 | 6014×3942 | 16 | 116,583,376（111.19）/ 145,003,151（138.29） | Z6 子集；未下载 |

## 4. 未纳入样本的候选与边界证据

### 4.1 许可清晰但未下载（体积 / 粒度 / 格式）

- **RawNIND**：官方 Dataverse 记录核对结果——标题 “Raw Natural Image Noise Dataset”，作者 Brummer & De Vleeschouwer，v1.0（2025-01-15），数据集级许可 **CC BY-SA 4.0**（<https://creativecommons.org/licenses/by-sa/4.0/>），2845 文件（2840 raw + 1 JPG + 4 元数据）、111.92 GiB、307 场景（`dataset.yaml`：Bayer 196 场景 435 clean + 1739 noisy；X-Trans 111 场景 132 clean + 531 noisy；合计 2837 张登记，另 3 个 raw 未登记在 YAML）、raw 单文件中位 46.86 MiB。`permissions.txt`（141 行）逐场景列出：135 CC0、2 个 CC-BY（`MuseeL-GhyselsHera`、`MuseeL-TinelKoenraad`）、**4 个 fair-use/仅研究**（`MuseeL-AnneBonnet`、`MuseeL-MigQuinet`、`MuseeL-PDelvaux`、`MuseeL-plaster`）；`dataset.yaml` 的 307 场景中有 166 个没有逐场景许可行，只能用数据集级 CC BY-SA 4.0 兜底。结论：许可总体清晰但存在 ShareAlike 与逐场景例外，且 isp-eval 不读 RAW/Bayer、无 sRGB 渲染、单文件过大，故不下载，仅留元数据证据。
- **RELLISUR**：Zenodo 官方 API 记录（`id=5234969`，DOI `10.5281/zenodo.5234969`，v1.0.0，2021-08-23，作者 Aakerberg / Nasrollahi / Moeslund）许可 **CC BY 4.0**，仅 1 个 `RELLISUR.zip`（8,446.29 MiB，MD5 `f3b94e144ffd6ec906cf568c5e7ec00b`），12,750 对图像；无逐图下载、单包体积大、格式/位深未实测，故不下载。
- **PiLLVD**：arXiv 论文核对采集细节（24 序列、4,531 对 RGB 帧、1700×1400–3110×2160、双 Arducam IMX519 + 分光镜、对齐后平均特征位移 0.560 px、参与者同意书为 research purposes）；Zenodo 记录号/CC BY 4.0 仅据第三方引用与索引快照，官方 Zenodo 记录未能直连复核。属动态低光视频而非静态同场景多 ISO；不下载、不纳入样本。

### 4.2 许可不明、仅研究、非商用或不适用（均不纳入样本）

| 候选 | 官方证据 | 许可 / 条款边界 | 为何不纳入 |
|---|---|---|---|
| **SID**（See-in-the-Dark） | [GitHub README](https://github.com/cchen156/Learning-to-See-in-the-Dark)、[项目页](https://cchen156.github.io/SID.html) | 仓库仅写 “MIT License”，是**代码库许可**；未找到独立的图像数据许可声明。README 称 “This is a research project and a prototype…”，并说明模型不适用于相机 ISP 后的 JPG/PNG | 只有 raw short/long exposure（Sony 25 GB、Fuji 52 GB 压缩包），无 sRGB 渲染；README 明示图像 10034、10045、10172 与 GT 存在错位；图像数据许可不明，不能以代码 MIT 代替；不下载 |
| **ELD**（Extreme Low-light Denoising） | [官方仓库](https://github.com/fenghansen/ELD) / [挑战页](https://pbdl-ws.github.io/pbdl2024/Extreme%20Low-Light%20Image%20Denoising/download.html) | 挑战页明示 “for this challenge and research purpose only. Commercial use is not permitted.”；仓库称因商业许可仅发布数据集与预训练模型“for future research”；另有资料称 evaluation purposes only | 仅研究/评估用途，不可商用；10 场景、4 相机；不下载 |
| **DND**（Darmstadt Noise Dataset） | [官网](https://noise.visinf.tu-darmstadt.de/) 与 [许可页](https://noise.visinf.tu-darmstadt.de/license/) | 学术/非学术机构仅**非商业**用途；禁止分发数据集或修改版本（抽象模型/注释等衍生品除外）；使用需引用论文，提交基准需注册单账户 | 真实配对（50 对，4 相机含 Nexus 6P，RAW+sRGB），但许可非商用且禁再分发；GT 参考经过相机位移微调、线性强度缩放与低频偏置去除，非原始无噪声 GT；不下载 |
| **Aydin Example Datasets** | [Zenodo 18686988](https://zenodo.org/records/18686988)（索引快照） | **CC BY 4.0**，29 张示例图，支持无认证逐文件访问；其中如 `newyork_noisy.tif`（1024×1024，float32）由 `newyork.png` 加合成 Poisson+Gaussian 噪声生成 | 噪声为**合成**而非真实传感器噪声，不满足“真实同场景噪声”；不纳入真实噪声样本（如仅需合成自检可另行处理） |
| **SIDD / CRVD** | 既往清单已有 | 本次不重复核对与展开 | 不重复计入主候选，也不新增样本 |

> 另：检索中出现的 Zenodo `SCIMD-6`（16663245，索引显示 CC BY 4.0，6315 张六款手机 RGB 图）为单图采集、非同场景多 ISO/无噪声配对 GT，同样未纳入样本。

## 5. 许可结论与使用义务（逐文件）

1. **样本级结论**：`droid` 两个文件与 `MuseeL-Bobo-C500D` 两个文件 = **CC BY 4.0**，允许商业使用、改编、再分发；需保留署名、许可链接，并注明是否修改；无 ShareAlike。`Pen-pile` 两个文件 = **CC0 1.0**，无强制署名/许可链接义务，可商用/改编/再分发；建议保留礼貌署名。六文件均来自 Wikimedia Commons 原图页，未修改原图。
2. **NIND 逐文件原则**：NIND 在 Commons 由不同作者/贡献者上传，许可**逐文件不同**（CC BY 4.0 / CC0 等），不能把数据集页或代码仓库许可当成整库统一许可；使用任何未在本次清单中的 NIND 文件前，必须重新读取该文件页的许可与作者。RawNIND 的 `permissions.txt` 也显示存在仅研究/合理使用的艺术品场景，不得与 NIND 自由场景混用。
3. **RawNIND 风险**：数据集级 CC BY-SA 4.0 含 ShareAlike（再分发改编 raw 需同许可），且 `permissions.txt` 有 4 个仅研究场景、2 个 CC-BY 场景、166 个场景无逐场景行；如未来要引入 raw 样本，须逐场景筛选并做法务确认，不得整库打包再分发。
4. **代码许可 ≠ 数据许可**：SID 的仓库 MIT 不作为图像数据许可；本次 NIND 样本许可全部来自 Commons 文件页/API 的 `LicenseShortName`/`LicenseUrl`，未引用 NIND 代码仓库或数据方脚本的许可。
5. **本仓库义务**：原始 JPEG/PNG/RAW 及任何转换产物（PPM/NV12/裁剪/预览）均不得入 Git；`build/external/noise/` 已被 `.gitignore` 的 `/build/` 忽略。本页与 CSV 仅记录元数据、校验值和许可，不包含绝对路径。

## 6. 可用模块与只读接入边界

- `isp_eval run` 当前只接受 **NV12 8-bit** 或 **PPM P6 RGB8**，不读取 JPEG/PNG/RAW，不实现 ISP，不将 RAW/JPEG 转成 NV12/PPM；使用 NIND 需要下游在外部完成解码/转换，转换产物留在忽略目录且不入 Git。
- 与噪声最相关的现有模块约束（详见 `docs/image-input.md` §4 与各模块专页）：
  - `luma_nr`：NV12 单帧（可预热），无参考；需 ≥1 个平坦 `primary`（空间纹理 ≤24 Y、裁切 ≤50%、每 ROI ≥3×3）与 ≥1 个有纹理 `guard`；只分析 Y 平面。
  - `chroma_nr`：NV12 单帧（可预热），无参考；UV 平坦 `primary`（纹理 ≤20 C）与饱和彩边 `guard`。
  - `sharpness`：NV12 单帧（可预热），无参考；边缘 `primary` 与 `guard`。
  - `3dnr`：NV12 时序，`frame_count >= 2`；依赖帧间时域噪声/运动证据，**单张静态 NIND 图不能直接作为 3DNR 输入**，需要外部构造多帧序列。
  - `demosaic`（PPM + `ref.full_color` 同宽高）、`ccm`（NV12 或 PPM）与 `hsv`/`saturation`（NV12）需 `ref.color_chart`（PPM 单帧 + 网格），以及 v0.4 目标参考模块（NV12 + PPM `ref.*` 单帧：`color_to_gray`/`contrast_brightness`/`gamma`/`adaptive_gamma`/`color_transform`/`dehaze`/`temperature_compensation`）需要独立 `ref.*` 与专用 ROI；NIND 低 ISO 图只能作为“较低噪声参考”，不能标称无噪声 GT，且需符合各模块 A/B 同源、同尺寸、同帧要求。
- 本次未运行 `isp_eval`，也未生成任何 OFF/ON 输出或清单；上述样本仅为后续外部管线/只读研究提供输入素材与许可依据。

## 7. 未测项与失败证据汇总

- **未测**：16-bit NIND PNG 未下载，无本地文件签名/尺寸/SHA256；RawNIND、RELLISUR、PiLLVD、SID、ELD、DND、Aydin 均未下载本地样本；未做全图配准/亚像素位移/尺度/透视检查，未计算 PSNR/SSIM 或噪声模型（因缺少 clean GT 且不属于本次核对范围）；未验证 Pen-pile 的 Lightroom 降噪/锐化开关；未验证 NIND 全库所有文件的许可（仅逐文件核对了本次 6 个样本与 API 示例）；PiLLVD 官方 Zenodo 许可未直连复核。
- **下载失败/限制证据**：NIND 6 个 8-bit 文件全部成功（HTTP 200，无重试、无截断，SHA1 与 Commons API 完全一致）；16-bit PNG 未下载的原因是体积较大（最小配对 58.58 MiB，单个文件普遍 28–145 MiB）；RELLISUR 为单个 8.25 GiB ZIP、无逐图；RawNIND 单文件中位 46.86 MiB 且为 raw、无 sRGB、isp-eval 不读 RAW/Bayer；RawNIND 4 个场景许可为仅研究/合理使用；SID/ELD/DND 许可非商用或不明；PiLLVD 为视频且许可/同意边界未完全核实。
- **网络合规**：所有下载均无认证、未绕过限制、未下载可执行程序、未运行数据方脚本、未安装软件包；只保存了公开静态 JPEG 小样、公开元数据/许可文本与本地派生预览；直接下载实测 51.36 MiB。

## 8. 复现线索

- NIND 数据集页固定版本：<https://commons.wikimedia.org/w/index.php?title=Natural_Image_Noise_Dataset&oldid=578183866>；文件元数据 API：`https://commons.wikimedia.org/w/api.php?action=query&format=json&formatversion=2&prop=imageinfo&iiprop=url|size|mime|sha1|bitdepth|timestamp|user|extmetadata&titles=...`。
- 原图直链与 SHA1 见 §3.1 与 `datasets/catalog/noise.csv`；下载校验：本地 SHA1 与 Commons API `sha1` 比对，本地 SHA256 记录在 CSV，字节数与 API `size` 比对。
- RawNIND：<https://dataverse.uclouvain.be/api/datasets/:persistentId/?persistentId=doi:10.14428/DVN/DEQCIM>；`permissions.txt`（datafile 11614）、`dataset.yaml`（datafile 30027）。
- RELLISUR：<https://zenodo.org/api/records/5234969>；SID：<https://github.com/cchen156/Learning-to-See-in-the-Dark>；ELD：<https://github.com/fenghansen/ELD>；DND：<https://noise.visinf.tu-darmstadt.de/license/>；PiLLVD：<https://arxiv.org/html/2611.16515>。
- 本地复核脚本与日志（不入 Git，位于忽略目录）：`build/external/noise/meta/inspect_jpeg.py`、`parse_exif.py`、`measure_pair.py`、`jpeg_inspect.json`、`exif.json`、`pair_measure.json`、`download_log.csv`。
