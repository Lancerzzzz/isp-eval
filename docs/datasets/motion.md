# 外部数据 2｜运动、拖影与时序可用的视频集

> 范围：只调研、核验并记录**既有外部数据源**及其许可、格式、可获取性与小样，用于仓库现有 `3dnr` 输出域评估（`docs/3dnr.md`）的漏检/误判测试设计；不修改产品、构建配置或评估逻辑。核验日期：**2026-12-26**。所有来源均取自作者/数据页/原始许可文件，未用聚合站结论替代原始许可。
>
> 小样只放在忽略目录 `build/external/motion/`（`.gitignore` 忽略 `/build/`），**不提交媒体、个人路径或生成物**。

> 统一归档：跨域入口见 [README.md](README.md)，逐文件汇总见 [`../../datasets/catalog/samples.csv`](../../datasets/catalog/samples.csv)；独立核验副本见已忽略的 `build/external/verified/motion/`。

**取样判定标准**：① 许可明确开放且允许商用/改编/分发（CC BY/CC0、显式 public domain 或明确 No Copyright/No restrictions）；② 无音频的 YUV/Y4M 或逐帧图像；③ 无需登录；④ 真实运动、尽量有静态参照与可截取的连续少数帧；⑤ 内容、格式、帧数、许可与署名可核验。不满足者只记录，不取样。

## 1. 结论摘要

| 候选组 | 作者/提供方 | 许可（原始数据页/许可文件） | 规格与原始格式 | 调研结论 |
|---|---|---|---|---|
| **UVG-VCM** | Tampere University Ultra Video Group：T. Partanen, M. Anttila, R. Kortelahti, G. Gautier, A. Mercat, J. Vanne | **CC BY 4.0**（数据与标注；仓库代码为 BSD-3-Clause-Clear） | 20 段无压缩 YUV：15 段 4K/60fps/16-bit/4:4:4 实拍、3 段 4K/60fps/8-bit/4:4:4 合成、2 段 1080p/30fps/8-bit/4:2:2 立体实拍；无音轨 | **接受**。取 2 个 1080p 实拍场景（UnderPark、AuditoriumWalk 左目）各 6 帧；4K 16-bit 受单帧 49.8 MB 与格式限制未取样 |
| **UVG 4K Dataset**（其他 UVG 系列） | Tampere University Ultra Video Group：A. Mercat, M. Viitanen, J. Vanne | **CC BY-NC 3.0**（16 段逐项均为同一许可，版权 Digiturk） | 详细页写 4096×2160/4:4:4/16-bit RAW，下载链接却是 3840×2160/4:2:0/8 或 10-bit `.7z`，页面元数据自相矛盾 | **拒绝取样**（非商用） |
| **UVG-VPC / UVG-VM / UVG-GS** | Tampere University Ultra Video Group | Material Transfer Agreement：仅限非商业科研与 MPEG/3GPP 标准化 | 点云/网格/高斯泼溅，非 YUV/Y4M 视频帧 | **拒绝**（非商用且非 3DNR 视频输入） |
| **UVG-CWI-DQPC** | Tampere University Ultra Video Group + CWI | 页面链接 `UVG-CWI-DQPC_LICENSE_AGREEMENT.pdf`；本地 `pdftotext` 无法提取文字（扫描型 PDF），条款未能核验 | 双质量点云，非视频帧 | **拒绝**（未核验/非视频） |
| **Xiph Derf：显式 public domain** | Xiph.org Derf's Test Media Collection | 页面逐项标注 **public domain**（FourPeople、Johnny、KristenAndSara、vidyo1、vidyo3、vidyo4） | Y4M 1280×720/60fps/4:2:0/8-bit（`C420jpeg`），无音轨 | **接受**。取 FourPeople、Johnny 各 6 帧（帧 0–5） |
| **Xiph Derf：TUM readme “No restrictions / No Copyright”** | 1080p：TUM/Taurus Media Technik；720p：SVT（两项 readme 均声明无版权、无使用限制） | ReadMe_1080p.txt / ReadMe_720p.txt：**No restrictions；No Copyright**（11 段） | Y4M 4:2:0/8-bit；1080p25 7 段、720p50/59.94 4 段，无音轨 | **接受**。取 `pedestrian_area` 4 帧（帧 0–3） |
| **Xiph Derf：其余序列** | 各序列版权人/机构（Netflix、Amazon、NTIA、SVT、HDgreetings、ITU 相关公司、游戏厂商等） | 逐项核查：CC BY-NC-ND 4.0（19+1+1）、research only、standards only、fair use、或无显式许可（仅技术 readme） | Y4M/MOV 等 | **拒绝取样**（非商用/限制用途/许可不明），详见 §3 |
| **CC BY 开放实拍视频：Tears of Steel** | Blender Foundation / Mango 项目（实拍+VFX 短片） | **CC BY 3.0**（官方 about 页明确允许商用重用，需保留署名/片尾） | 官方下载仅 MOV/MKV/WebM/DCP，均含音轨；未找到未压缩 YUV/Y4M 或帧序列 | **仅记录，不取样**（无无音轨 YUV/帧序列；编码视频含声轨） |
| **DAVIS 2016/2017** | Perazzi、Pont-Tuset、Caelles 等（ETH Zurich / Edinburgh 等） | 官方下载页未声明数据集帧许可；`fperazzi/davis` README 的 BSD 声明位于代码仓库 | JPEG 逐帧图像 + PNG mask，无音轨 | **拒绝**（帧数据许可不明确） |

**可用小样共 5 个文件、5 个不同场景**（UnderPark、AuditoriumWalk、FourPeople、Johnny、pedestrian_area；覆盖室内车库、礼堂、演播室与步行街）：3 个来源族（UVG-VCM CC BY 4.0、Xiph 显式 public domain、TUM 无版权 Y4M），合计 **78,797,050 B（75.15 MiB）**。样本路径与 SHA-256 见 §5。

---

## 2. UVG 系列逐项核验

### 2.1 UVG-VCM（重点候选）

