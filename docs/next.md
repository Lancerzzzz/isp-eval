# v0.4.0 交付进度、40 族覆盖清单与下一批范围

本文档在 `v0.1.0`（公开基线，contract = 1 / manifest schema = 1）基础上记录兼容扩展接口、40 族覆盖清单、实现进度与边界；当前产品版本 **`0.4.0`**，契约版本与清单 schema 仍为 `1`。它是对 `README.md`、`docs/contract.md` 和各模块 `docs/*.md` 的补充；不改变既有契约。

当前交付状态：**已验证 25 个纯文件级/输出域评估模块**（v0.1.0 6 + v0.2.0 5 + v0.3.0 5 + v0.4.0 9）；全量干净构建零告警、CTest **168/168 通过、0 skipped**；实际 CLI 复核 **77 个合成样本**（19 + 15 + 16 + 27）与 **161 个负例运行**（13 + 25 + 29 + 94）全部通过，报告/指标/局部图结构校验通过。所有合成样本与报告均不代表真实 ISP、RAW 内部处理或真机画质改善。

参考口径来自只读评审稿 `ISP-AB-review-01.md` 第 2、3、4、5 节：本工具是**文件级效果对比评估器，不是 ISP**；只比较同源、同场景、同帧范围的 OFF（A 臂）/ON（B 臂）输出。当前仓库所有验证均为合成自检、契约/单元测试与自动化 QA，不等同于真实 ISP 或真机画质验收；没有真实数据集或第三方素材随仓库分发。

## 1. 状态定义与判定红线

| 状态 | 含义 |
|---|---|
| 已验证（文件级） | 已有模块实现、公共契约/单元测试、合成样本自检与自动化 QA；仅覆盖输出域文件级现象/合成自检，真机与真实同源素材未验证，不声称实机改善。 |
| 开发中 | 已冻结接口但实现/样本/QA 未集成通过；当前为 0 个。 |
| 未实现（离线） | 尚无分析器、样本约定与测试；当前纯离线文件族已全部覆盖（0 个）。 |
| 硬件/日志依赖 | 需设备日志/统计读出、实机闭环、专用硬件或标定加载；文件版不能假装支持。当前 **15 族**（I07 + A01–A09 + S01–S05）。 |

红线：不实现 ISP、不读 RAW、不控制设备；缺参考/缺 ROI/开关未确认/A-B 不匹配/格式不适用/证据不足一律 `UNVERIFIED` 并写原因；不得空实现、占位数据或伪造成功；合成样本不得表述为真实 ISP 或真机画质改善。

## 2. 当前 25 个文件评估模块（v0.1.0 → v0.4.0）

### v0.1.0 基线（6）

| 族 | ID/名称 | 模块 token | 函数 | 输入/参考要点 |
|---|---|---|---|---|
| I05 | ALSC | `alsc` | `isp_eval_eval_alsc` | NV12/PPM 单帧；`center`+四角 primary、guard |
| I06 | Demosaic | `demosaic` | `isp_eval_eval_demosaic` | PPM 单帧；primary/guard + `ref.full_color` |
| I08 | CCM | `ccm` | `isp_eval_eval_ccm` | NV12/PPM 单帧；`chart` primary + `ref.color_chart` 网格 |
| I18 | 3DNR | `3dnr` | `isp_eval_eval_3dnr` | NV12 序列；primary 静止区 + guard 运动/拖尾区 |
| I23 | WDR | `wdr` | `isp_eval_eval_wdr` | NV12 单帧；`dark`/`bright` primary + guard |
| I24 | HDR | `hdr` | `isp_eval_eval_hdr` | NV12 单帧；`bright`/`dark` primary + guard；可选长短曝参考 |

### v0.2.0 细节模块（5）

| 族 | ID/名称 | 模块 token | 函数 | 输入/参考要点 |
|---|---|---|---|---|
| I02 | 静态/动态坏点、坏点簇 | `dpc` | `isp_eval_eval_dpc` | NV12 单帧；primary 坏点区 + guard 亮点/细线保留区 |
| I19 | DeSpike | `despike` | `isp_eval_eval_despike` | NV12 单帧；primary 脉冲区 + guard 小亮点保留区 |
| I20 | 亮度降噪 | `luma_nr` | `isp_eval_eval_luma_nr` | NV12 单帧；primary 暗处平坦/文字区 + guard 细节区 |
| I21 | 色度降噪 | `chroma_nr` | `isp_eval_eval_chroma_nr` | NV12 单帧；primary 色度平坦区 + guard 彩色边缘区 |
| I22 | 锐化 | `sharpness` | `isp_eval_eval_sharpness` | NV12 单帧；primary 文字/斜边区 + guard 白边/噪声/平坦区 |

