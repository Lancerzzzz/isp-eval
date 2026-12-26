# v0.3.0 进度、40 族覆盖清单与分批路线（v0.1.0 → v0.3.0）

本文档在 `v0.1.0`（公开基线，contract = 1 / manifest schema = 1）上登记兼容扩展接口、40 族覆盖清单、分批计划与并行边界，并记录 **v0.2.0 与 v0.3.0 已交付进度**。它是对 `README.md`、`docs/contract.md` 和各模块 `docs/*.md` 的补充；不改变已有契约（`ISP_EVAL_CONTRACT_VERSION = 1`、清单 schema = `1`）。

当前交付状态：`v0.3.0` 已交付（产品版本 `0.3.0`，contract = 1 / schema = 1）；已合入 `v0.3` 公共接口、`obc`/`lsc`/`crosstalk`/`false_color`/`pfc` 实现、光学样本生成器与独立 QA optics，全量构建零告警、**CTest 122/122 通过、0 skipped**；实际 CLI 实跑 50 个合成样本（19 个 v0.1 历史 + 15 个 v0.2 + 16 个 v0.3 optics）与 67 个负例（13 旧 QA + 25 detail + 29 optics），核实 16 个模块、每例预期、报告与 496 个局部图 PPM。`v0.2.0` 的 93 项测试、34 套样本/摘要与发布内容保持冻结不变。所有样本均为合成自检，不代表真实 ISP 或真机画质改善。

参考口径来自只读评审稿 `ISP-AB-review-01.md` 的第 2、3、4、5 节：本工具是**文件级效果对比评估器，不是 ISP**；只比较同源、同场景、同帧范围的 OFF（A 臂）/ON（B 臂）输出。当前仓库的所有验证均为合成自检、契约/单元测试与自动化 QA，**不等同于真实 ISP 或真机画质验收，不声称实机改善**；没有真实数据集或第三方素材随仓库分发。

## v0.2.0 交付摘要（历史冻结）

- **已交付 5 个新模块**：`luma_nr`、`chroma_nr`、`sharpness`、`dpc`、`despike`（枚举 `ISP_EVAL_MODULE_LUMA_NR=7` 至 `ISP_EVAL_MODULE_DESPIKE=11`；函数 `isp_eval_eval_<id>`；目标 `isp_eval_<id>`）。
- **已交付独立新样本工具**：`isp_eval_synth_detail`（`tools/synth_detail/`、`tests/synth_detail/`）生成 15 个 v0.2 合成自检用例（5 模块 × 3 行为，45 个文件、293,521 字节）。**原 `isp_eval_synth` 的 19 例（`v0.1.0`）冻结保留，仅具历史回归/兼容意义，不再作为当前版本主要示例入口**。
- **已交付独立 QA detail**：`tests/qa_detail/` 通过真实 CLI 逐模块验收 15 个正常例与 25 个负例运行（每模块 5 项）；原 QA 19 例与 13 个负例继续回归。
- **当前回归**：干净全量构建零告警，**CTest 93/93 通过、0 skipped**；实际 CLI 实跑 34 个样本（15 个新增场景 + 19 个历史原例），模块名、判定、有效指标、局部图与合成声明均核对通过。所有合成结果仍仅用于工具自检，不代表真实设备画质。

## v0.3.0 交付进度（实现、样本与独立 QA 已合入）