| 项 | 核验结果 |
|---|---|
| 数据页/仓库 | <https://ultravideo.fi/UVG-VCM/>；<https://github.com/ultravideo/UVG-VCM>；`sequences.csv`；页面与仓库 README 均声明 **videos and annotations released under CC BY 4.0** |
| 许可链接 | 数据与标注：<https://creativecommons.org/licenses/by/4.0/>；仓库代码 `LICENSE`/GitHub API 为 **BSD-3-Clause-Clear**（仅代码，不覆盖视频数据） |
| 作者/引用 | Ultra Video Group, Tampere University；T. Partanen, M. Anttila, R. Kortelahti, G. Gautier, A. Mercat, J. Vanne，QoMEX 2026，DOI <https://doi.org/10.1109/QoMEX69967.2026.11618360>；页面要求使用数据集须引用该论文 |
| 版本 | 页面最后修改 **2026-12-14**；页面注明 2026-11 标注大幅修订，标注文件带 v1.0/v1.1；仓库 README/sequences.csv 于 2026-12-26 核验 |
| 组成与尺寸/位深 | README 与 CSV：20 段、共 10,930 帧（按 CSV）：15 段实拍 3840×2160/60fps/16-bit/4:4:4（70–1140 帧）、3 段合成 3840×2160/60fps/8-bit/4:4:4、2 段立体 1920×1080/30fps/8-bit/4:2:2（各 300 帧）。网页面板列出 21 个卡片，多出 `ParkingGarage300`（300 帧，疑为 ParkingGarage 的 300 帧切片，不在 sequences.csv 的 20 段内） |
| 原始格式与布局 | 原始 YUV 文件（`.yuv`，无头、无音轨）。两个立体 1080p 文件实测为 **平面 YUV 4:2:2 8-bit**（`yuv422p` 解码正常、预览画面正确），单帧 4,147,200 B，整文件 1,244,160,000 B=300×4,147,200 B。README 自己仍有 `TODO: file naming/layout ... checksum file location`，4K 16-bit 的平面/打包、端序、对齐未文档化 |
| 线性/量程/矩阵 | 数据页、README、序列 CSV 均**未声明 range/matrix 或 transfer**。抽样实测：两个 1080p 样本 Y 码值覆盖 0..255（UnderPark 每帧 256 个码值；AuditoriumWalk 约 251–253 个），U/V 均值约 111–137，不能仅凭此断定 full/limited 或 BT.601/709；接入 NV12 manifest 前必须核对并显式声明，不得猜测 |
| 完整帧率是否可靠 | 原始 YUV 无时间戳/帧率头；30fps/60fps 仅为页面/CSV 名义值。抽样立体两段由 Content-Length 与单帧字节数可精确证实为 **300 帧**；是否存在丢帧/重复帧无法由裸流证明。4K 实拍为名义 60fps |
| 能否改编/商用/分发 | **可以**（CC BY 4.0）：商用、改编、再分发均允许，需署名、附许可链接、注明是否修改；页面要求引用论文。页面称人脸/车牌在无授权时已做遮罩/匿名化 |
| 元数据一致性发现 | ① 页面/文件名/HTTP Content-Length（7,464,960,000 B = 300 × 24,883,200 B）表明 `SyntheticAerial` 为 **300 帧**，但 README/sequences.csv 写 600 帧（10.0 s）；② 页面 21 个序列卡片与 sequences.csv 的 20 行差异如上；③ 未发现页面/仓库提供公开的 MD5/SHA-256 校验文件 |
| 适合 3DNR 的现实素材 | 静态机位实拍（按 sequences.csv `camera_motion=Static`）：HighwayView、FloorballTrain、VolleyballGame、JobFair、CarPark、ParkingGarage、KartingTime（另有合成 SyntheticCity 静态）；移动/摇镜：FloorballGame、SpotRobot、WinterDrive、HighwayDrive、TrafficLights、OfficeWalk、BoatReverse、CampusView、UnderPark、AuditoriumWalk、合成 Aerial/Drone。后续若放宽大小/格式，优先静态机位 4K 实拍用于 3DNR 覆盖测试（需外部转 8-bit NV12 并标注改动） |

**未取 4K 的原因**：4K/16-bit/4:4:4 单帧 3840×2160×3×2 = **49,766,400 B**，3 帧即约 142.4 MiB，体积很大；且现有 `3dnr` 只接受 NV12 8-bit，16-bit 4:4:4 无法直接输入。4K 合成 8-bit 4:4:4 单帧 24,883,200 B，但为合成内容且本次只取真实运动小样，未取。

### 2.2 其他 UVG 系列逐项许可

| 数据集 | 序列/格式 | 原始许可证据与链接 | 商用/改编/分发 | 结论 |
|---|---|---|---|---|
| **UVG 4K Dataset** | 16 段 4K：Beauty、Bosphorus、HoneyBee、Jockey、ReadySetGo、ShakeNDry、YachtRide、CityAlley、FlowerFocus、FlowerKids、FlowerPan、Lips、RaceNight、RiverBank、SunBath、Twilight | 数据页 <https://ultravideo.fi/dataset.html>（最后修改 2026-08-14）每个序列的 **License** 项均指向 <http://creativecommons.org/licenses/by-nc/3.0/deed.en_US>，**Copyright** 均指向 Digiturk；共 16/16 项相同。GitHub <https://github.com/ultravideo/UVG-4K-Dataset> 仅 README 描述 | **不可商用**；仅非商业 CC BY-NC 3.0（署名、非商业）；改编/分发仅限非商业 | 拒绝；且详情写 4096×2160/4:4:4/16-bit RAW，而下载链接为 3840×2160/4:2:0/8 或 10-bit YUV `.7z`（名与详情矛盾），未取样 |
| **UVG-VPC** | 12 段/25fps 体素化点云 | 页面 <https://ultravideo.fi/UVG-VPC/>（修改 2026-06-30）；`UVG-VPC_LICENSE_AGREEMENT.pdf` 正文（已提取）：*Dataset can only be used for non-commercial research purposes and MPEG/3GPP standardization efforts.* | 不可商用；仅限非商业科研与标准化，改编/分发受 MTA 限制 | 拒绝（非视频帧输出） |
| **UVG-VM** | 12 段/25fps 体素化网格 | 页面 <https://ultravideo.fi/UVG-VM/>（修改 2026-06-30）；`UVG-VM_LICENSE_AGREEMENT.pdf` 同样为 Material Transfer Agreement，Purpose 限非商业科研与 MPEG/3GPP 标准化 | 同上 | 拒绝（非视频帧） |
| **UVG-GS** | 高斯泼溅序列 | 页面 <https://ultravideo.fi/UVG-GS/>（修改 2026-06-30）；`UVG-GS_LICENSE_AGREEMENT.pdf` 同样 Purpose 限非商业科研与 MPEG/3GPP 标准化 | 同上 | 拒绝（非视频帧） |
| **UVG-CWI-DQPC** | 12 段动态双质量点云 | 页面 <https://ultravideo.fi/UVG-CWI-DQPC/>（修改 2025-10-01）要求先读 `UVG-CWI-DQPC_LICENSE_AGREEMENT.pdf`；本地 `pdftotext` 无文字输出（疑为扫描/图像型 PDF），未核验具体条款；页面提供 `curl ... | bash` 脚本，本次调研未运行 | 未核验 | 拒绝（许可未核验且非视频帧） |