### v0.3.0 光学/前级输出域模块（5）

| 族 | ID/名称 | 模块 token | 函数 | 输入/参考要点 |
|---|---|---|---|---|
| I01 | 黑电平 OBC/P1 | `obc` | `isp_eval_eval_obc` | NV12 单帧；primary 暗部黑位 + guard；仅输出域，不能认证 RAW 内部 OBC |
| I03 | 串扰 | `crosstalk` | `isp_eval_eval_crosstalk` | NV12 单帧；primary 高频格纹 + guard 真纹理；仅输出域 |
| I04 | LSC | `lsc` | `isp_eval_eval_lsc` | NV12 单帧；primary 均匀性 + guard；仅输出域，与 I05 ALSC 分开登记 |
| I10 | 去伪彩 | `false_color` | `isp_eval_eval_false_color` | NV12 单帧；primary 假彩/彩边 + guard 真彩细纹；仅输出域 |
| I11 | 去紫边 PFC | `pfc` | `isp_eval_eval_pfc` | NV12 单帧；primary 紫边 + guard 真色/边缘；仅输出域 |

### v0.4.0 目标参考离线模块（9）

v0.4 九模块必需外部目标参考 PPM，复用既有 `ref.full_color` / `ref.color_chart` / `ref.dark` / `ref.bright` 与既有 `primary`/`guard`、既有 NV12 输入字段，不新增清单键或参考 kind；目标参考缺失/无效/未打开/维度或网格不符/退化/自证 → `UNVERIFIED`。

| 族 | ID/名称 | 模块 token | 函数 | 输入模式 | 必需 primary / guard ROI | 必需目标参考 |
|---|---|---|---|---|---|---|
| I09 | 彩转灰 | `color_to_gray` | `isp_eval_eval_color_to_gray` | NV12 单帧 | `color_bars` / `gray_steps` | `ref.full_color` 目标中性灰输出 |
| I12 | HSV | `hsv` | `isp_eval_eval_hsv` | NV12 单帧 | `color_chart` / `neutral_guard` | `ref.color_chart` 目标色卡 + 网格 |
| I13 | 饱和度 | `saturation` | `isp_eval_eval_saturation` | NV12 单帧 | `color_patches` / `neutral_guard` | `ref.color_chart` 目标色卡 + 网格 |
| I14 | 对比度、亮度、明度 | `contrast_brightness` | `isp_eval_eval_contrast_brightness` | NV12 单帧 | `tone_steps` / `detail_guard` | `ref.full_color` 目标映射参考 |
| I15 | RGB/YUV Gamma | `gamma` | `isp_eval_eval_gamma` | NV12 单帧 | `gray_ramp` / `color_guard` | `ref.full_color` 目标 Gamma 参考 |
| I16 | 自适应 Gamma | `adaptive_gamma` | `isp_eval_eval_adaptive_gamma` | NV12 时序 `frame_count>=2` | `scene_target` / `flicker_guard` | 同时必需 `ref.dark` + `ref.bright` |
| I17 | R2Y / COLORTRANS | `color_transform` | `isp_eval_eval_color_transform` | NV12 单帧 | `color_bars` / `range_guard` | `ref.full_color` 目标 RGB8 输出 |
| I25 | 去雾 | `dehaze` | `isp_eval_eval_dehaze` | NV12 单帧 | `haze_region` / `detail_guard` | `ref.full_color` 无雾目标参考 |
| I26 | 温度补偿 | `temperature_compensation` | `isp_eval_eval_temperature_compensation` | NV12 时序 `frame_count>=2` 冷→热 | `scene_target` / `color_guard` | `ref.full_color` 稳定目标参考 |

## 3. 目标参考匹配规则与局限（v0.4.0）