- 五个标识已落地：`obc`（12）、`lsc`（13）、`crosstalk`（14）、`false_color`（15）、`pfc`（16）；函数 `isp_eval_eval_<id>` 与既有同签名，模块表/CLI 调度/`docs/contract.md` §11 兼容追加，各自独占 `src/<id>`、`tests/<id>`、`docs/<id>.md` 已合入。
- 约定为 **schema 1 单帧 NV12 + `primary`/`guard` 两类 ROI、无新增字段**；功能**仅输出域**（输出黑位/均匀性/格纹/假彩/紫边及 guard 副作用），**不能认证 RAW 内部处理/寄存器/标定**。
- 独立样本 `isp_eval_synth_optics` 已合入 `tools/synth_optics` / `tests/synth_optics` / `docs/synth_optics.md`，生成 16 个用例（15 标准例 + `synthetic_obc_crushed` 第 16 例，48 文件/314,276 字节）；独立 QA `tests/qa_optics` / `docs/qa_optics.md` 实跑 16 正常例 + 29 负例运行全部通过。
- 历史差异已解决：将 `synthetic_obc_crushed`（预期 `worse/cost`）独立并把 `synthetic_obc_sidefx` 改为局部暗阶压缩（`improved_with_cost`）；修复 `false_color`/`pfc` 边缘几何与色度支撑后 6 例均恢复预期判定；未放宽阈值或改预期。
- 干净构建零告警，CTest **122/122 通过、0 skipped**（保留原 93 项并追加 v0.3 契约/CLI/模块/样本/QA 测试）；实际 CLI 实跑 50 样本与 67 负例全部通过；产品版本 `0.3.0`，v0.2 发布内容不变。

---

## 1. 状态定义与判定红线

| 状态 | 含义 |
|---|---|
| 已验证 | 已有模块实现、公共契约测试、模块自检与（v0.2）独立 QA CLI 验收；当前仅覆盖合成自检/链路验证，真机画质仍需真实同源素材另行验证。 |
| 开发中 | 已冻结接口但分析器、样本或 QA 尚未集成通过；截至 v0.3.0 无处于开发中的已列模块（后续批次尚未启动）。 |
| 未实现 | 尚无对应分析器、样本约定与测试；不能假装支持。 |
| 硬件依赖 | 需要设备端控制、统计读取、标定加载、闭环扰动或专用传感器/照明；文件版无法证明，不能以接口存在或控制成功冒充画质提升。 |

统一红线（适用于 v0.1.0、v0.2.0 与后续所有批次）：

- **没有数据就没有结论**：缺输入、缺 ROI/参考、开关未确认、A/B 不对齐、格式/帧数不支持或指标无法有效计算时必须 `UNVERIFIED` 并写明原因；不得用空实现、占位常数、复制帧或硬编码成功。
- **控制/统计/加载不是画质提升**：AE/AWB/AF 控制、统计快照、初始化、旁路读回、IQ/标定加载、DUMMY、日夜检测等只检查控制/设备行为；它们本身不得计入画质收益，也不得冒充图像改善。
- **合成不等于真机**：`provenance = synthetic_selfcheck` 的结果只验证工具链路和判定规则；报告保留冻结 `data_note`，不得表述为真实 ISP 画质或实机改善。
- **同源同场景**：A/B 必须来自同一源/同一时序、相同格式/宽高/帧范围/ROI；缺一侧、缺对齐或场景未触发时只报指标变化或 `UNVERIFIED`，不猜测收益。
- **副作用必须实测**：目标指标改善但副作用区域未测时由 core `finalize` 判 `UNVERIFIED`（`side_effect_not_measured`），不得报 `improved`/“全面改善”。
- **只报实测指标**：A 侧为 0 时只报绝对差，不报百分比；不按结果挑帧，不修改已有测试预期绕过失败。

---

## 2. v0.2.0 兼容扩展接口（已冻结并落地）

`v0.2.0` 首批五个模块标识为 `luma_nr`、`chroma_nr`、`sharpness`、`dpc`、`despike`。它们是对既有 `3dnr`/`hdr`/`wdr`/`alsc`/`ccm`/`demosaic` 的**追加扩展**：`ISP_EVAL_CONTRACT_VERSION` 仍为 `1`、清单 schema 仍为 `1`、报告格式/字段不变、已有六个模块标识与语义不变，不新增清单字段或参考类型；产品版本号由 `0.1.0` 升为 `0.2.0`（契约版本不变）。

分析函数与现有 `isp_eval_eval_3dnr` 等保持同签名（`isp_eval_analyze_3dnr` 的旧称呼在本仓库实际对应 `isp_eval_eval_3dnr`）：