---

## 3. Xiph Derf 单序列版权逐项核验

来源：**Xiph.org Video Test Media [derf's collection]** <https://media.xiph.org/video/derf/>（无数据集版本号；各文件 Last-Modified 不同；核验日期 2026-12-26）。页面声明：

- 除非另有说明，均为未压缩 **YUV4MPEG（Y4M）**；
- *“Some encoding parameters such as framerate that were missing from the raw data have been guessed or inferred, and may be incorrect.”*（帧率可靠性明确保留）；
- *“All sequences ... are believed to be freely redistributable. When available, the appropriate copyright information is included. Some may impose additional restrictions or limitations. See the appropriate copyright file for details.”*
- 页面自身信念不是许可；下表按每个序列的链接/copyright 文件分组，**逐项核验**（共解析 118 个序列条目）。

### 3.1 逐序列/逐组许可汇总（118 项）

| 组（数量） | 序列 | 版权/许可证据 | 商用/改编/分发 | 处理 |
|---|---|---|---|---|
| **显式 public domain（6）** | FourPeople、Johnny、KristenAndSara、vidyo1、vidyo3、vidyo4 | Derf 页面逐项标 `public domain`，无单独版权文件；作者/版权人未在页面列名（FourPeople 画面可见 Vidyo 品牌横幅） | 商用/改编/分发：页面标 public domain，**可以**，但画面内第三方品牌/商标不属于版权授权范围，残留商标风险需注意 | **接受取样**（FourPeople、Johnny） |
| **TUM readme：No restrictions / No Copyright（11）** | 1080p：blue_sky、pedestrian_area、riverbed、rush_hour、station2、sunflower、tractor；720p：mobcal、parkrun、shields、stockholm | `ReadMe_1080p.txt`、`ReadMe_720p.txt`（Xiph 镜像）明确 `Restrictions of use: No restrictions`、`Copyright: No Copyright`；1080p 为 TUM/Taurus Media Technik，720p 为 SVT/Lars Haglund；均 4:2:0 8-bit Y4M；1080p25（BT.709/SMPTE 274M），720p50（SMPTE 296M）。720p readme 注 `720p50_stockholm_ter` 因坏像素暂时移除，Derf 实际挂 `720p5994_stockholm_ter` | 商用/改编/分发：**可以**（无版权、无使用限制），建议保留 readme 出处说明 | **接受取样**（pedestrian_area） |
| NTIA/ITS research only（8） | aspen、controlled_burn、red_kayak、rush_field_cuts、snow_mnt、speed_bag、touchdown_pass、west_wind_easy | `HDTV_Readme.txt`：NTIA/ITS（美国联邦机构）所有，1080p30 采集，*may be used for research purposes, only*，需保留声明 | 不可商用；仅研究 | 拒绝 |
| SVT MultiFormat standards only（5） | crowd_run、ducks_take_off、in_to_tree、old_town_cross、park_joy | `SVT_MultiFormat_v10.pdf` §2：版权归 Sveriges Television AB，仅可用于 *developing, testing and presenting technology standards*；可免费完整/部分分发但须附文档 | 不可一般商用；仅标准开发/测试/展示 | 拒绝 |
| HDgreetings research only（3） | dinner、factory、life | `www.hdgreetings.com/copyright.txt`：版权归 HDgreetings，仅 benchmark/research/testing | 不可商用 | 拒绝 |
| ITU 派生：逐序列版权文件（7） | bowing、pamphlet（Fujitsu）；deadline、paris、students（PictureTel）；mad900（VTEL）；sign_irene（Swedish Educational Broadcasting Company） | Fujitsu：仅 research purpose、免费分发、须附声明、改动须标注；PictureTel：允许免费 use/copy/distribute/modify，须附声明/校验程序/改动标注（商用未明确许可）；VTEL：visual processing algorithm research；Irene：仅限聋人产品研发，商业产品须另行许可 | 均非明确可商用；PictureTel 亦带免费分发限制，不作商用素材 | 拒绝 |
| TNT/TU Hannover notice（3） | city、crew、harbour | `copyright_notice_v1.04.txt`：版权归各所有者（ABC/NASA/BBC/Demografx 等），仅可用于 developing/testing/promulgating technology standards | 不可商用 | 拒绝 |
| Netflix CC BY-NC-ND 4.0（19） | Chimera 9 段（Aerial、DinnerScene、RollerCoaster、BarScene、DrivingPOV、ToddlerFountain、Dancers、PierSeaside、WindAndNature）+ El Fuente 10 段（Boat、FoodMarket、Tango、BoxingPractice、Narrator、TunnelFlag、Crosswalk、RitualDance、FoodMarket2、SquareAndTimelapse） | 抽查 `ElFuente/Netflix_Boat_Copyright.txt` 与 `Chimera/Netflix_Areal_Copyright.txt`：4096×2160/10-bit/4:2:0 BT.709/59.94fps，版权 Netflix Inc.，**CC BY-NC-ND 4.0** <http://creativecommons.org/licenses/by-nc-nd/4.0/>。注意：Derf 页面把 Aerial 链接写成 `Netflix_Aerial_Copyright.txt`（HTTP 404），目录实际文件为 `Netflix_Areal_Copyright.txt` | 不可商用、不可改编（ND） | 拒绝 |
| Amazon CC BY-NC-ND 4.0（1） | amazon_hdr_education_reel | `amazon_hdr_education_reel_final_121715_license.txt`：CC BY-NC-ND 4.0，3840×2160/10-bit 4:2:2 BT.2020-NCL/23.97fps，19 GB ProRes | 不可商用/改编 | 拒绝 |
| Meridian CC BY-NC-ND 4.0（1） | Meridian | `license.txt`：Attribution-NonCommercial-NoDerivatives 4.0 International；4:2:2 Level 5 IMF 96 GB | 不可商用/改编 | 拒绝 |
| Twitch 游戏录制（10） | CSGO、DOTA2、EuroTruckSimulator2、Fallout4、GTAV、Hearthstone、MINECRAFT、RUST、STARCRAFT、WITCHER3 | `twitch/copyright.txt`：录制本身放入 public domain，但 *may contain copyrighted work which can only be used in compliance with fair use* | 游戏画面版权不清，非干净可商用 | 拒绝 |
| Blender/开源电影（4） | sintel_trailer、big_buck_bunny、elephants_dream、sita_sings_the_blues | Sintel：<https://durian.blender.org/sharing/> CC BY 3.0（含商用）；Big Buck Bunny：<https://www.bigbuckbunny.org/about/> CC BY 3.0；Elephants Dream：orange.blender.org blog 为 Creative Commons Attribution（抓取页未写版本号）；Sita：sitasingstheblues.com 为 CC0/公有领域贡献，但注明歌曲有各自许可 | 允许（署名；Sita 歌曲需注意）；**均为动画非实拍**，且 `.y4m.xz` 4.7–341 GB、体积巨大 | 仅记录，不取样 |
| **无显式许可（40）** | akiyo, bridge_close, bridge_far, bus, carphone, claire, coastguard, container, flower, flower_garden, football (a), football (b), foreman, galleon, garden, grandma, hall_objects, hall_monitor, highway, husky, ice, intros, miss_am, mobile, mobile_calendar, mother_daughter, mthr_dotr, news, salesman, silent, soccer, stefan, suzie, tempete, tennis, trevor, tt, vtc1nw, washdc, waterfall | 页面仅链接技术 readme（`README.sequences`、`www.cipr.rpi.edu/.../README`、`mobile_cif.txt`）或 nothing；这些 readme 只列分辨率/帧数/采样，无版权/许可条款。Derf 总声明只是“believed to be freely redistributable” | 无法确认可商用/可改编 | 拒绝 |

### 3.2 public domain 与 TUM 组的关键核验细节

- **Y4M 头/帧数**：FourPeople、Johnny（以及抽查的 vidyo1）文件头 59 B：`YUV4MPEG2 W1280 H720 F60:1 Ip A0:0 C420jpeg XYSCSS=420JPEG`；帧记录 6 B `FRAME\n` + 1,382,400 B YUV（4:2:0 8-bit）。6 个 public domain 文件 HTTP Content-Length 均为 **830,826,065 B**，按 `(830,826,065−59)/1,382,406 = 601` 为 **601 个完整帧**，但页面文字标 **600 frames**——两者不一致，实际使用应以解析为准（本次仅取帧 0–5）。
- **Two identical first frames**：FourPeople 与 Johnny 的抽样帧 0→1 逐像素 Y 完全相同（MAE=0.000），真实运动从帧 1→2 开始；设计 3DNR 测试/选择 `start_frame` 与 `warmup_frames` 时须注意，不能把帧 0–1 的零帧差误当“运动已覆盖”。
- **TUM pedestrian_area**：Y4M 头 36 B：`YUV4MPEG2 W1920 H1080 F25:1 Ip A1:1`（无 `C` 标签，按 YUV4MPEG2 默认 4:2:0 8-bit 处理）；`36 + 375×(6+1920×1080×1.5) = 1,166,402,286 B` 与 Content-Length 完全吻合，375 帧与 Derf 页面一致。ReadMe_1080p.txt：25 fps progressive、1920×1080、4:2:0、ITU Rec BT.709 (SMPTE 274M)、No restrictions / No Copyright。
- **Y4M 线性/量程**：Y4M 头不含 range/matrix；FourPeople/Johnny 实测 Y 码值 16–236（limited 特征明显但源未声明），pedestrian_area 实测 Y 25–225（readme 写 BT.709，但未写 full/limited）；接入 manifest 前需按源与转换链显式确定，不能仅凭样本极值断言。
- **校正/来源备注**：Derf 说明部分序列由 8-bit RGB 或 16-bit linear RGB 经 `rgb2yuv`/`sgi2yuv` 转换，转换舍入依平台而异；TUM readme 记录原始为 Sony HDW-F900 磁带/DVS 转 4:2:0，因此这些素材**不是同源 ISP OFF/ON 输出**，只可作为原始场景输入。
- **版本/日期与逐项深度**：Derf 无数据集版本号；抽样源文件 HTTP Last-Modified：FourPeople（2015-11-24 21:16:36 GMT）、Johnny（2015-11-24 21:16:43 GMT）、pedestrian_area（2009-02-16 18:21 GMT）。public domain/TUM 组逐项核对到文件规格与 readme；其余拒绝组为许可优先核验，未逐一做帧级解码与 range/矩阵实测，已在 CSV 标注未验证。

---

## 4. CC BY/CC0 开放实拍视频与公共领域未压缩素材

### 4.1 明确可商用的 CC BY 实拍视频

1. **UVG-VCM 实拍序列**（CC BY 4.0，见 §2.1）：15 段 4K 实拍 + 2 段 Full HD 立体实拍，作者、版本、许可、格式、线性/量程与限制齐全；**已取样 2 场景**。在本次调研中，这是唯一同时满足“实拍、明确 CC BY 4.0、可直接拿原始无压缩 YUV、无需登录”的候选。
2. **Tears of Steel**（Blender Foundation / Mango，CC BY 3.0）：官方 <https://mango.blender.org/about/> 明确 *“licensed as Creative Commons Attribution 3.0 ... share and show the film freely ... keep the credit scroll”*，CC BY 3.0 允许商用改编/分发（需署名/保留片尾）；<https://mango.blender.org/download/> 只提供 MOV/MKV/WebM/DCP（约 365 MB–14 GB，均含音轨、字幕）与不同渲染版本（新版 4K rendered / first HD rendered），**没有未压缩 YUV/Y4M 或逐帧序列下载**；按“无音频 YUV/Y4M 或逐帧图像”约束不下载、不取样。仅作为“明确可商用 CC BY 实拍”元数据候选记录。
3. **开源电影（动画、非实拍）**：Sintel（CC BY 3.0）、Big Buck Bunny（CC BY 3.0）、Sita Sings the Blues（CC0/PD，歌曲有各自许可）有 Xiph Y4M（无音轨）但为动画且 `.y4m.xz` 4.7–341 GB；Elephants Dream（CC Attribution）亦为动画；不满足“实拍”且无取样必要，仅按 §3 记录。
4. **DAVIS**：官方 <https://davischallenge.org/davis2017/code.html> 列出 480p/全分辨率 JPEG 帧 ZIP，引用论文但**未声明数据许可**；<https://github.com/fperazzi/davis> README 写 “DAVIS is released under the BSD License [see LICENSE for details]”，但该仓库是评测代码且本次未取到 LICENSE 正文（raw 返回空）；代码许可不能自动等同于视频帧许可，因此拒绝作为商用小样，仅记录。

### 4.2 公共领域/无版权未压缩逐帧素材

- **Xiph Derf public domain 6 段**：Y4M 未压缩逐帧（1280×720/60fps/4:2:0/8-bit），已取样 FourPeople、Johnny。适合无压缩时序测试；注意首两帧相同与页/实际 600/601 帧差异。
- **Xiph Derf TUM 11 段**：Y4M 未压缩逐帧（1080p25 / 720p50-59.94，4:2:0/8-bit），readme 明确 **No restrictions / No Copyright**；已取样 pedestrian_area（静态机位行人，4 帧）。这是本次调研中**最适合静态背景+真实运动 3DNR 测试**的公共领域候选。
- **Derf Twitch 10 段**：录制标 public domain 但游戏内容仅 fair use，**不算干净公共领域素材**。
- **UVG-VCM 4K** 不是公共领域，而是 CC BY 4.0；**不得**与公共领域混淆。

---

## 5. 小样获取、核验与复验

### 5.1 已获取并保留的样本（均在忽略目录，不入库）

| # | 相对路径（分域原路径；统一核验副本见 `build/external/verified/motion/`） | 内容/场景 | 格式（实测） | 帧数 | 字节数 | 源文件总字节 | 请求 Range | SHA-256 |
|---|---|---|---:|---:|---:|---:|---|---|
| 1 | `build/external/motion/uvg_vcm/UnderPark_left_1920x1080_30fps_yuv422_8bit_frames0000-0005.yuv` | UVG-VCM UnderPark 左目：地下车库车辆/立柱，带运动 | 原始平面 YUV422P 8-bit，无头无音轨 | 6（帧 0–5） | 24,883,200 | 1,244,160,000 | `bytes=0-24883199`（偏移 0） | `9a8240a7659d0b7d7f88ac1aa1b363fb805c8502e21c6339bac7df2ee182cb8d` |
| 2 | `build/external/motion/uvg_vcm/AuditoriumWalk_left_1920x1080_30fps_yuv422_8bit_frames0000-0005.yuv` | UVG-VCM AuditoriumWalk 左目：礼堂座椅/过道，带运动 | 原始平面 YUV422P 8-bit，无头无音轨 | 6（帧 0–5） | 24,883,200 | 1,244,160,000 | `bytes=0-24883199`（偏移 0；分两段续传：0–22,607,934 与 22,607,935–24,883,199，合并后大小一致） | `57a9192366f10c9a781a869214910aa9670857a1af054f6e4a31040f9dc4022a` |
| 3 | `build/external/motion/xiph_derf/FourPeople_1280x720_60_frames0000-0005.y4m` | FourPeople：四人视频会议场景，固定背景/人物动作 | Y4M `C420jpeg` 4:2:0 8-bit，无音轨 | 6（帧 0–5） | 8,294,495 | 830,826,065 | `bytes=0-8294494`（偏移 0） | `5cd408d98b1cf1c06d41fa6797c0f1c7bb92b7b279c85194148ffd807296bb2c` |
| 4 | `build/external/motion/xiph_derf/Johnny_1280x720_60_frames0000-0005.y4m` | Johnny：单人固定机位场景，背景有运动海报/人物动作 | Y4M `C420jpeg` 4:2:0 8-bit，无音轨 | 6（帧 0–5） | 8,294,495 | 830,826,065 | `bytes=0-8294494`（偏移 0） | `2e4c9a3881c91ad8e652ee34feafa0a053214b2c210dd6a786081e5c41288704` |
| 5 | `build/external/motion/xiph_derf/pedestrian_area_1920x1080_25fps_tum_frames0000-0003.y4m` | TUM pedestrian_area：静态机位步行街，行人近距离运动 | Y4M（无 C 标签，默认 4:2:0）8-bit，无音轨 | 4（帧 0–3） | 12,441,660 | 1,166,402,286 | `bytes=0-12441659`（偏移 0） | `d17d67b6ee05918f00f2d21b9dd5ef892e1e6333faf066cd8051c848c9256264` |

**样本下载总量**：78,797,050 B（75.15 MiB）；加许可证/索引/PDF 元数据约 3.3 MB，总网络下载约 82 MB（约 78 MiB）；未下载任何完整大文件，未取任何带音轨视频/音乐，未运行网站下载脚本，未绕过登录（ITU 原站需登录的条目仅使用 Xiph 镜像公开 copyright 文本，未取媒体）。

### 5.2 内容/格式/帧数/校验核验结果

| 样本 | 非 HTML/魔数检查 | 格式与帧数检查 | 帧级统计（Y 码值） |
|---|---|---|---|
| UnderPark | 无头裸流，首段非 HTML；`ffmpeg -pix_fmt yuv422p` 解码并目视检查两张预览（车库车辆/立柱画面正常） | 24,883,200 / 4,147,200 = 6 帧，无余字节；与源 300 帧整除 | 每帧 Y min=0、max=255、mean≈70.7–71.8、std≈41.9–42.2；相邻帧 Y MAE 8.65–10.19；|ΔY|≥8 像素占 41.8%–46.0%；|ΔY|<8 静态控制占 54.0%–58.2%（1→2 等） |
| AuditoriumWalk | 同上；解码预览为礼堂内部画面正常 | 24,883,200 / 4,147,200 = 6 帧；合并后与范围总长一致 | Y min=0–5、max=255、mean≈122.7–122.8、std≈45.2；Y MAE 7.11–8.00；|ΔY|≥8 占 36.3%–38.2%；|ΔY|<8 占 61.9%–63.7% |
| FourPeople | 首字节 `YUV4MPEG2`，非 HTML；ffmpeg 解码预览正常 | 头 59 B + 6×(6+1,382,400)=8,294,495 B，逐帧 `FRAME\n` 头均正确且精确到文件尾；页面标 600 帧但源文件按长度为 601 帧 | Y min=16–17、max=235–236（limited 特征）；帧 0–1 相同（MAE 0）；1→2..4→5 Y MAE 1.82–1.84；|ΔY|≥8 占 1.85%–1.98%；|ΔY|<8 占 98.0%–98.2%（静态背景充足） |
| Johnny | 首字节 `YUV4MPEG2`，非 HTML；解码预览正常 | 同上：8,294,495 B、6 帧、`FRAME\n` 正确、精确到文件尾 | Y min=17–22、max=235–236；帧 0–1 相同（MAE 0）；1→2..4→5 MAE 1.85–1.91；|ΔY|≥8 占 2.33%–2.59%；|ΔY|<8 占 97.4%–97.7% |
| pedestrian_area | 首字节 `YUV4MPEG2`，非 HTML；解码预览为步行街行人正常 | 头 36 B + 4×(6+3,110,400)=12,441,660 B；逐帧 `FRAME\n` 正确；源 375 帧与页面一致 | Y min=25–26、max=225、mean≈71.5–73.5、std≈33.0–34.0；Y MAE 11.00–11.72；|ΔY|≥8 占 37.0%–40.6%；|ΔY|<8 占 59.4%–63.0% |

- **许可/署名核验**：每个样本的许可均在下载前按作者数据页/原始 readme 核对；CC BY 4.0 样本要求署名、许可链接与修改说明（如转 NV12/裁剪需注明）；public domain/No Copyright 样本保留来源与 readme 出处；建议所有衍生本地文件保留本表 ID 与来源 URL。
- **上游校验**：`y4m/MD5SUMS.txt` 列有 `pedestrian_area_1080p25.y4m` 的整文件 MD5 `348ca2e2c89550ef3387ba3b3cdff302`（本样本只截取前 4 帧，不能直接用整文件 MD5 校验切片，故记录切片 SHA-256）；FourPeople/Johnny 未在该 MD5SUMS 中列出；UVG-VCM 页面/仓库未发现公开校验和文件（README 仍有 “checksum file location” TODO）。所有样本的 SHA-256 已记录于上表及 `datasets/catalog/motion.csv`。
- **本地复验方式**（不提交任何脚本/生成物）：可用 `curl.exe -r 0-8294494` 按相同 Range 重取并比对 SHA-256；Y4M 用 `ffmpeg -i <file> -f null -` 解码；裸 YUV 用 `ffmpeg -f rawvideo -pix_fmt yuv422p -s 1920x1080 -r 30 -i <file> -f null -`；校验和用 PowerShell `Get-FileHash -Algorithm SHA256`。本次解码/统计预览只写入 `build/external/motion/_meta/`（忽略目录）。

---

## 6. 3DNR 漏检与误判测试用法

### 6.1 与现有 `3dnr` 评估器的接口约束

`docs/3dnr.md` 冻结的输入要求：只接受 **NV12 8-bit**；`manifest` 显式给出 `width/height/stride_y/stride_uv/frames/range/matrix`，A/B 两臂 `format/width/height/frames/range/matrix` 必须一致；`frame_count >= 2`；`primary`（平坦目标）与 `guard`（运动/纹理副作用）ROI 必需；支持 `warmup_frames` 跳过预热帧。全部阈值是项目经验值（`guard_std_a >= 2.5`、`guard_std_a >= 1.8×primary_std_a`、运动掩码 `|ΔA| >= 8`、`guard_lag_residual_coeff >= 0.15`、细节损失 `>=0.5` 且 `>=20%`、冻结 `<=0.10×` 或冻结占比 `>=0.999`、均值漂移 `>2.0`、零基线 `<=0.05`），不是行业标准。

**外部素材接入派生规则（仅本地、忽略目录，不修改产品）**：
- Y4M（I420 平面）→ NV12：抽取 Y 平面，将 U/V 平面交织成 UV；分辨率、帧数、帧序不变。
- UVG-VCM 4:2:2 8-bit 平面 → NV12：需做水平/垂直色度下采样为 4:2:0 并重排 UV（或先转 PPM/NV12 外部工具），Y 可保持或按声明变换；必须记录“改编”并保留 CC BY 4.0 署名/修改说明。
- `range`/`matrix` 必须显式填写且 A/B 一致；本批外部素材的源页/头未声明 range/matrix（仅实测 Y 极值提示），接入前须核对，不可猜 `limited`/`bt709`。
- **不可把立体左右目当 A/B 臂**：UnderPark/AuditoriumWalk 的左、右目是不同视角，不同内容；A/B 必须是同源同帧序的 OFF/ON（或同源派生）输出。也不要把抽样帧 0–1 的重复关系误当运动证据。
- 本文档不生成、不提交 A/B 媒体；若在 `build/` 生成派生 NV12 与 manifest 做本地联调，仅作为忽略目录内的生成物，不进入提交。

### 6.2 漏检测试矩阵（缺证据不得假 CLEAN/IMPROVED）

| 测试目的 | 外部素材/构建方式 | ROI/帧设置 | 预期 3DNR 行为/防漏检点 |
|---|---|---|---|
| 无运动/零帧差 | FourPeople/Johnny 帧 0–1（实测 Y 完全相同）；或静态裁剪 ROI | guard 放背景/静止桌面；`frame_count=2`（A=B 原始） | `motion_evidence=false` → guard 指标无效 `no_motion_evidence`，副作用 `UNMEASURED`（非 CLEAN），目标改善被 `side_effect_not_measured` 拦为 `unverified` |
| 低对比/慢速运动漏检 | UVG UnderPark 暗部慢区（或降对比裁剪），使相邻帧差多 <8 | guard 覆盖慢区，加静态控制背景 | 运动掩码 D=0 或腾空像素为 0 → `insufficient_motion_edge_contrast` / `insufficient_vacated_motion_evidence`，`UNMEASURED` 不假报无拖影 |
| 缺静态控制（全运动 ROI） | TUM pedestrian_area 近景行人占满 ROI，或 UVG 移动镜头中的纯运动裁剪 | guard 持续全像素变化，无 `|ΔA|<8` 控制样本 | `insufficient_static_control`（`guard_lag_residual_coeff` 无效），不得 CLEAN |
| 真实滞后/拖影检出（真阳性） | 用 pedestrian_area / FourPeople / Johnny 的连续帧，在本地派生 B 臂 `B_t=(1-α)A_t+αA_{t-1}`（α 如 0.35–0.5），A 为源帧；保留静态控制与真实腾空运动 | guard 覆盖运动边缘+静态背景；选 ≥3 帧（如帧 1–4） | B 臂应使 `guard_lag_residual_coeff >= 0.15` 触发 `lag_cost`；若目标 `temporal_std` 也下降 → `improved_with_cost`，否则 `worse`。同时用 B=A（α=0）作阴性对照，应 `CLEAN`/`lag<0.15` |
| 冻结漏检 | A=有真实运动的 pedestrian_area 或 UnderPark；B=重复某一帧（模拟冻结） | 覆盖运动 guard，`frame_count>=3` | `guard_std_b` 塌缩或 `guard_freeze_fraction_B >= 0.999` → `freeze` 触发；即使 primary 时域波动下降也应按 `anti_misjudgment:b_frozen_guard` 转 `unverified`，不报 improved |
| 均值压暗/提亮误判 | AuditoriumWalk/UnderPark 平坦墙面/天花板 primary ROI；B=对 A 做 ±3 码值以上亮度偏移 | primary 取平坦区，guard 取运动/纹理区 | `primary_mean_shift > 2.0` 触发；目标改善时被 `anti_misjudgment:primary_mean_shift` 拦为 `unverified`；`delta` 为绝对码值差而非百分比 |
| 细节退化误判 | AuditoriumWalk 座椅/灯阵、TUM 街景招牌、FourPeople 海报横幅作纹理 guard；B=对 A 做 3×3 模糊 | guard 取高细节区，`guard_detail_gradient(A)>=1.0` | 细节损失 ≥20% 且绝对 ≥0.5 应触发 `detail_cost`；空间平滑不应被误判为滞后拖影（lag 保持 <0.15） |
| 全局运动/光照鲁棒性 | UVG UnderPark/AuditoriumWalk（移动机位，MAE 7–10，运动像素 36%–46%）；可在本地加轻微全局增益/偏移或使用明亮灯区变化 | guard 尽量包含静态可辨识背景；对比静态机位 pedestrian_area | 全局亮度/增益变化应被 `r_bg` 静态基线吸收或按 lag 有效性理由转 `UNMEASURED`，不应仅因全局变化假报拖影；相机大运动导致无静态控制时必须 `insufficient_static_control` 而非 CLEAN |
| 高噪声误当作运动的风险 | 本批素材无真实传感器高噪声 A/B；可用本地对 primary 加噪声、guard 保持高噪声构造（需标注为合成派生） | guard 噪声 >> primary 噪声且实际无运动 | 按 `docs/3dnr.md` 已知局限，`guard_std_a>=2.5` 且 `>=1.8×primary` 可能被高噪声满足；此时 `guard_lag_residual_coeff` 若接近门限需人工复核，避免把噪声当运动或把 CLEAN 当无拖影 |
| 正例基线（有限改善） | TUM pedestrian_area / FourPeople：A=源帧，B=本地轻度时域平均（如 0.25–0.4 跨帧混合但非拖尾方向或轻度空域去噪），保持运动/细节 | primary 取平坦背景，guard 取运动区 | `temporal_std` 下降达到绝对/相对门限且无 lag/freeze/detail/mean cost → 验证 `improved` 链路；若 B 引入滞后残影则按 `improved_with_cost` 检出 |

### 6.3 误判风险清单

- **缺少干净 GT 时的最大风险**：把“没有检测到拖影/没有运动证据”解读成 CLEAN 或无拖影；`3dnr.md` 已冻结规则要求缺 guard/无运动/缺腾空/缺静态控制均 `UNMEASURED` 或明确 `not clean`，外部素材测试应验证这些门控。
- **相机运动 vs 物体运动**：UVG 两个 1080p 样本为移动机位（UnderPark/AuditoriumWalk），全图 Y MAE 高但并非都有局部物体拖影；不要用全图差异直接当拖影证据。静态机位优先选 pedestrian_area/FourPeople/Johnny（以及未来 4K 静态机位 UVG-VCM 序列）。
- **色调/量程误标**：UVG 两个样本 Y 覆盖 0..255、FourPeople/Johnny Y 约 16–236、pedestrian_area 25–225；range/matrix 未声明时不能按假设写 manifest，更不能把 limited/full 误标后的码值差当算法收益或拖影。
- **`guard_ghost_ratio` 不是鬼影率**：它只是运动区绝对差异代理；本批素材没有干净无鬼影参考，不能用它反推真实拖影百分比。
- **外部 scene/画面中的第三方元素**：FourPeople/Johnny 含 Vidyo 横幅及饮料商标；即使素材本身 public domain/无版权，第三方商标、肖像/场地权属仍需自行评估，不能视为全面商业清权。
- **Stereo 与首帧重复**：左右目不可作 A/B；FourPeople/Johnny 帧 0–1 相同，预热帧/起始帧选择不当会改变运动证据与阈值行为。

### 6.4 无干净 GT 不可证明什么

本批外部素材只有**源视频（多数为单目/单视角原始或转换流）**，没有同一场景真实 ISP OFF/ON 同源输出，也没有无噪声/无拖影的干净参考帧。因此：

1. **不能证明真实 ISP/3DNR 的降噪收益或拖影水平**：只能验证现有评估器在外部真实运动场景上的输入接入、ROI 划分、运动证据门控与注入测试的响应，不能把结果当作真机/芯片画质验收。
2. **不能量化真实拖影率/鬼影率**：没有干净 GT，`guard_lag_residual_coeff` 只是回归投影系数估计，`guard_ghost_ratio` 只是绝对差异代理；不能声称“拖影 X%”或“无拖影”。
3. **不能证明源噪声/无压缩真实传感器特性**：部分 Xiph/TUM 素材经过 RGB→YUV 或 HD 磁带/DVS 转换、下采样；UVG-VCM 为相机/立体相机采集并可能经内部处理；均非“无噪声参考场景”。
4. **不能证明帧率/丢帧与完整时序**：YUV/Y4M 无时间戳；Derf 明确警告帧率可能为猜测；raw UVG 的 fps 仅为页面名义值；不能证明采集端未丢帧/未重复帧（虽然 FourPeople/Johnny 第 0/1 帧实测重复）。
5. **不能证明 range/matrix 或真实线性度**：源页未声明；Y 码值极值只能提示 limited/full，不能替代作者或链路确认。
6. **不能替代独立目标参考或标注 GT**：UVG-VCM 的检测/分割/深度标注，DAVIS 的 mask，均不是 3DNR 的无噪声/无鬼影 GT；不存在可证明“3DNR 输出相对于干净真值无拖影”的参考。
7. **不能证明超出许可的权利**：public domain/CC BY 只覆盖素材版权；画面中商标、人物、场地、第三方美术/音乐（如 Sita）需另行清权；Tears of Steel 画面/片尾署名要求也需遵守。

---

## 7. 未取样、未核验与限制

- **未取样的合格候选**：UVG-VCM 4K 16-bit 4:4:4（单帧 49.8 MB，体积大，且 16-bit 4:4:4 非现有 NV12 8-bit 输入；另 3 段合成 4K8bit 非实拍）；Tears of Steel（只提供含音轨编码影片，无 YUV/Y4M/帧序列）；Xiph Blender 开源电影 Y4M.xz（动画、数 GB–百 GB）。
- **非商用/受限候选**：UVG 4K（CC BY-NC 3.0）、UVG-VPC/VM/GS（MTA 非商业科研/标准化）、UVG-CWI-DQPC（许可 PDF 未核验）、Xiph Netflix/Amazon/Meridian（CC BY-NC-ND 4.0）、NTIA/SVT/HDgreetings/TNT/ITU 各组（研究/标准/免费分发条件）、Twitch（游戏画面 fair use）、40 段无显式许可序列。
- **不确定项**：UVG-CWI-DQPC 与 DAVIS 的许可正文未取得/未清晰覆盖帧数据；Derf 页面 `Chimera/Netflix_Aerial_Copyright.txt` 为 404（实际文件名 `Netflix_Areal_Copyright.txt`，已核对）；UVG 4K 详情字段与下载名矛盾；UVG-VCM `SyntheticAerial` 帧数与 README/CSV 矛盾（已用 Content-Length 核为 300 帧）；Derf FourPeople/Johnny 页面 600 帧与实际文件 601 帧不一致；Derf 帧率元数据可靠性保留。
- **合规边界**：未登录任何需登录源、未绕过访问控制、未运行任何站点下载脚本、未安装软件、未采集敏感内容、未取音乐/带声轨视频、未修改产品程序/指标/构建配置。公开内容为 `docs/datasets/motion.md` 与 `datasets/catalog/motion.csv`；样本留在忽略的 `build/external/motion/` 供本地复验。

---

## 8. 主要来源与许可链接（核验日期 2026-12-26）

- UVG-VCM 数据页：<https://ultravideo.fi/UVG-VCM/>；GitHub：<https://github.com/ultravideo/UVG-VCM>；`sequences.csv`：<https://raw.githubusercontent.com/ultravideo/UVG-VCM/main/sequences.csv>；论文 DOI：<https://doi.org/10.1109/QoMEX69967.2026.11618360>；数据许可 CC BY 4.0：<https://creativecommons.org/licenses/by/4.0/>；代码许可 BSD-3-Clause-Clear：<https://github.com/ultravideo/UVG-VCM/blob/main/LICENSE>。
- UVG 4K Dataset：<https://ultravideo.fi/dataset.html>；<https://github.com/ultravideo/UVG-4K-Dataset>；CC BY-NC 3.0：<http://creativecommons.org/licenses/by-nc/3.0/deed.en_US>。
- UVG-VPC：<https://ultravideo.fi/UVG-VPC/>；许可 PDF：<https://ultravideo.fi/UVG-VPC/UVG-VPC_LICENSE_AGREEMENT.pdf>。
- UVG-VM：<https://ultravideo.fi/UVG-VM/>；许可 PDF：<https://ultravideo.fi/UVG-VM/UVG-VM_LICENSE_AGREEMENT.pdf>。
- UVG-GS：<https://ultravideo.fi/UVG-GS/>；许可 PDF：<https://ultravideo.fi/UVG-GS/UVG-GS_LICENSE_AGREEMENT.pdf>。
- UVG-CWI-DQPC：<https://ultravideo.fi/UVG-CWI-DQPC/>；许可 PDF：<https://ultravideo.fi/UVG-CWI-DQPC/UVG-CWI-DQPC_LICENSE_AGREEMENT.pdf>。
- Xiph Derf 索引：<https://media.xiph.org/video/derf/>；FourPeople：<https://media.xiph.org/video/derf/y4m/FourPeople_1280x720_60.y4m>；Johnny：<https://media.xiph.org/video/derf/y4m/Johnny_1280x720_60.y4m>；pedestrian_area：<https://media.xiph.org/video/derf/y4m/pedestrian_area_1080p25.y4m>；MD5SUMS：<https://media.xiph.org/video/derf/y4m/MD5SUMS.txt>。
- TUM readme：<https://media.xiph.org/video/derf/ftp.ldv.e-technik.tu-muenchen.de/pub/test_sequences/1080p/ReadMe_1080p.txt>、<https://media.xiph.org/video/derf/ftp.ldv.e-technik.tu-muenchen.de/pub/test_sequences/720p/ReadMe_720p.txt>。
- Xiph 镜像版权/readme：NTIA <https://media.xiph.org/video/derf/vqeg.its.bldrdoc.gov/HDTV/NTIA_source/HDTV_Readme.txt>；SVT <https://media.xiph.org/video/derf/vqeg.its.bldrdoc.gov/HDTV/SVT_MultiFormat/SVT_MultiFormat_v10.pdf>；HDgreetings <https://media.xiph.org/video/derf/www.hdgreetings.com/copyright.txt>；TNT <https://media.xiph.org/video/derf/ftp.tnt.uni-hannover.de/pub/svc/testsequences/copyright_notice_v1.04.txt>；Twitch <https://media.xiph.org/video/derf/twitch/copyright.txt>；Netflix Boat <https://media.xiph.org/video/derf/ElFuente/Netflix_Boat_Copyright.txt>；Netflix Aerial（实际文件名）<https://media.xiph.org/video/derf/Chimera/Netflix_Areal_Copyright.txt>；Amazon <https://media.xiph.org/video/derf/amazon/amazon_hdr_education_reel_final_121715_license.txt>；Meridian <https://media.xiph.org/video/derf/meridian/MERIDIAN_SHR_C_EN-XX_US-NR_51_LTRT_UHD_20160909_OV/license.txt>；ITU 派生版权文件（示例 Bowing）<https://media.xiph.org/video/derf/ftp3.itu.int/video-site/sequences/Bowing/Copyright.txt>。
- Tears of Steel：<https://mango.blender.org/about/>；下载页：<https://mango.blender.org/download/>；CC BY 3.0：<https://creativecommons.org/licenses/by/3.0/>。
- Sintel：<https://durian.blender.org/sharing/>；Big Buck Bunny：<https://www.bigbuckbunny.org/about/>；Elephants Dream：<https://orange.blender.org/blog/creative-commons-license-2/>；Sita Sings the Blues：<https://www.sitasingstheblues.com/>。
- DAVIS：<https://davischallenge.org/davis2017/code.html>；代码仓库：<https://github.com/fperazzi/davis>。