- **明确目标 vs 盲目增强**：目标指标衡量 B 相对外部目标参考的误差/距离下降（亮度/色度/码值/色卡单元/时序漂移等），并同时检查 guard 副作用；单纯提高饱和度、提亮或拉对比若远离目标不算改善；A 与自身对照须无显著变化。目标参考必须由用户/实验设计提供且与 A/B 独立，不能从 A/B 反推或硬编码默认值。
- **共享自证校验**：`isp_eval_target_ref_check_frames()`（`src/core/target_ref.c`、`include/isp_eval/analysis.h`）由九个 v0.4 模块在直接求值 API 与真实 CLI 中共同调用，只复用已读入的 arm A 计分帧/目标参考帧视图，不额外消耗或重置 source、不扰动预热/读取失败测试；各模块原有格式/维度/网格/退化目标/读取错误/ROI/序列原因保持优先。
- **检测范围**：全帧参考按帧声明 `range/matrix` 与 `stride_y/stride_uv` 转 RGB8 后，仅当与 arm A **计分帧**逐像素完全相同才保守判自证；色卡参考仅当同尺寸整幅逐像素相同或全部契约网格单元 RGB 均值相同才判自证。自证返回 `UNVERIFIED`、指标全无效、副作用 `unmeasured`，原因 `reference_equals_input:<kind>[:full_image|:grid]:frame=<绝对帧号>`。单帧模块只检查计分帧；时序模块只检查 `start_frame .. start_frame+frame_count-1` 已读入的计分帧，warmup 帧不参与拒绝；从不与 B 比较。
- **不误杀与局限**：高度相似但非逐像素相同的参考、局部区域/单元相同、合法独立尺寸色卡、B 正确命中目标、旧模块均不拒绝；不依据样本名、文件名、`case_id`、路径或全图统计均值判断。该规则是**保守排除完整像素相同**，不能凭像素反推参考来源/意图，也不能识别经过缩放、加噪、重采样等处理后非逐像素相同的自证构造；参考匹配仍依赖实验者提供的目标质量与同源对齐，不能表述为绝对色准或真实 ISP 画质认证。
- **边界**：全部 25 模块均为输出域文件级 A/B 比较，不认证 RAW 内部处理/寄存器/标定/增益；不涉及实时设备控制或 3A 闭环；所有生成样本为 `synthetic_selfcheck`，不代表真实素材/真机画质。

## 4. 40 族完整清单与当前统计