```c
isp_eval_status isp_eval_eval_<id>(const isp_eval_eval_input *input,
                                   isp_eval_module_result *out,
                                   isp_eval_error *err);
```

| 模块标识 | 枚举 | 求值函数 | 静态库目标 | 独占路径 | 最低输入 | ROI | 参考 |
|---|---|---|---|---|---|---|---|
| `luma_nr` | `ISP_EVAL_MODULE_LUMA_NR` | `isp_eval_eval_luma_nr` | `isp_eval_luma_nr` | `src/luma_nr/**`、`tests/luma_nr/**`、`docs/luma_nr.md` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 |
| `chroma_nr` | `ISP_EVAL_MODULE_CHROMA_NR` | `isp_eval_eval_chroma_nr` | `isp_eval_chroma_nr` | `src/chroma_nr/**`、`tests/chroma_nr/**`、`docs/chroma_nr.md` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 |
| `sharpness` | `ISP_EVAL_MODULE_SHARPNESS` | `isp_eval_eval_sharpness` | `isp_eval_sharpness` | `src/sharpness/**`、`tests/sharpness/**`、`docs/sharpness.md` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 |
| `dpc` | `ISP_EVAL_MODULE_DPC` | `isp_eval_eval_dpc` | `isp_eval_dpc` | `src/dpc/**`、`tests/dpc/**`、`docs/dpc.md` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 |
| `despike` | `ISP_EVAL_MODULE_DESPIKE` | `isp_eval_eval_despike` | `isp_eval_despike` | `src/despike/**`、`tests/despike/**`、`docs/despike.md` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 |

共同输入/判定约定：

- A/B 最低支持 **NV12 8-bit 单帧**（`frame_count = 1, warmup_frames = 0`，PPM 等非 NV12 不满足）；未实现多帧时收到多帧必须返回 `UNVERIFIED` 并写明原因，不得挑帧或伪造收益。
- 复用现有 `primary`（目标测量）和 `guard`（副作用/反例）两类 ROI，不要求新 ROI 角色或新清单字段；缺 `guard` 时副作用状态为 `UNMEASURED`（不得报 `clean`），目标改善会被 core `finalize` 拦为 `UNVERIFIED`（`side_effect_not_measured`）；缺 `primary`、ROI 越界、开关未确认或 A/B 不匹配由既有 pair reader 规则转 `UNVERIFIED`。
- 缺有效信息、非 NV12、不适用输入或无法得到有限有效指标时必须明确 `UNVERIFIED`；模块不得自行写“全面改善”，最终结论仍由 `isp_eval_module_result_finalize` 生成。
- 每个模块只依赖 `isp_eval_core`（测试如需真实文件源可链接 `isp_eval_io`），纯 C11、无第三方运行依赖，所有目标调用 `isp_eval_enable_warnings` 且零告警；`src/<id>/CMakeLists.txt` 自行创建 `isp_eval_<id>` STATIC 目标，`tests/<id>/CMakeLists.txt` 注册自己的 CTest，`docs/<id>.md` 冻结本模块指标/阈值/限制。
- 顶层 `CMakeLists.txt` 用单一 `ISP_EVAL_MODULE_STREAMS` 表添加 `src/<id>`/`tests/<id>`（目录不存在则跳过）；`src/cli/` 复用同一张表检测目标并由 CLI 模块表调度。可选目录缺失不会破坏已有模块，新模块库缺失时 CLI 明确报 `is not available in this build` 并退出 3、不写报告，绝不假装成功。

---

## 3. 40 族完整清单（v0.1.0 基线 → v0.3.0 进度）

编号沿用评审稿 §3 的归类（26 组图像处理 I01–I26 + 9 组 3A/统计 A01–A09 + 5 组控制诊断 S01–S05）。状态只使用 `已验证` / `开发中` / `未实现` / `硬件依赖`；备注说明验证范围、批次或禁止误判点。

| ID / 功能 | 状态 | 批次/对应 | 备注（验证范围、输入与禁止误判） |
|---|---|---|---|
| I01 黑电平 OBC/P1 | 已验证 | v0.3.0 `obc` | 单帧 NV12 primary 暗部黑位 + guard 保护；仅输出域，不能认证 RAW 内部 OBC/P1；合成自检与 QA optics 已验证，真机未验证 |
| I02 静态/动态坏点、坏点簇 | 已验证 | v0.2.0 `dpc` | NV12 单帧，primary 坏点区 + guard 小亮点/细线保留区；合成自检与 QA detail 已验证，真机未验证 |
| I03 串扰 | 已验证 | v0.3.0 `crosstalk` | 单帧 NV12 primary 高频格纹 + guard 真纹理；仅输出域，不能认证 RAW 内部串扰校正；合成自检与 QA optics 已验证，真机未验证 |
| I04 LSC | 已验证 | v0.3.0 `lsc` | 单帧 NV12 primary 均匀性 + guard 保护；仅输出域，不能认证 RAW 内部 LSC 网格/通道标定；与 I05 ALSC 分开登记；合成自检与 QA optics 已验证，真机未验证 |
| I05 ALSC | 已验证 | v0.1.0 `alsc` | 合成自检/契约测试已验证；真机未验证，缺有效 ROI/饱和守卫转 `UNVERIFIED` |
| I06 Demosaic | 已验证 | v0.1.0 `demosaic` | PPM 单帧 + `ref.full_color` 合成自检；真机素材未验证 |
| I07 RGBIR | 硬件依赖 | 硬件线 | 需专用 RGBIR 传感器/红外照明；无对应硬件不做，不以普通 Bayer 代替 |
| I08 CCM | 已验证 | v0.1.0 `ccm` | 色卡参考合成自检；缺可靠色卡参考不宣称绝对色准 |
| I09 彩转灰 | 未实现 | 后续第 2 批（拟） | 彩条→中性色度、亮度层次保留，按目标码值检查 |
| I10 去伪彩 | 已验证 | v0.3.0 `false_color` | 单帧 NV12 primary 假彩/彩边 + guard 真彩细纹；仅输出域，不能认证 RAW 内部去伪彩模块；历史边缘几何差异已解决，合成自检与 QA optics 已验证，真机未验证 |
| I11 去紫边 PFC | 已验证 | v0.3.0 `pfc` | 单帧 NV12 primary 紫边 + guard 真色/边缘；仅输出域，不能认证 RAW 内部 PFC 阈值/相位；历史边缘几何差异已解决，合成自检与 QA optics 已验证，真机未验证 |
| I12 HSV | 未实现 | 后续第 3 批（拟） | 色相渐变/指定颜色目标，检查相邻色与分段接缝 |
| I13 饱和度 | 未实现 | 后续第 2 批（拟） | 彩色块接近指定彩度；不是越浓越好，另看中性灰/肤色 |
| I14 对比度、亮度、明度 | 未实现 | 后续第 2 批（拟） | 灰阶按指定映射检查预期码值，不截黑白 |
| I15 RGB/YUV Gamma | 未实现 | 后续第 2 批（拟） | 灰阶坡道曲线符合设定，无断层/偏色 |
| I16 自适应 Gamma | 未实现 | 后续第 4 批（拟） | 明暗切换素材看目标区域层次；不得抽动/闪烁，缺多条件素材只能 `UNVERIFIED` |
| I17 R2Y / COLORTRANS | 未实现 | 后续第 2 批（拟） | 灰阶/色条对照目标矩阵与范围检查码值误差、UV 顺序、黑白位 |
| I18 3DNR | 已验证 | v0.1.0 `3dnr` | 合成序列正例/拖尾反例已验证；完整 13 帧向量未做，真机未验证 |
| I19 DeSpike | 已验证 | v0.2.0 `despike` | NV12 单帧，primary 脉冲噪点区 + guard 真实小亮点保留区；合成自检与 QA detail 已验证，真机未验证 |
| I20 亮度降噪 | 已验证 | v0.2.0 `luma_nr` | NV12 单帧，primary 暗处平坦/文字区 + guard 细节保留区；合成自检与 QA detail 已验证，真机未验证 |
| I21 色度降噪 | 已验证 | v0.2.0 `chroma_nr` | NV12 单帧，primary 灰墙色度平坦区 + guard 彩色边缘区；合成自检与 QA detail 已验证，真机未验证 |
| I22 锐化 | 已验证 | v0.2.0 `sharpness` | NV12 单帧，primary 文字/斜边区 + guard 白边/噪声/平坦区；合成自检与 QA detail 已验证，真机未验证 |
| I23 WDR | 已验证 | v0.1.0 `wdr` | 合成单帧自检已验证；真机未验证 |
| I24 HDR | 已验证 | v0.1.0 `hdr` | 合成单帧自检已验证；真机长短曝未验证 |
| I25 去雾 | 未实现 | 后续第 4 批（拟） | 雾景目标/背景对比增加且无雾对照不过度增强 |
| I26 温度补偿 | 未实现 | 后续第 4 批（拟） | 需冷/热机同场景素材；温度码不当摄氏度，缺条件素材只能 `UNVERIFIED` |
| A01 AE 统计 | 硬件依赖 | 硬件线 | 遮挡/移开看统计与曝光状态变化；统计快照不是画质提升 |
| A02 AE 控制 | 硬件依赖 | 硬件线 | 需实机开关灯闭环，主体恢复目标亮度且不反复抽动 |
| A03 抗频闪 | 硬件依赖 | 硬件线 | 同频闪灯横纹和帧间亮度波动减少，不严重欠曝 |
| A04 AE 策略/HDR/稳定器 | 硬件依赖 | 硬件线 | 实机逆光变化下主体稳定、亮部有细节 |
| A05 AWB 统计 | 硬件依赖 | 硬件线 | 冷暖切换看增益和统计变化，不能只看稳定标志 |
| A06 AWB 控制 | 硬件依赖 | 硬件线 | 实机灰卡换光看中性偏色与恢复速度 |
| A07 AF 查询 | 硬件依赖 | 硬件线 | 近远切换马达位置/稳定状态与清晰画面对应 |
| A08 AF 窗口/滤波统计 | 硬件依赖 | 硬件线 | 近远双靶换窗口响应改变；无统计读出时记录限制，不猜测 |
| A09 AF 搜索/跟踪 | 硬件依赖 | 硬件线 | 实机近远靶对焦更快更清楚、少拉风箱 |
| S01 初始化/版本/增益索引 | 硬件依赖 | 硬件线 | 只记录设备就绪、版本与实际档位；不计画质收益 |
| S02 旁路 | 硬件依赖 | 硬件线 | 关→开→关读回且原画面可恢复；旁路成功不是画质提升 |
| S03 IQ/标定加载 | 硬件依赖 | 硬件线 | 查加载状态并用敏感靶图确认实际效果；加载成功≠画质提升 |
| S04 DUMMY | 硬件依赖 | 硬件线 | 无明确画质行为时只记接口存在或不适用，**不纳入画质收益** |
| S05 日夜检测 | 硬件依赖 | 硬件线 | 明暗渐变切换符合预期且不来回跳；需设备控制/实景 |