| ID / 功能 | 当前状态 | 版本/模块 | 备注（范围/边界） |
|---|---|---|---|
| I01 黑电平 OBC/P1 | 已验证（文件级） | v0.3.0 `obc` | 输出域单帧 + guard；不能认证 RAW 内部 OBC/P1 |
| I02 静态/动态坏点、坏点簇 | 已验证（文件级） | v0.2.0 `dpc` | NV12 单帧坏点区 + guard；真机未验证 |
| I03 串扰 | 已验证（文件级） | v0.3.0 `crosstalk` | 输出域格纹 + guard 真纹理；不能认证 RAW 内部 |
| I04 LSC | 已验证（文件级） | v0.3.0 `lsc` | 输出域均匀性 + guard；不能认证 RAW 内部 LSC 标定 |
| I05 ALSC | 已验证（文件级） | v0.1.0 `alsc` | 合成自检/契约测试；真机未验证 |
| I06 Demosaic | 已验证（文件级） | v0.1.0 `demosaic` | PPM + `ref.full_color`；合成自检 |
| I07 RGBIR | 硬件/日志依赖 | 下一批（硬件） | 需专用 RGBIR 传感器/红外照明；不能以普通 Bayer 代替 |
| I08 CCM | 已验证（文件级） | v0.1.0 `ccm` | 色卡参考；缺可靠色卡参考不宣称绝对色准 |
| I09 彩转灰 | 已验证（文件级） | v0.4.0 `color_to_gray` | NV12 单帧；目标中性灰参考；仅输出域 |
| I10 去伪彩 | 已验证（文件级） | v0.3.0 `false_color` | 输出域假彩/彩边 + guard；边缘几何差异已解决 |
| I11 去紫边 PFC | 已验证（文件级） | v0.3.0 `pfc` | 输出域紫边 + guard；边缘几何差异已解决 |
| I12 HSV | 已验证（文件级） | v0.4.0 `hsv` | NV12 单帧；目标色卡网格；仅输出域 |
| I13 饱和度 | 已验证（文件级） | v0.4.0 `saturation` | NV12 单帧；目标色卡网格；盲增饱和不奖励 |
| I14 对比度、亮度、明度 | 已验证（文件级） | v0.4.0 `contrast_brightness` | NV12 单帧；目标映射参考；盲提亮/拉对比不奖励 |
| I15 RGB/YUV Gamma | 已验证（文件级） | v0.4.0 `gamma` | NV12 单帧；目标 Gamma 参考；仅输出域 |
| I16 自适应 Gamma | 已验证（文件级） | v0.4.0 `adaptive_gamma` | NV12 时序；`ref.dark`+`ref.bright`；无设备闭环 |
| I17 R2Y / COLORTRANS | 已验证（文件级） | v0.4.0 `color_transform` | NV12 单帧；目标 RGB8 输出参考 |
| I18 3DNR | 已验证（文件级） | v0.1.0 `3dnr` | 合成序列；完整帧/真机未验证 |
| I19 DeSpike | 已验证（文件级） | v0.2.0 `despike` | NV12 单帧；真机未验证 |
| I20 亮度降噪 | 已验证（文件级） | v0.2.0 `luma_nr` | NV12 单帧；真机未验证 |
| I21 色度降噪 | 已验证（文件级） | v0.2.0 `chroma_nr` | NV12 单帧；真机未验证 |
| I22 锐化 | 已验证（文件级） | v0.2.0 `sharpness` | NV12 单帧；真机未验证 |
| I23 WDR | 已验证（文件级） | v0.1.0 `wdr` | 合成单帧；真机未验证 |
| I24 HDR | 已验证（文件级） | v0.1.0 `hdr` | 合成单帧；真机长短曝未验证 |
| I25 去雾 | 已验证（文件级） | v0.4.0 `dehaze` | NV12 单帧；无雾参考；查光晕/过增强 |
| I26 温度补偿 | 已验证（文件级） | v0.4.0 `temperature_compensation` | NV12 时序冷→热；温度码不作摄氏度；无设备闭环 |
| A01 AE 统计 | 硬件/日志依赖 | 下一批 | 需设备 AE 统计/日志读出；统计快照不是画质提升 |
| A02 AE 控制 | 硬件/日志依赖 | 下一批 | 需实机开关灯 AE 闭环与画面/日志验证 |
| A03 抗频闪 | 硬件/日志依赖 | 下一批 | 需频闪灯与设备 AE/曝光日志 |
| A04 AE 策略/HDR/稳定器 | 硬件/日志依赖 | 下一批 | 需实机逆光/策略闭环 |
| A05 AWB 统计 | 硬件/日志依赖 | 下一批 | 需设备 AWB 统计/增益日志 |
| A06 AWB 控制 | 硬件/日志依赖 | 下一批 | 需实机灰卡换光 AWB 闭环 |
| A07 AF 查询 | 硬件/日志依赖 | 下一批 | 需设备 AF 查询/马达/状态日志 |
| A08 AF 窗口/滤波统计 | 硬件/日志依赖 | 下一批 | 需设备 AF 窗口/滤波统计读出 |
| A09 AF 搜索/跟踪 | 硬件/日志依赖 | 下一批 | 需实机近远靶 AF 闭环 |
| S01 初始化/版本/增益索引 | 硬件/日志依赖 | 下一批 | 设备初始化/版本/增益索引日志；不计画质收益 |
| S02 旁路 | 硬件/日志依赖 | 下一批 | 设备旁路开关/读回/恢复；旁路≠画质提升 |
| S03 IQ/标定加载 | 硬件/日志依赖 | 下一批 | 设备 IQ/标定加载状态+敏感靶；加载成功≠画质提升 |
| S04 DUMMY | 硬件/日志依赖 | 下一批 | 设备接口/占位记录；不纳入画质收益 |
| S05 日夜检测 | 硬件/日志依赖 | 下一批 | 需实机明暗渐变/日夜切换闭环 |

统计（截至 v0.4.0）：已验证 **25** 族（上述 I01–I06、I08–I26 中除 I07 外的全部 25 个文件级模块），开发中 **0** 族，未实现离线族 **0** 族，硬件/日志依赖 **15** 族（I07 + A01–A09 + S01–S05），合计 40 族。

## 5. 剩余 15 族：设备/日志范围与下一批清单

以下 15 族**不能**由纯文件版离线评估器覆盖，下一批需先建立设备桥、统计/日志采集与实机素材闭环；在此之前保持“硬件/日志依赖”，不得用文件自造数据冒充或提前标为已验证。清单按具体 ID/名称列出：