统计（截至 v0.3.0）：已验证 **16** 族（I01、I02、I03、I04、I05、I06、I08、I10、I11、I18、I19、I20、I21、I22、I23、I24），开发中 **0** 族，未实现 **9** 族（I09、I12、I13、I14、I15、I16、I17、I25、I26），硬件依赖 **15** 族（I07 + A01–A09 + S01–S05），合计 40 族。所有“已验证”仅指当前仓库的合成自检、契约测试与自动化 QA 范围，不代表真实 ISP/真机画质通过验收，不声称实机改善。

---

## 4. 分批计划与完成状态

| 批次 | 范围 | 状态与目标/边界 |
|---|---|---|
| v0.1.0（历史公开基线） | I05、I06、I08、I18、I23、I24（6 模块：`alsc`、`demosaic`、`ccm`、`3dnr`、`wdr`、`hdr`） | 历史基线；原 71 项测试与 `isp_eval_synth` 的 19 个合成自检用例冻结保留，**旧 19 例现在仅具历史回归/兼容意义**；仅合成自检/契约/QA 验证，真机未验证。 |
| v0.2.0（已交付） | I02 `dpc`、I19 `despike`、I20 `luma_nr`、I21 `chroma_nr`、I22 `sharpness` | 5 个单帧 NV12 模块已合入；独立 15 例新样本 + 独立 QA detail（15 正常例 + 25 负例运行）已合入；全量 CTest 93/93、0 skipped；实际 CLI 实跑 34 样本（15 新例 + 19 历史例）核对通过；仍为合成自检，不声称实机改善。 |
| v0.3.0（已交付） | I01 `obc`、I03 `crosstalk`、I04 `lsc`、I10 `false_color`、I11 `pfc` | 5 模块实现、16 例 `isp_eval_synth_optics` 样本（含 `synthetic_obc_crushed`）与独立 QA optics（16 正常例 + 29 负例）已合入；历史 OBC/`false_color`/`pfc` 差异已解决；全量 CTest 122/122、0 skipped；实际 CLI 实跑 50 样本/67 负例；schema 1 单帧 NV12 + `primary`/`guard`，仅输出域，不能认证 RAW 内部；不声称实机改善。 |
| 后续第 2 批（拟） | I09、I13、I14、I15、I17 | 偏固定码值/映射/色彩变换的 5 族，可复用单帧文件版和期望码值检查；如确需新字段必须先由公共接口负责人统一升契约版本。 |
| 后续第 3 批（拟） | I12 | HSV，需要色相渐变/目标色素材；按生成器并行方案补样本，不以缺参考的材料报改善。 |
| 后续第 4 批（拟） | I16、I25、I26 | 自适应 Gamma/去雾/温度补偿，需要明暗切换、无雾对照、冷热机同场景等合格素材；素材不满足时明确 `UNVERIFIED`。 |
| 硬件线（不阻塞文件版） | I07 RGBIR + A01–A09 + S01–S05 | 需设备桥/实机闭环/统计遥测/专用传感器或标定加载；只在具备对应硬件与素材时执行，结论单列，不把控制 API、统计快照、旁路、IQ 加载或 DUMMY 计为画质提升。 |