1. **I07 RGBIR**：专用 RGBIR 传感器 + 红外照明；需要对应硬件与原始/输出对照，不能以普通 Bayer 替代。
2. **A01 AE 统计**：设备 AE 统计快照/日志（遮挡/移开响应）；统计变化不是画质收益。
3. **A02 AE 控制**：实机开关灯 AE 闭环日志与画面，主体恢复目标亮度且不反复抽动。
4. **A03 抗频闪**：同频闪灯下实机 AE/曝光与帧间亮度波动日志/画面。
5. **A04 AE 策略/HDR/稳定器**：实机逆光/动态场景策略闭环，主体稳定与亮部细节。
6. **A05 AWB 统计**：设备 AWB 统计/增益日志（冷暖切换响应），不能只看稳定标志。
7. **A06 AWB 控制**：实机灰卡换光 AWB 闭环，中性偏色与恢复速度。
8. **A07 AF 查询**：设备 AF 查询/马达位置/稳定状态日志。
9. **A08 AF 窗口/滤波统计**：设备 AF 窗口/滤波统计读出（近远双靶响应）。
10. **A09 AF 搜索/跟踪**：实机近远靶 AF 搜索/跟踪闭环，少拉风箱。
11. **S01 初始化/版本/增益索引**：设备初始化、版本/增益索引日志；仅状态，不计画质收益。
12. **S02 旁路**：设备旁路开关/读回与画面恢复；旁路成功不是画质提升。
13. **S03 IQ/标定加载**：设备 IQ/标定加载状态 + 敏感靶实测；加载成功不是画质提升。
14. **S04 DUMMY**：设备 DUMMY 接口/占位行为记录；无明确画质行为时不纳入收益。
15. **S05 日夜检测**：实机明暗渐变/日夜切换闭环，不来回跳。

## 6. 四套样本生成器与 77 例 / 161 负例

| 生成器 | 内部版本 | 目录 | 用例数 | 说明 |
|---|---|---|---|---|
| `isp_eval_synth` | 0.1.0（冻结） | `tools/synth/` | 19 | 原 6 模块历史合成样本，仅历史回归/兼容 |
| `isp_eval_synth_detail` | 0.2.0（冻结） | `tools/synth_detail/` | 15 | v0.2 五细节模块各正例/副作用/不变例 |
| `isp_eval_synth_optics` | 0.3.0（冻结） | `tools/synth_optics/` | 16 | v0.3 光学模块 15 标准例 + `synthetic_obc_crushed` |
| `isp_eval_synth_render` | 0.4.0（冻结） | `tools/synth_render/` | 27 | v0.4 九模块各正例/副作用/不变例，含独立目标 PPM |

- 77 例 = 19 + 15 + 16 + 27；实际 CLI 复核 77 例全部按预期判定/模块/有效指标/报告 CSV/局部图结构通过，报告 `evaluator_version` 应含当前产品版本 `0.4.0`、`contract_version=1`、`provenance=synthetic_selfcheck` 与冻结 `data_note`。
- 161 个负例 = 原 QA 13 + `qa_detail` 25 + `qa_optics` 29 + `qa_render` 94；其中 `qa_render` 覆盖 `ref_equals_input`/`degenerate_ref`/`refs_identical`/缺/无效/截断参考、ROI 缺失、开关未确认、帧越界等；全部按契约返回 `unverified`（或无报告退出码错误），无失败、无跳过。
- 历史冻结：v0.1.0 的 19 例与 v0.2.0 的 15 例、旧 50 例与旧 67 负例均保持回归/兼容意义；既有历史内容保持冻结未改。

## 7. 版本、复验与边界汇总

- 版本：产品版本 `0.4.0`（`CMakeLists.txt` 与 `ISP_EVAL_VERSION_STRING` 一致），CLI 输出 `isp-eval 0.4.0+git.<commit>`，`ISP_EVAL_CONTRACT_VERSION=1`、schema `1` 不变；四套生成器内部版本维持各自冻结值（0.1.0/0.2.0/0.3.0/0.4.0）。
- 全量复验（最终提交后由干净构建重新执行）：CTest 168/168、0 failed、0 skipped；实际 CLI 77 样本与 161 负例全部通过；构建零告警。结果仅用于合成自检与工具链路验证，不代表真实 ISP 或真机画质改善。
- 文件级边界：25 模块均仅输出域/合成自检；不读 RAW、不实现 ISP、不驱动设备；参考匹配规则为保守排除完整像素相同，不能凭像素断定参考来源，也不保证检测所有非逐像素相同的自证构造；真实同源素材、真实 ISP 输出与真机画质仍未验证。
- 模块边界：各模块实现位于各自 `src/<id>/**`、`tests/<id>/**`、`docs/<id>.md`；公共接口、顶层构建与公共文档由公共层维护；接口、清单 schema 与历史模块行为保持兼容。