每批合并门槛：既有 122 项测试全部保留并通过（新增测试只追加）；新模块自检覆盖正常、缺信息/不匹配/开关未确认 `UNVERIFIED`、A 与自身对照无改善、目标与副作用断言；无空实现/占位成功；纯 C11、CMake、零第三方运行依赖、零编译告警；构建/临时文件只写项目 `build/` 内；不修改既有测试预期来掩盖失败；不修改 `main` 或远端。

---

## 5. 生成器并行扩展：v0.2/v0.3 已落地与后续方案

**v0.2.0 已落地（独立目录，原 19 例冻结）**：

- 新样本由独立工具 `isp_eval_synth_detail` 实现在 `tools/synth_detail/`、`tests/synth_detail/`、`docs/synth_detail.md`，目标 `isp_eval_synth_detail`；顶层 `CMakeLists.txt` 已按可选目录自动发现 `tools/synth_detail` 与 `tests/synth_detail`（目录存在且含 `CMakeLists.txt` 才纳入）。
- 生成 15 个用例（每模块 3 例：正例/副作用反例/不变例），固定 96×64 单帧 NV12 limited BT.709、schema 1、`provenance = synthetic_selfcheck`、`switch_confirmed = yes`、无 `[ref.*]`、仅 `primary` + `guard` 两个 ROI；输出共 45 文件 / 293,521 字节，确定性可重现且不覆盖他人数据。
- 原 `tools/synth/`、`tests/synth/`、`docs/synth.md` 与原 `isp_eval_synth` 的 19 例逐字节冻结保留；它们现在**仅具历史回归/兼容意义**，不再作为当前版本主要示例入口，也不声称实机改善。

**v0.3.0 已落地（独立光学样本与 QA）**：

- 新样本由独立工具 `isp_eval_synth_optics` 实现在 `tools/synth_optics/`、`tests/synth_optics/`、`docs/synth_optics.md`，目标 `isp_eval_synth_optics`；顶层按可选目录发现 `tools/synth_optics`、`tests/synth_optics`、`tests/qa_optics`。
- 生成 16 个用例（`obc` 4 例含 `synthetic_obc_crushed`，其余 4 模块各 3 例），固定 96×64 单帧 NV12 limited BT.709、schema 1、`provenance = synthetic_selfcheck`、`switch_confirmed = yes`、无 `[ref.*]`；输出 48 文件 / 314,276 字节，确定性可重现。
- 独立 QA `tests/qa_optics` 经真实 CLI 验收 16 正常例 + 29 负例运行（覆盖未确认开关、缺 primary/guard/corner_tl、媒体截断/缺失、A/B 矩阵不匹配），全部通过；历史 OBC 截黑拆分与 `false_color`/`pfc` 边缘几何差异均已解决。

**后续批次并行扩展建议**（多个新模块同时加样本时避免集中编辑冲突）：

1. **按模块拆文件**：每个模块样本放在自己的 `tools/synth_detail/cases/<module_id>.c`（或独立生成器子目录，可带同目录内部头），只导出自己的用例描述符/表与渲染回调；共享确定性噪声、像素写入、路径/清单辅助函数保持在公共文件，只做追加，不搬动既有 15 例与历史 19 例的渲染逻辑与字节输出。
2. **注册表自动收集**：每个 `cases/<module_id>.c` 导出统一用例描述符（case_id、module token、variant、ROI/参考、渲染函数）；CMake 用显式列表或 `file(GLOB CONFIGURE_DEPENDS ...)` 收集源文件，并在 `${CMAKE_CURRENT_BINARY_DIR}` 生成登记表；中心清单写入、覆盖保护、路径安全检查遍历登记表。新增模块只改自己的 `cases/<module_id>.c`。
3. **测试与文档并行**：生成器测试按模块拆到 `tests/synth_detail/cases/<module_id>_test.c`（或独立可执行挂载）；用例输入/ROI/预期方向与限制写入各模块 `docs/<id>.md` 或对应的 `docs/synth_detail.md` 分段，避免多人同时改一个文件。
4. **与冻结接口对齐**：后续样本继续只写 schema 1 既有字段（单帧/序列按模块约定、`primary`/`guard`、`provenance = synthetic_selfcheck`、`switch_confirmed = yes`）；不新增清单键、不依赖未声明参考；case_id 唯一、固定种子/无时间戳/可重复；继续遵守拒绝覆盖非生成器目录的预检与项目内输出限制；已有 19 历史例与 15 个 v0.2 例的 case_id/媒体字节/测试断言必须保持不变。

---

## 6. 并行边界与集成约定

| 范围 | 独占可写路径 | 说明 |
|---|---|---|
| 公共接口/集成 | `include/isp_eval/**`、`src/core/**`、`src/cli/**`、`tests/contract/**`、`tests/cli/**`、`CMakeLists.txt`、`scripts/**`、`docs/contract.md`、`docs/next.md`、`README.md` | 公共头、模块表、清单映射、CLI 调度、顶层构建、公共测试、版本号与契约/路线图；不改 `main`/远端/标签。 |
| `luma_nr` 模块 | `src/luma_nr/**`、`tests/luma_nr/**`、`docs/luma_nr.md` | 已实现并合入；`isp_eval_eval_luma_nr` / `isp_eval_luma_nr`。 |
| `chroma_nr` 模块 | `src/chroma_nr/**`、`tests/chroma_nr/**`、`docs/chroma_nr.md` | 已实现并合入；`isp_eval_eval_chroma_nr` / `isp_eval_chroma_nr`。 |
| `sharpness` 模块 | `src/sharpness/**`、`tests/sharpness/**`、`docs/sharpness.md` | 已实现并合入；`isp_eval_eval_sharpness` / `isp_eval_sharpness`。 |
| `dpc` 模块 | `src/dpc/**`、`tests/dpc/**`、`docs/dpc.md` | 已实现并合入；`isp_eval_eval_dpc` / `isp_eval_dpc`。 |
| `despike` 模块 | `src/despike/**`、`tests/despike/**`、`docs/despike.md` | 已实现并合入；`isp_eval_eval_despike` / `isp_eval_despike`。 |
| 原样本生成器（历史冻结） | `tools/synth/**`、`tests/synth/**`、`docs/synth.md` | 原 19 例与工具保持冻结，仅历史回归/兼容意义，不再新增当前主示例。 |
| v0.2 新样本工具 | `tools/synth_detail/**`、`tests/synth_detail/**`、`docs/synth_detail.md` | 已实现并合入；目标 `isp_eval_synth_detail`，15 例新样本。 |
| 原 QA | `tests/qa/**`、`docs/qa.md` | 已实现并合入；19 例正常例 + 13 个负例继续回归。 |
| v0.2 QA detail | `tests/qa_detail/**`、`docs/qa_detail.md` | 已实现并合入；通过 `tests/qa/CMakeLists.txt` 可选接入，15 正常例 + 25 负例运行。 |
| v0.3 `obc` | `src/obc/**`、`tests/obc/**`、`docs/obc.md` | 已实现并合入；`isp_eval_eval_obc` / `isp_eval_obc`；仅输出域，不能认证 RAW 内部。 |
| v0.3 `lsc` | `src/lsc/**`、`tests/lsc/**`、`docs/lsc.md` | 已实现并合入（在 ALSC 之后构建并组合 `isp_eval_eval_alsc`）；`isp_eval_eval_lsc` / `isp_eval_lsc`。 |
| v0.3 `crosstalk` | `src/crosstalk/**`、`tests/crosstalk/**`、`docs/crosstalk.md` | 已实现并合入；`isp_eval_eval_crosstalk` / `isp_eval_crosstalk`。 |
| v0.3 `false_color` | `src/false_color/**`、`tests/false_color/**`、`docs/false_color.md` | 已实现并合入；边缘几何历史差异已解决；仅输出域，不能认证 RAW 内部。 |
| v0.3 `pfc` | `src/pfc/**`、`tests/pfc/**`、`docs/pfc.md` | 已实现并合入；边缘几何历史差异已解决；仅输出域，不能认证 RAW 内部。 |
| v0.3 光学样本/QA | `tools/synth_optics/**`、`tests/synth_optics/**`、`tests/qa_optics/**`、`docs/synth_optics.md`、`docs/qa_optics.md` | 已实现并合入；16 例生成器 + 10 项像素/CLI 自检 + 16 正常例/29 负例 QA 验收；schema 1 单帧 NV12 仅输出域。 |

集成约定：

- 后续模块只实现自己的函数与目录/CMake；**不要修改公共头、`src/core`、`src/cli`、顶层 CMake、`docs/contract.md` 或已有测试**。若确实缺接口或必须新增清单字段，先通知公共接口负责人统一更新并升版本，不各自扩展。
- 公共层已按 `ISP_EVAL_MODULE_STREAMS` 自动发现目录并检测目标：只要模块目录含有效 `CMakeLists.txt` 并定义固定目标名，顶层构建和 CLI 调度自动启用，无需再改公共层；可选目录缺失时其他模块照常构建运行。
- 各分析器必须把未实现/不适用/缺有效信息的情况明确返回 `UNVERIFIED` + 原因（不得空实现、假数据或强行成功）；所有合成样本与自检结果仅验证工具链路与判定规则，不得表述为真实 ISP 或实机画质改善。
