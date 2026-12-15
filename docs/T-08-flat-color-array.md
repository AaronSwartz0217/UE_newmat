# T-08 纯色材质数组方案（场景像素材质矫正）

> 状态：T-08.1 ~ T-08.8 已实现并在测试副本上跑通（审计 / 颜色表 / 槽位布局 / 纯色 MI / 槽位重建 / 双区槽 / 全量重展 UV0 + 采样烘焙 / 覆盖率采样 + 便捷面板）；2026-12-15 晚已完成 1518最终 双槽换皮交付、`Char/<怪物名>/{mesh,material,texture}` 目录规范化与 `A_MaterialShader` 元素材质统一，详见第 19 节；批次回退与多通道烘焙待做
> 关联云文档：T-08 场景像素材质矫正（飞书 wiki）
> 适用引擎：UE 5.4.4 源码版（`D:/UE54/UnrealEngine-5.4.4-release`）+ 工程 `D:/nibs`

---

## 1. 背景

外部交付的怪物资产（SkeletalMesh + 动画）使用"像素点 UV"：每个面的 UV 收缩到共享调色板贴图的单个纹素上，视觉上是纯色平涂。

这种做法的直接后果：

- UV0 没有连续展开布局，无法承载细节贴图、效果贴图、溶解/描边等效果材质；
- UV 不能参与任何依赖连续 UV 的后期处理；
- 材质结构是"一张共享调色板 + 极少几个材质"，难以按效果需求派生。

## 2. 目标与非目标

### 目标

1. UV0 重排为正常可用的展开布局（可用于细节/效果贴图）。
2. 外观保持原有平涂配色（每个面的颜色不变）。
3. 材质结构收敛为 **1 个父材质 + N 个纯色 MI**（即"纯色数组 + 父级材质"）。
4. 资产原地修改：路径、蓝图引用、动画、关卡引用全部不变。
5. 全流程：只读审计 → 预演 → 分批写入 → 批次回退。

### 非目标

- 不做 SkeletalMesh → StaticMesh 转换（怪物需要骨骼动画，且类型不同无法自动替换引用）。
- 不做顶点色方案（MeshDescription 无颜色属性；骨骼网格顶点色是 per-vertex，每面一色需拆点，会牵动 SkinWeight 与 Morph）。
- 不改骨骼、不动动画与动画蓝图。
- 不做光照烘焙。

## 3. 结论

可行。

- UV 展开与网格描述回写都有公开 API，且不需要重编引擎；
- 颜色承载不依赖贴图，改为"按颜色切材质槽 + 每色一个纯色 MI"；
- 代价是 draw call 随颜色数增长、Lit 后外观会变，需要通过颜色量化与槽数上限控制。

## 4. 已核实的技术事实

| 事实 | 结论与影响 |
|---|---|
| `FMeshDescription` 没有颜色属性 | 顶点色无法经网格描述回写；骨骼网格 `FSoftSkinVertex::Color` 是 per-vertex，每面一色必须拆点，影响 SkinWeight / Morph。故不采用顶点色。 |
| UV 是 per-corner（vertex instance）属性 | 可以只改 UV、不动拓扑：不增删顶点，SkinWeight、Morph、动画与骨骼引用全部不变，可原地保存。 |
| 骨骼网格支持按 LOD 读写网格描述 | `GetMeshDescription` / `CloneMeshDescription` / `CommitMeshDescription` 可用；Morph 在 5.4 以网格描述顶点属性存在，由 `UpgradeMorphTargets` 处理。 |
| PolygonGroup 带材质槽名 | `FMeshDescriptionBuilder::AppendPolygonGroup(MaterialSlotName)` 设置 `MaterialSlotName`；提交后成为独立 Section。 |
| Section 即 draw call | `FSkelMeshSection::MaterialIndex` 决定材质槽；每个 Section 一次 draw call + 一次骨骼矩阵绑定。 |
| xatlas 随引擎提供且已加载 | `XAtlasWrapper::ComputeUVs` 为公开 API；编辑器已挂载 GeometryProcessing 与 UVEditor，无需重编引擎。 |

## 5. 方案

### 5.1 总览

```
审计（只读）
  → 取色 + 颜色量化聚类
  → 按（颜色 + 原槽语义）重组 PolygonGroup
  → 重建材质槽 + 生成/复用纯色 MI
  → UV0 展开（per-corner，不改拓扑）
  → 提交网格描述 + 保存
  → 变更日志 + 备份 + 批次回退
```

### 5.2 步骤 1：审计（只读）

逐资产统计：

- 面数、LOD 数、材质槽数、是否有 Morph、是否有透明/双面/遮罩槽；
- 像素 UV 判定：逐面计算 UV 包围盒，是否小于一个纹素；像素 UV 面占比超过阈值即判定；
- 颜色分布：按旧 UV 采样调色板，去重后的颜色数（预估材质槽数）；
- 引用的调色板贴图、采样过滤模式、贴图尺寸。

输出 CSV 到 `Saved/NibsT08`，供前后对比。

### 5.3 步骤 2：取色与颜色量化

- 每面用旧 UV0 的纹素中心从调色板采样，得到面颜色；
- 用线性空间 RGB 距离做聚类量化，合并近似色（阈值可配，默认按视觉不可辨差异）；
- 输出每个模型一份颜色表（颜色 → 面集合）。

### 5.4 步骤 3：材质槽重组

- 分组键 = **（量化后颜色，原材质槽语义）**。不能只按颜色：原模型的透明、双面、遮罩语义必须跟着走，否则透明面会变不透明；
- 每个分组一个 PolygonGroup，设置 `MaterialSlotName` 为稳定命名（如 `T08_C03_Opaque`）；
- 同色面不需要几何连续，直接归入同一 PolygonGroup 即可；
- 多 LOD 统一使用 LOD0 的颜色表（其他 LOD 按最近面/同位置映射），避免 LOD 切换错材质。

### 5.5 步骤 4：父材质与 MI

- **父材质只做 1 个**（按语义变体最多 3 个：Opaque / TwoSided / Masked 或 Translucent）。每个父材质是一套 Shader，N 个父材质会有 N 套变体，不允许；
- 父材质内容：纯色简单光照（Default Lit），颜色、粗糙度、高光、双面/遮罩全部参数化；
- 颜色由 MI 的 Vector 参数承载，MI 按颜色值全局去重复用（同色共用一个 MI），统一目录与命名（如 `/Game/NibsTools/Generated/MI_Flat_<HEX>`）；
- 可提供 Unlit 变体：若美术不接受光照后的明暗过渡，父材质切 Unlit，视觉与原资产一致。

### 5.6 步骤 5：UV0 展开

- 按 LOD 三角化（绑定姿态位置）→ xatlas 展开（按面角与平滑分组切岛、按纹素密度打包）；
- 结果按原 corner 顺序写回 UV0，**不重建拓扑**；
- 纯色材质不依赖 UV，展开后的 UV0 全部留给后续效果（细节贴图、UV 动画、溶解等）。

### 5.7 步骤 6：提交、保存与回退

- 逐 LOD `CommitMeshDescription` → 对齐 `USkeletalMesh::Materials` 槽位 → 保存资产；
- 写入前把原资产文件复制到 `Saved/NibsT08/Backup/<批次ID>/`；
- 变更日志使用单行 JSONL（便于回退解析），记录资产、颜色表、槽位映射、文件哈希；
- 回退按批次整文件还原，回退后校验哈希一致。

## 6. 模块拆解

| 编号 | 模块 | 输入 | 输出 | 写资产 | 关键依赖 / 验收 |
|---|---|---|---|---|---|
| T-08.1 | 像素 UV 与颜色审计（已实现） | 目录 / 选中资产 / 当前关卡 | CSV：资产、面数、像素 UV 面占比、颜色数、贴图、LOD、材质槽、Morph | 否 | 只读；清单可稳定复现 |
| T-08.2 | 取色与颜色量化（已实现） | 旧 UV0 + 调色板 | 资产级颜色表 JSON（可手改 overrides）+ CSV | 否 | 人工校正 merge / replace / exclude 后可稳定重算颜色数与槽名 |
| T-08.3 | 材质槽重组（预演已实现） | 颜色表 + 原槽语义 | 每 LOD 新槽位布局 JSON / CSV（槽名、面数、来源槽、Section 前后数） | 预演否 / 应用是 | Section 数 ≤ 阈值；透明/双面语义保持 |
| T-08.4 | 父材质与 MI（已实现） | 颜色表 / 槽位布局 | 父材质 + 复用 MI（默认输出目录在允许根内） | 是（新资产） | 父材质 ≤ 3 个变体；MI 全局去重；只允许 /Game/RPGMonsterWave2PBR |
| T-08.3 | 材质槽重组 | 颜色表 + 原槽语义 | 每 LOD 新槽位布局 JSON / CSV（槽名、面数、来源槽、Section 前后数） | 预演否 / 应用已实现（T-08.5） | Section 数 ≤ 阈值；透明/双面语义保持 |
| T-08.4 | 父材质与 MI | 颜色表 / 槽位布局 | 父材质 + 复用 MI（默认输出目录在允许根内） | 是（新资产） | 父材质 ≤ 3 个变体；MI 全局去重；只允许 /Game/RPGMonsterWave2PBR |
| T-08.5 | UV0 重展开 | 各 LOD | 新 UV0（per-corner） | 预演否 / 应用是 | 拓扑、顶点数、权重、Morph 零变化 |
| T-08.6 | 提交与回退 | 预演报告 | 单行 JSONL + 备份目录 | 是 | 整批回退后文件哈希一致 |
| T-08.7 | 面板与报告 | 工具入口 | 审计 / 预演 / 执行 / 回退 | 否 | 回退入口内置面板；日志统一在 Saved |

> 编号说明：本文最初把「槽位重组落盘（写网格描述 + 换材质）」放在 T-08.3 的“应用”分支里，实现时独立成 `UNibsT08ApplyLibrary`（菜单名 T-08.5），因此 T-08.5 现在指**材质槽重建**，UV0 重展开顺延为 T-08.5b。

实现形态：项目内置编辑器模块（Type=Editor，例如 `NibsMeshTools`），注册到 NIBS 工具集与现有面板，不新建独立插件。网格描述写回、图集/颜色计算必须 C++，Python 只做入口与报告。

### 6.1 T-08.5 实现要点与实测结论

| 结论 | 说明 |
|---|---|
| 改造必须落在网格描述上 | 这些怪物的 **LOD0 是网格描述按 `PercentTriangles=0.5` 简化生成的**（例：BlackKnight 网格描述 4794 面 → 渲染 2396 面），提交网格描述后引擎会按同一套简化设置重建 LOD，外观不变。 |
| 只改 `FSkeletalMeshLODModel` 不持久 | 编辑器 `Build()` 会从网格描述重建 LODModel，或命中 DDC 直接用缓存覆盖 Sections；实测改完保存、重开即回退。 |
| 骨骼网格的 UV 要按 vertex instance 读 | 骨骼网格的网格描述没有静态网格那套三角形 UV 索引（`GetTriangleUVIndices()` 无效），UV 在 `MeshAttribute::VertexInstance::TextureCoordinate`；这是 T-08.1~08.3 之前回退渲染数据的原因，现已修正 `FMeshDescriptionUVSource`。 |
| PolygonGroup ID 必须等于材质槽下标 | 提交时 `Face.MatIndex` 取的是 `PolygonGroupID.GetValue()`，所以实现里复用原组 ID、按需补建、从尾部删除多余组，保证 `0..N-1` 连续，并显式设置 `Materials` 的 `MaterialSlotName` / `ImportedMaterialSlotName`。 |
| 简化会吃掉极小的色块 | LOD0 简化后面数过少的色块会被丢弃，Section 数可能比色数少 1（实测 LizardWarrior_SK 14 色 → 13 Section），只告警不拦。 |

实测（测试副本 `/Game/NibsT08Sandbox/RPGMonsterWave2PBR`，11 个怪物）：11/11 由 1 个槽变为 7~20 个槽（合计 152 槽），材质全部指向 `MI_Flat_<HEX>`；新开进程重新加载后 Section 与槽位保持不变；源目录 `/Game/RPGMonsterWave2PBR` 的 11 个网格文件 mtime 全部未变。

## 7. 性能口径与阈值

| 每模型颜色槽数 | 判断 |
|---|---|
| ≤ 8 | 推荐，基本无感 |
| 9 ~ 16 | 可行，需按同屏怪物数量实测 |
| > 16 | 建议提高量化阈值合并近似色；仍超限则降级为图集方案 |

- 每个 Section = 一次 draw call + 一次骨骼矩阵绑定；骨骼网格多 Section 的成本高于静态网格；
- 材质数不增加（父材质 1~3 个 + 全局 MI 池），但 Section 数会增加，需要在 Q3 上按"同屏怪物数 × 槽数"实测；
- 贴图内存下降：不再需要每模型图集，仅保留原共享调色板（改造完成后可评估是否彻底移除）。

## 8. 风险与规避

| 风险 | 规避 |
|---|---|
| 外观从 Unlit 变 Lit，暗部变暗、出现高光 | 提供 Unlit 父材质变体；上线前用同视角对比截图确认 |
| 颜色数过多导致 Section 暴涨 | 颜色量化阈值可配 + 每模型槽数硬上限；超限降级图集 |
| 原材质槽语义丢失（透明/双面/遮罩） | 分组键包含原槽语义；预演阶段逐槽列出 |
| 多 LOD 颜色/槽位不一致 | 统一使用 LOD0 颜色表；提交后逐 LOD 校验槽数 |
| `Materials` 数组未按新 slot 自动扩充 | 已实测：不会自动扩充，T-08.5 提交前显式重写 `Materials`（槽名与 PolygonGroup 名一致） |
| MI 数量膨胀 | 全局按颜色值去重 + 固定生成目录 + 命名规范 |
| 提交不可逆 | 写入前文件级备份；SVN 作为最终兜底 |
| xatlas 耗时与内存 | 分批 + 限流并发，避免重演编译期内存压力 |
| UV0 与光图冲突 | Quest 端不烘焙光照；PC 端如需光图，单独安排光图 UV 通道 |

## 9. 验收标准

- 外观：与原模型同角度截图逐面比对，纯色面无可感知色差（Lit 变体则确认美术已接受光照差异）。
- UV：UV0 为连续岛、无翻转、面积利用率达到设定阈值，可直接用于效果贴图。
- 数据：资产路径、蓝图/动画/关卡引用、骨骼、Morph、SkinWeight 全部不变。
- 性能：材质数不增加；Section 数在阈值内；Q3 同屏实测帧率不低于基线。
- 可回退：任一批次回退后资产文件哈希与备份一致，重开编辑器无引用丢失。

## 10. 待验证项（依赖样本）

1. ~~`CommitMeshDescription` 是否会按新 `MaterialSlotName` 自动扩充 `USkeletalMesh::Materials`~~ —— 已实测：不会，T-08.5 显式重写 `Materials`。
2. 带 Morph 的样本在提交后形变、权重是否逐顶点一致。
3. 实际颜色数分布（决定量化阈值与槽数上限）。
4. 透明/双面槽在原资产中的占比与语义。
5. Q3 上多 Section 骨骼网格的实测开销。

## 11. 使用方式

### 11.1 运行环境与入口

工具是工程内置编辑器模块 `NibsMeshTools`（Type=Editor），随 `SeamlessEditor` 目标编译；编辑器内入口全部在 `Tools > NIBS` 下，并拆成两个互不依赖的功能：

- **T-08-A 按颜色分材质槽**：旧链路，按（颜色，原槽语义）拆槽并挂纯色 MI，保留像素平涂外观。
- **T-08-B 自动展开 UV + 烘焙**：新链路，重展 UV0 + 烘焙底色贴图 + 双区槽，解决「UV0 是像素点、无法承载效果贴图」的问题。

两条链路可以独立使用：只想换材质结构走 A；想要连续 UV 与贴图走 B。无头或批处理场景走蓝图库 + Python（见 11.5）。产物统一落在工程 `Saved/NibsT08/` 下，按能力分子目录：`T08_Audit_*`（审计）、`ColorTables`、`SlotLayouts`、`MaterialPlans`、`ApplyReports`、`BakeReports`。

### 11.2 菜单入口一览

**T-08-A 按颜色分材质槽**（`Tools > NIBS > NIBS T-08-A 按颜色分材质槽`）

| 阶段 | 菜单项 | 是否写资产 | 产物 |
|---|---|---|---|
| 1 审计 | NIBS T-08 审计：选中资产 / 当前目录 | 否 | `Saved/NibsT08/T08_Audit_<时间戳>.csv`（逐资产）+ `_colors.csv`（颜色桶） |
| 2 颜色表 | NIBS T-08.2 颜色表：选中资产 / 当前目录 | 否 | `Saved/NibsT08/ColorTables/<资产名>_color_table.json` + 同名 `.csv` |
| 2b 人工校正 | NIBS T-08.2 应用颜色表校正 | 否（只改 JSON） | 重算有效颜色数、逐色占比与稳定槽名 `T08_C01_FFAA00` |
| 3 槽位预演 | NIBS T-08.3 槽位布局预演：选中资产 / 当前目录 | 否 | `Saved/NibsT08/SlotLayouts/<资产名>_slot_layout.json` + `.csv` |
| 4 材质方案 | NIBS T-08.4 材质方案预演：当前目录 / 选中资产 | 否 | `Saved/NibsT08/MaterialPlans/<计划名>_material_plan.json` + `.csv` |
| 4b 生成材质 | NIBS T-08.4 生成纯色材质：当前目录（先弹确认） | 是，仅新增材质资产 | `<允许根>/NibsT08/Generated/M_NibsFlat_<变体>` 与 `MI_Flat_<HEX>` |
| 5 测试副本 | NIBS T-08 复制测试副本：当前目录 | 是，复制出副本 | `/Game/NibsT08Sandbox/<目录名>`（源目录不动） |
| 5b 允许根 | NIBS T-08 编辑允许写入根 | 否 | `Saved/NibsT08/allowed_roots.txt`（保存后下次操作生效） |
| 6 槽位重建 | NIBS T-08.5 槽位重建探测：当前目录（只读）/ 应用纯色槽位：当前目录（写，先弹确认） | 探测否 / 应用是 | `Saved/NibsT08/ApplyReports/T08_Apply_<目录>_<时间>[_dryrun].json` + `.csv` |
| 7 看报告 | 各能力自带的「打开颜色表 / 打开槽位布局 / 打开材质方案 / 打开报告目录」 | 否 | 直接打开对应产物目录 |

**T-08-B 自动展开 UV + 烘焙**（`Tools > NIBS > NIBS T-08-B 自动展开 UV + 烘焙`）

| 步骤 | 菜单项 | 是否写资产 | 产物 |
|---|---|---|---|
| 1 测试副本 | 复制测试副本：当前目录 | 是，复制出副本 | `/Game/NibsT08Sandbox/<目录名>` 或用户指定写入根 |
| 2 展开 + 烘焙 | 展开 + 烘焙：选中网格 / 当前目录 | 是，写 UV/贴图/材质 | `<允许根>/<网格>`、`Textures/T_Baked_*`、`Materials/M_T08_Baked_*` |
| 3 看报告 | 打开烘焙报告目录 | 否 | `Saved/NibsT08/BakeReports/T08_Bake_*_<时间>.json` |

烘焙质量按 UV 守则自动选：≤3000 面用 1024 + 6px gutter，更大用 2048 + 8px gutter；图表迭代 4 次、MaxCost 4、暴力打包 + 4x4 对齐。

### 11.3 推荐流程（按资产批次执行）

1. **审计定级**：T-08.1 扫目录，看 `Verdict` 列是否为 `PixelUV`；`Mixed` 说明只有部分面是像素 UV。
2. **颜色表与人工校正**：T-08.2 落盘 JSON 后手改 `overrides`（`merge` 并色 / `replace` 改色 / `exclude` 排除），再点「应用颜色表校正」重算颜色数与槽名。
3. **槽位预演**：T-08.3 看每 LOD 的 Section 前后数与逐槽面数；单模型超过 8 槽提示，超过 16 槽建议先合并颜色。
4. **复制测试副本**：真正写资产前先「复制测试副本」，后续操作全部指向 `/Game/NibsT08Sandbox/<目录名>`，保证源目录 mtime 不变。
5. **生成父材质与纯色 MI**：T-08.4 先出方案 JSON 核对变体数与颜色数，再「生成纯色材质」（父材质按变体最多 3 个，MI 按颜色全局去重）。
6. **探测再应用**：T-08.5 先只读探测，确认槽名 / 面数 / Section 数符合预期，再「应用纯色槽位」，应用前二次确认。
7. **校验**：看报告里的 Section 前后数与材质路径是否都指向 `MI_Flat_<HEX>`；重开编辑器确认 Section 与槽位不回退；确认源目录网格文件时间未变。

### 11.4 安全边界：允许写入根与沙盒

- **允许写入根**：`Saved/NibsT08/allowed_roots.txt`，一行一个、支持逗号分隔、`#` 注释；默认只有 `/Game/RPGMonsterWave2PBR`，之后加入沙盒根 `/Game/NibsT08Sandbox`。目录或输出根不在列表内时工具直接拒绝，不扫也不写。
- **沙盒**：T-08.5 只接受 `SandboxRoot`（默认 `/Game/NibsT08Sandbox`）下的网格，且必须同时在允许写入根内，真实资产只能在副本上验证。
- **只读优先**：审计、颜色表、槽位预演、材质方案预演、槽位重建探测都不写资产；生成材质 / 复制副本 / 应用槽位都会先弹确认框。
- **回退兜底**：当前按资产原地保存，批次备份与 JSONL 回退属于 T-08.6 尚未实现，现阶段依赖 SVN 兜底。

### 11.5 Python 与无头调用

每个能力都是蓝图库，Python 用 `unreal` 直接调用；带出参的函数成功返回结构体、失败返回 `None`，bool 属性去掉 `b` 前缀（`bCommitted` → `committed`）。

```python
import unreal

root = "/Game/NibsT08Sandbox/RPGMonsterWave2PBR"
options = unreal.NibsT08ApplyOptions()   # 默认 sandbox_root=/Game/NibsT08Sandbox、apply=False
options.apply = False                    # 探测：只读

probe = unreal.NibsT08ApplyLibrary.probe_slot_rebuild_for_content_path(root, options)
if probe is None:
    raise RuntimeError("探测被拒绝：检查目录是否在允许写入根内、是否在 SandboxRoot 下")

print(unreal.NibsT08ApplyLibrary.get_apply_report_dir())

options.apply = True                     # 应用：写网格描述 + 保存资产
result = unreal.NibsT08ApplyLibrary.apply_slot_rebuild_for_content_path(root, options)
```

无头执行（编辑器需先关闭，日志 `Saved/Logs/Seamless.log` 每次运行会覆盖）：

```bat
UnrealEditor-Cmd.exe D:\nibs\Seamless.uproject -run=pythonscript -script=D:\nibs\Saved\NibsT08\apply_t085.py -unattended -nosplash -NullRHI -stdout -NoLogTimes
```

### 11.6 常见问题

| 现象 | 原因 | 处理 |
|---|---|---|
| 探测返回空 / 操作被拒绝 | 目录不在允许写入根，或不在 `SandboxRoot` 下 | 在 `allowed_roots.txt` 补根（保存后下次生效），或先复制测试副本 |
| 提示「没有可读的调色板贴图」 | 网格材质已换成纯色 MI，读不到调色板 | 已内置兜底：按颜色表的 `PaletteTexture` 名字在允许根内扫描同名贴图 |
| 实际 Section 数比颜色数少 1 | LOD0 按 `PercentTriangles` 简化，面数过少的小色块被丢弃 | 只告警不拦截；面积极小的颜色可考虑 `merge` |
| 保存后重开又回退成 1 个槽 | 只改了 LODModel，没提交网格描述 | 必须走 `CommitMeshDescription` 路径（T-08.5 已按此实现） |
| Python 取不到属性 / 参数名报错 | bool 属性去 `b` 前缀；简化百分比字段名是 `num_of_triangles_percentage` | 用 unreal 反射名，不要照抄 C++ 变量名 |

## 12. 工作原理

### 12.1 一句话链路

用旧 UV0 的纹素中心从调色板取每面颜色 → 归到人工校正后的颜色表 → 以「（颜色，原槽语义）」为键重建网格描述的 PolygonGroup 与材质槽 → 每个槽挂一个纯色 MI → 提交网格描述并按原 LOD0 简化设置重建 LOD 与渲染数据 → 保存资产。UV0 此时仍是旧的像素 UV，重展开在 T-08.5b 处理。

### 12.2 逐面取色与量化

- **像素 UV 判定**：逐三角形取 UV0 包围盒换算纹素尺寸，包围盒 ≤ 阈值（默认 1.5 texel）记为像素点 UV；面占比 ≥ 阈值（默认 0.6）判定整模型为像素 UV。
- **取色**：按三角形 UV 中心在调色板贴图最近邻采样；调色板按「名字 + sRGB + 颜色数」打分从材质引用贴图里选。
- **量化**：sRGB 8bit 空间按通道差值（默认 6）合并近似色；hex 是唯一权威值，线性色每次按 hex 重算。
- **人工校正**：`merge` / `replace` / `exclude` 只写在颜色表 `overrides`，重算时排除色不计入分母，手改槽名保留、自动名重排。

### 12.3 材质槽重建：为什么是 PolygonGroup

Section 的 `MaterialIndex` 决定用哪个材质槽，而它来自网格描述里每个面的 PolygonGroup ID。所以「按颜色分材质槽」等价于「按颜色给面分 PolygonGroup」，同色同语义的面归到同一组，不需要几何连续。

- **PolygonGroup ID 必须等于材质槽下标**：提交时 `Face.MatIndex` 取 `PolygonGroupID.GetValue()`，实现里复用原组 ID、按需补建、再从尾部删除多余组，保证 `0..N-1` 连续。
- **`Materials` 不会自动扩充**：实测提交后槽位不会自己变长，必须显式重写，并让 `MaterialSlotName` / `ImportedMaterialSlotName` 与 PolygonGroup 名一致。
- **语义跟着原槽走**：分组键含原槽的透明 / 遮罩 / 双面语义，避免纯色 MI 把半透明面变不透明。

### 12.4 提交顺序（决定改动能否持久）

1. `ModifyMeshDescription` 打开网格描述，先校验 PolygonGroup 是否连续；
2. 用 `FStaticMeshAttributes` 的 `MaterialSlotName` 属性写槽名，再逐面 `SetPolygonPolygonGroup`；
3. 从尾部删除多余 PolygonGroup，保证 `0..N-1`；
4. `CommitMeshDescription` 提交；
5. `BuildLODModel` + `Mesh->Build()` 重建 LOD 与渲染数据，`FSkinnedAssetCompilingManager::FinishCompilation` 等待异步构建完成；
6. 核对材质下标是否越界、Section 数与预期是否一致（越界 / 空 Section 致命，数量差异只告警），最后 `PromptForCheckoutAndSave` 保存。

### 12.5 关键实测结论

| 结论 | 依据 |
|---|---|
| 改造必须落在网格描述上 | 这些怪物的 LOD0 由网格描述按 `PercentTriangles=0.5` 简化生成（例：BlackKnight 网格描述 4794 面 → 渲染 2396 面），提交后引擎按同一套简化设置重建，外观不变。 |
| 只改 LODModel 不持久 | 编辑器 `Build()` 会从网格描述重建 LODModel，或命中 DDC 用缓存覆盖 Sections；实测改完保存、重开即回退成 1 个 Section。 |
| 骨骼网格 UV 要从 vertex instance 读 | 骨骼网格的网格描述没有静态网格那套三角形 UV 索引（`GetTriangleUVIndices` 无效），UV 在 `MeshAttribute::VertexInstance::TextureCoordinate` 上。 |
| 简化会吃掉极小色块 | LOD0 简化后面数过少的色块被丢弃，Section 数可能比色数少 1（实测 LizardWarrior_SK 14 色 → 13 Section），只告警不拦。 |
| 方案可重复执行且持久 | 测试副本 11 个怪物 1 槽 → 7~20 槽（合计 152 槽），材质全部指向 `MI_Flat_<HEX>`，新进程重新加载后 Section 与槽位保持，源目录网格 mtime 未变。 |

## 13. UV 拆分守则（缝少、拉伸均匀、缝位隐蔽）

适用范围：T-08.7 全部展开 + 烘焙，以及后续所有自动或半自动重展开 UV 的流程。三条底线：**缝要少、拉伸要匀、缝位要隐蔽**。

### 13.1 缝位（放在哪）

1. 禁止在视觉主导面切开：腹部、脸部、胸口、大面积平涂面一律不得作为缝的落点。
2. 缝优先落在：背面、内侧、关节褶皱、几何硬边、结构分界处。
3. 自动展开（xatlas）只提供候选缝位，**缝位必须人工确认**；确认不通过不得进入烘焙。
4. 同一部件的缝要尽量少而长，禁止把连续表面切成多个细碎小岛。

### 13.2 拉伸（不能变形）

1. 同一 UV 岛内最长与最短方向的 texel 密度比 ≤ 1.5；超过即判定拉伸过大，需重展或调图表参数。
2. 同一网格内各岛的平均 texel 密度差异 ≤ 20%，避免局部模糊、局部锐利。
3. 拉伸与覆盖率冲突时优先保拉伸：覆盖率可降到 60% 左右，不允许以拉长为代价塞满图集。

### 13.3 岛数与分辨率

1. 岛数量以几何实际连通性为下限：模型分离部件多、硬边多时，调参无法继续下降（实测 MaxIterations 8 / MaxCost 10 / 法线权重 0.5 仍停在 127 岛），只能人工合并或接受。
2. 分辨率按面数选：单网格 ≤ 3000 面用 1024，3000~8000 面用 2048；分辨率翻倍，缝的视觉宽度约减半。
3. gutter 下限：1024 贴图 ≥ 4 texel，2048 贴图 ≥ 8 texel。
4. 扩边必须用「邻域出现次数最多的颜色直接复制」，**禁止邻域平均**：平均会把相邻岛颜色混成过渡带，放大后就是一条可见的缝。

### 13.4 验收方法

1. 视口 360° 环绕 + 近距离贴脸检查，重点看腹部、面部、四肢内侧。
2. 拉远到整屏可见，检查是否有细亮线 / 细暗线。
3. 烘焙报告颜色自检通过：误差三角形 ≤ 0.5%（2250 面不超过 11 面）。

### 13.5 现状数据（WormMonster_SK，2250 面）

| 版本 | 贴图 | gutter | UV 岛 | 覆盖率 | 结论 |
|---|---|---|---|---|---|
| 原版 | 1024 | 2 | 139 | 70.6% | 缝明显，不达标 |
| A `/Game/T08_Baked_SeamFixA` | 1024 | 6 | 127 | 64.5% | 内存不变，缝宽约减半，待人工定缝位 |
| B `/Game/T08_Baked_SeamFixB` | 2048 | 8 | 127 | 68.8% | 缝最不明显，贴图内存约 4 倍，Quest 端需评估 |

### 13.6 工具侧已落地

1. `FNibsT08BakeOptions` 新增：`ChartMaxIterations`、`ChartMaxCost`、`ChartNormalDeviationWeight`、`ChartMaxArea`、`bBruteForcePack`、`bBlockAlignPack`。
2. gutter 扩边由「邻域平均」改为「出现次数最多的颜色直接复制」，消除岛边混色晕带。
3. 自动流程只解决「缝的数量、拉伸、gutter」，**缝的位置**必须人工指定。

### 13.7 UV 与烘焙的绑定（原子操作）

1. UV 一旦变化（重展、改缝位、改图表参数、改分辨率/gutter），**必须重新烘焙贴图**，禁止沿用上一次的 `T_Baked_*`。
2. 理由：烘焙贴图是按新 UV 逐 texel 栅格化生成的，UV 变了但贴图不重烘，采样位置整体错位，表现为拉花、错色、缝变宽。
3. 展开与烘焙必须成对执行：`BakeUVAndColors` 每次都会重写 `T_Baked_*` 并重建 `M_T08_Baked_*`，不允许「只跑展开跳过烘焙」的半成品入库。
4. 只有参数完全不触发 UV 变化时（比如只改效果区颜色、只改槽名），才可以不重烘。

### 13.8 按面量化（像素平涂必须做）

1. 像素平涂资产烘焙时必须开启 `bFlattenFaces`：每个三角形用**面心**采到的颜色平铺整面，禁止三角面内三点插值。
2. 原因：旧 UV 是「每面一个像素」，三个角点若采到调色板不同像素，逐 texel 插值会在面内拉出渐变，色差越大渐变越明显、越不自然。
3. 实测（WormMonster_SK，2250 面）：开启前烘焙贴图 53 种颜色、颜色自检 2241/2250；开启后只剩 **12 种颜色**（等于该网格的面色数），颜色自检 **2250/2250**。
4. 量化后色块之间是硬边界，配合 gutter 扩张不会再出现过渡带；这是像素风资产的正确观感。

### 13.9 10 只怪物批量烘焙结果（2026-12-15）

目标 `/Game/T08_Baked`，源目录未动；效果区自动取「面数最多的颜色块 + 容差 20」，按面量化开启，双区双槽。

| 怪物 | 贴图 | UV 岛 | 覆盖率 | 颜色自检 | 效果区/基础区面 | 区域色 |
|---|---|---|---|---|---|---|
| Beholder_SK | 1024 | 82 | 58.3% | 2015/2015 | 632 / 1383 | #D636EE |
| BlackKnight_SK | 1024 | 287 | 43.7% | 4793/4793 | 1836 / 2958 | #1A1A1A |
| ChestMonster_SK | 1024 | 175 | 53.7% | 1783/1783 | 393 / 1390 | #DEA95F |
| CrabMonster_SK | 1024 | 174 | 54.7% | 3108/3108 | 833 / 2275 | #470303 |
| FlyingDemon_SK | 2048 | 217 | 53.1% | 6410/6410 | 3141 / 3269 | #2F0C83 |
| LizardWarrior_SK | 2048 | 307 | 50.8% | 6118/6118 | 1817 / 4301 | #104A03 |
| RatAssassin_SK | 1024 | 247 | 49.1% | 5798/5800 | 1332 / 4468 | #401703 |
| Specter_SK | 1024 | 73 | 47.3% | 2582/2582 | 564 / 2018 | #21377F |
| Werewolf_SK | 2048 | 352 | 54.2% | 7103/7103 | 2542 / 4561 | #0D2785 |
| WormMonster_SK | 1024 | 127 | 64.5% | 2250/2250 | 662 / 1588 | #DEA95F |

产物：`<怪物名>_SK_T08Baked`（2 槽）、`Textures/T_Baked_<怪物名>_SK_T08Baked`、`Materials/M_T08_Baked_<怪物名>_SK_T08Baked`。

口径说明：
- WormMonster 效果区由原来的手选蓝紫 8 色改为自动最大色 #DEA95F，效果面 1057 → 662。
- RatAssassin 自检 5798/5800，2 个三角形有色差，可接受。
- 烘焙三角形数约为审计 CSV `TrianglesLOD0` 的 2 倍（网格描述按三角化统计），非异常。

### 13.10 复刻原资产的压缩柔化（B+C，2026-12-15）

现象：烘焙结果比原资产更硬、像素色块感明显。根因是原资产运行时贴图经过 BC 压缩（4×4 块内混色）与 mip 平均，而采样器读的是 `Texture->Source` 的 mip0 未压缩数据，等于把这两层柔化都跳过了。

方案：

1. **B 压缩模拟**：`BakeSupersampleScale=2`，按 2 倍分辨率光栅化后 2×2 盒式降采样，色块边界产生真实中间色；邻域色差 >96 时锁到众数色，避免跨 UV 岛混出脏色。
2. **C 引擎侧柔化**：烘焙贴图改为 `MipGenSettings=TMGS_FromTextureGroup`、`NeverStream=false`、`TC_Default`、`Filter=Bilinear`。
3. **混合采样**：仅旧 UV 覆盖面积 ≤1.5 纹素的面按单色平铺（这类面在源贴图里本来就是一个颜色），其余面逐纹素 + 2×2 超采样，四样本接近则线性平均、相差大取众数。

实测：

| 项目 | 纯按面量化 | B+C 柔化版 |
|---|---|---|
| WormMonster 贴图唯一色数 | 12 | 39 |
| ChestMonster 贴图唯一色数 | — | 81 |
| 颜色自检 | 2241/2250 | 10 只全部 100% |

新增参数：`FaceFlatAreaThreshold`（默认 1.5 纹素）、`bSupersampleBake`（默认开）、`BakeSupersampleScale`（默认 2）、`bGenerateMips`（默认开）。

### 13.11 最终交付状态（2026-12-15）

10 只怪物全部按最终参数（混合采样 + 压缩柔化模拟 + mip）重烘到 `/Game/T08_Baked`，源目录未动，颜色自检 10 只全部 100%。逐只数据见 13.9，柔化前后差异见 13.10。

| 版本目录 | 内容 |
|---|---|
| `/Game/T08_Baked` | 最终版（混合采样 + 柔化 + mip） |
| `/Game/T08_Baked_FlatA`、`/Game/T08_Baked_FlatB` | 纯按面量化版（WormMonster 1024 / 2048），用于对比柔化前后观感 |
| `/Game/T08_Baked_Soft` | 柔化首轮验证（WormMonster、ChestMonster） |

待办：
1. 元素材质（已统一到 `/Game/A_MaterialShader/ELEMENT`）由需求方测试，替换到 `T08_Zone_Effect` / 换皮槽。
2. 需要更柔和时把 `BakeSupersampleScale` 调到 3，或叠加 3×3 模糊。
3. 需要完全等同原资产观感时走 A 路线（采样读 BC 压缩后的平台数据 + 自写 BC 解码）。
4. 缝位仍需人工确认，腹部等视觉主导面不得切缝（见 13.1 / 13.2）。

### 13.12 色块边界定向平滑（2026-12-15 追加）

现象：刺状结构上两种棕黄交界是硬台阶且沿三角面边缘走，观感割裂。根因不是采样精度，而是「单纹素面被纯色平铺」后与相邻面直接硬碰，量化边界正好落在三角形边上。

做法：

1. 新增 `SmoothColorBoundaries`：按 8 邻域色差 > `BakeSmoothEdgeDelta`（默认 8）标记颜色跳变带。
2. 每轮把标记带外扩 1 texel，并对带内纹素做 3×3 加权平均（十字 1.0 / 斜向 0.5），在线性空间混合。
3. 默认 `BakeSmoothRadius=3`，过渡带宽约 6 texel；只影响边界带，大片同色区域不动，也不会跨过足够宽的 gutter。
4. 该平滑在盒式降采样之后执行，不影响 UV、槽位与自检判定。

实测：

| 贴图 | 平滑前唯一色数 | 平滑后 |
|---|---|---|
| WormMonster 1024 | 39 | 232 |
| ChestMonster 1024 | 81 | 229 |
| Werewolf 2048 | — | 218 |

调参：不够顺滑把 `BakeSmoothRadius` 调到 5~6；糊成一片降到 1~2 或提高 `BakeSmoothEdgeDelta`；关闭设为 0。

## 14. 环境、本地路径与复现入口

### 14.1 环境

| 项目 | 值 |
|---|---|
| 引擎 | UE 5.4.4 源码版，`D:/UE54/UnrealEngine-5.4.4-release` |
| 工程 | `D:\nibs`（`Seamless.uproject` 为含 `Seamless` / `NibsMeshTools` 模块的真实工程） |
| 构建目标 | `SeamlessEditor Win64 Development` |
| 插件形态 | 工程内置编辑器模块 `NibsMeshTools`（Type=Editor），不使用独立插件形式 |

### 14.2 代码位置（本地）

| 内容 | 路径 |
|---|---|
| 参数定义 | `D:\nibs\Source\NibsMeshTools\Public\NibsT08Types.h`（`FNibsT08BakeOptions`） |
| 展开 + 烘焙实现 | `D:\nibs\Source\NibsMeshTools\Private\NibsT08Unwrap.cpp`（`ComputeAtlas` / `BakeToPixels` / `BoxDownsample` / `ProcessMesh`） |
| 调色板采样 | `D:\nibs\Source\NibsMeshTools\Private\NibsT08Internal.cpp`（`FPaletteSampler::SampleUV`，最近邻读 mip0 源数据） |
| 菜单入口 | `D:\nibs\Source\NibsMeshTools\Private\NibsT08Menu.cpp`（`BuildColorSlotMenu` / `BuildBakeMenu`） |
| 蓝图库入口 | `D:\nibs\Source\NibsMeshTools\Public\NibsT08Unwrap.h` |

### 14.3 资产路径

- 源资产（只读）：`/Game/RPGMonsterWave2PBR/Mesh/<怪物目录>/<怪物名>_SK`，磁盘 `D:\nibs\Content\RPGMonsterWave2PBR\Mesh`
- 烘焙产物：`/Game/T08_Baked`，磁盘 `D:\nibs\Content\T08_Baked`
- 每只怪物三件套：`<名>_SK_T08Baked`、`Textures/T_Baked_<名>_SK_T08Baked`、`Materials/M_T08_Baked_<名>_SK_T08Baked`
- 元素材质（统一后唯一正式目录）：`/Game/A_MaterialShader/ELEMENT`（20 个 `M_*`）+ `/Game/A_MaterialShader/UV`（`MF_T08_DualAxisProjection` / `MF_T08_Planar1Tap`），磁盘 `D:\nibs\Content\A_MaterialShader`；旧 `/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/T08_Baked/Materials/ELEMENT` 仅为历史副本
- 1518最终 交付目录（2026-12-15 晚起）：`/Game/AIAsset/Char/<怪物名>/{mesh,material,texture}`（9 只怪物，每目录 3 个资产，见第 19 节）
- 对照版本：`T08_Baked_FlatA`、`T08_Baked_FlatB`、`T08_Baked_Soft`

### 14.4 脚本与报告

- 批量烘焙全部怪物：`D:\nibs\Saved\NibsT08\bake_all_monsters.py`
- 柔化首轮验证：`D:\nibs\Saved\NibsT08\bake_soft.py`
- 缝合边对比：`D:\nibs\Saved\NibsT08\bake_seamfix.py`
- 结果与校验：`batch_bake_all.json`、`batch_verify.json`、`soft_bake.json`、`seamfix_bake.json`
- 逐次烘焙报告：`D:\nibs\Saved\NibsT08\BakeReports\T08_Bake_*.json`
- 元素材质清理备份：`D:\nibs\Saved\T08_ElementClean_20261214`（含 `manifest.json` 与 SHA256）

### 14.5 复现命令

```powershell
# 编译
& "D:\UE54\UnrealEngine-5.4.4-release\Engine\Build\BatchFiles\Build.bat" SeamlessEditor Win64 Development -Project="D:\nibs\Seamless.uproject" -WaitMutex -MaxParallelActions=8

# 烘焙（执行前必须关闭编辑器）
& "D:\UE54\UnrealEngine-5.4.4-release\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "D:\nibs\Seamless.uproject" -run=pythonscript -script="D:/nibs/Saved/NibsT08/bake_all_monsters.py" -unattended -nosplash -NullRHI -stdout -NoLogTimes
```

编辑器开着 Live Coding 时 UBT 会拒绝构建；编辑器持有关卡文件锁时关卡写入会失败。

### 14.6 GitHub

- 仓库：https://github.com/AaronSwartz0217/UE_newmat
- 主文档：`docs/T-08-flat-color-array.md`
- 代码快照与本地 `D:\nibs\Source\NibsMeshTools` 一致，按需提供打包或分支
- 与飞书云文档《12141 T-08 像素材质矫正（12-14）》保持同步

## 15. 效果不符的根因（2026-12-15 复查）

结论：当前烘焙结果与原版差距明显，主因不是 UV 或过渡平滑，而是材质通道只烘了 1 个、丢了 3 个。

### 15.1 原材质实际连线（`/Game/RPGMonsterWave2PBR/Materials/DefaultPBR_MAT`）

| 通道 | 来源贴图 | 输出引脚 | 当前烘焙是否保留 |
|---|---|---|---|
| BaseColor | `PBR_Default_BaseColor_TEX` | RGB | 保留 |
| Metallic | `RAM_TEX` | B | 丢失 |
| Roughness | `RAM_TEX` | R | 丢失 |
| Emissive | `Emissive_TEX` × 常量 | RGB | 丢失 |
| Normal / AO / Opacity | 无 | — | 本来没有 |

### 15.2 直接后果

1. Emissive 丢失：火、冰、电、水晶类怪物原本会发光，现在完全不亮，最直观的差异。
2. Roughness / Metallic 丢失：退化为默认值（0.5 / 0），表面从有区分度变成统一哑光塑料感。
3. 因此无论 UV 怎么优化、过渡怎么平滑，都不可能接近原版。

### 15.3 两条可选路径

- **路径 A：多通道烘焙**。同一套新 UV 再烘 `Emissive` 与 `RAM` 两张贴图（RAM：R=粗糙度、B=金属度，sRGB 关闭），烘焙材质用三个采样器分别接 BaseColor / Emissive / RAM.R / RAM.B，并保留原材质 emissive 乘数。外观接近原版，代价是每只怪物 3 张贴图。
- **路径 B：不烘底图，保留原材质与原 UV**。非效果区继续用原像素 UV + `DefaultPBR_MAT`（外观 100% 一致），只有效果区换成平面投影的元素材质（`MF_T08_DualAxisProjection` / `MF_T08_Planar1Tap`）。代价是放弃「连续 UV」目标，但资产最省、观感零损失。
- 两条可混合：非效果区走 B，效果区单独用平面投影元素材质。

待决策：选 A（接近原版、多两张贴图）还是 B/混合（零损失、放弃连续 UV）。决策前不再改动 `/Game/T08_Baked` 的现有产物。

## 16. xxxx → xxxxbaked 重烘：法线保留与顶点色核查（2026-12-15 11:47）

### 16.1 目标与核查结论

目标：`/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx` 的 9 个骨骼网格重烘到 `/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxxbaked`，只关注底色外观与「渐变」（法线 / 顶点色），不追求 Metallic / Roughness / Emissive 多通道。

先取证再动手（`UNibsT08GeoAuditLibrary::AuditMesh` 只读审计）：

| 核查项 | 源资产实测（9 个网格） | 结论 |
|---|---|---|
| 顶点色 | 网格描述顶点实例色全部为 (255,255,255)（如 6045/6045、24054/24054 均白），渲染顶点色缓冲为空 | **源资产没有顶点色，更没有顶点色渐变可烘** |
| 法线 | 网格描述自带平滑法线：唯一法线 1035/6045、4484/24054 等；与面法线平均夹角 11.6°~21.5°，硬边角点仅 0.2%~23.4% | 观感渐变来自**平滑法线受光**，不是顶点色 |
| 原材质 | `DefaultPBR_MAT` / `M_DefaultPBR` 只接 BaseColor + RAM + Emissive，无 VertexColor / Normal 节点 | 顶点色即使有也不会被原材质使用 |

**上一版烘焙变平、像「顶点色/面片感」的根因**：`RestoreImportedTangents` 按位置键把 ImportedModel（`FSoftSkinVertex`）的法线回填进网格描述，但这批网格的网格描述顶点位置与 ImportedModel 对不上（最近距离平均 1.2~23.8 cm），匹配命中只有 20.4%~35.0%，其余角点被覆盖成**错位顶点**的法线。实测烘焙后渲染法线与面法线平均夹角明显恶化：ChestMonster 14.9°→33.9°、SK_FlameKnight 15.6°→19.7°、SK_BlueSlime 20.3°→26.9°、SK_SkeletonMage1 16.5°→23.9°。

### 16.2 修复内容（`D://nibs//Source//NibsMeshTools`）

1. `NibsT08Internal.cpp / RestoreImportedTangents`：**保留网格描述原有法线，不再覆盖**；仅当角点法线为零向量（缺失）时才从原始顶点按最近位置容错回填。日志改为「保留网格描述原法线 N/N（未覆盖）」或「仅回填空法线 f/t」。
2. 法线自检修正：导入法线朝向与面绕序可能相反，用 `|dot(N, FaceNormal)|` 判硬边，并输出与面法线的平均夹角（越小越平滑）。
3. `NibsT08Unwrap.cpp` 顶点色支持：`GatherCorners` 读取顶点实例色；`BakeToPixels` 在写纹素前按重心插值做线性调制（`ApplyVertexColor`）；源顶点色全白时自动跳过（fast path），结果不变。烘焙报告新增 `vertexColorNote` 字段。
4. 新增只读几何审计 `NibsT08GeoAudit.h/.cpp`：`AuditMesh` / `AuditContentPath` / `CompareRenderNormals`，输出网格描述与渲染数据的法线、顶点色统计及逐点角度差。`NibsMeshTools.Build.cs` 增加 `SkeletalMeshDescription` 依赖。

> 说明：「把平滑着色渐变烘进贴图」在 UE 里可行（Geometry Script `Bake Texture` / Mesh Paint `From Vertex`），但那是把受光结果固化成颜色，会随旋转/重打光双重受光；原资产本来没有顶点色，正确做法是**保留网格法线**让运行时重新受光，本方案采用后者。

### 16.3 实测（9 个模型，全部 1024，均 2 槽 `T08_Zone_Effect` + `T08_Zone_Base`）

| 模型 | 三角形 | UV 岛 | 覆盖率 | 颜色自检 | 网格描述法线角差(均/最大) | 渲染法线 5° 内 | 备注 |
|---|---|---|---|---|---|---|---|
| Beholder_SK | 2015 | 82 | 58.3% | 2015/2015 | 0.009° / 0.05° | 99.7% | — |
| ChestMonster_SK | 1783 | 175 | 53.7% | 1783/1783 | 0.009° / 0.04° | 98.9% | — |
| FlyingDemon_SK | 6410 | 217 | 49.7% | 6410/6410 | 0.009° / 0.05° | 99.7% | — |
| SK_BlueSlime | 3320 | 122 | 56.6% | 3320/3320 | 0.000° / 0.00° | 100.0% | — |
| SK_FlameKnight | 8018 | 403 | 44.1% | 7966/7967 | 0.000° / 0.03° | 97.7% | 134 个三角形在新 UV 空间退化，未烘进贴图 |
| SK_LittleDemon | 6822 | 233 | 53.2% | 6808/6808 | 0.000° / 0.04° | 99.7% | 23 个三角形在新 UV 空间退化，未烘进贴图 |
| SK_SkeletonMage1 | 5102 | 144 | 52.1% | 5098/5098 | 0.000° / 0.03° | 100.0% | — |
| SK_StarFish | 4252 | 115 | 57.7% | 4252/4252 | 0.000° / 0.03° | 100.0% | — |
| WormMonster_SK | 2250 | 127 | 64.5% | 2250/2250 | 0.009° / 0.04° | 100.0% | — |

- 网格描述法线：9 个全部 `保留网格描述原法线 N/N（未覆盖）`，唯一法线数与源资产逐个相同；逐角点对比平均差 ≤0.009°（浮点误差级）。
- 渲染法线：烘焙后按 2 个 Section 拆分，顶点数变多（如 Beholder 882→1393）；源渲染数据是降面后的渲染网格（如 Beholder 索引 3021 ≈ 1007 三角，而网格描述 2015 三角），只有约 1/3 源渲染顶点能在 0.1cm 内配到烘焙渲染顶点，但**配对样本中 97.7%~100% 在 5° 内一致**、平均差 ≤0.79°。真正权威的口径是网格描述法线：9 个全部逐角点一致（≤0.05°）。
- 顶点色：9 个模型报告均为「源顶点色全白，无顶点色渐变可烘」，贴图颜色与原逻辑一致（颜色自检仍 100%）。
- 产物时间戳：`xxxxbaked` 下 9 个网格 + 9 张贴图 + 9 个材质全部为本次重烘（2026-12-15 11:47:42~11:47:51）。

### 16.4 复现与脚本

- 烘焙脚本：`D://nibs//Saved//NibsT08//bake_xxxx.py`（源 `/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx` → 目标 `.../xxxxbaked`）
- 结果：`bake_xxxx.json`；逐次报告：`BakeReports/T08_Bake_<名>_<时间>.json`
- 几何审计：`audit_xxxx_geo.py` → `audit_xxxx_geo.json`；法线对比：`compare_normals.py` → `compare_normals_xxxx.json`
- 复现命令（执行前关闭编辑器，否则 Live Coding 占模块 DLL）：
  - 编译：`Build.bat SeamlessEditor Win64 Development -Project="D://nibs//Seamless.uproject" -WaitMutex -MaxParallelActions=8`
  - 烘焙：`UnrealEditor-Cmd.exe "D://nibs//Seamless.uproject" -run=pythonscript -script="D:/nibs/Saved/NibsT08/bake_xxxx.py" -unattended -nosplash -NullRHI -stdout -NoLogTimes`
  - 审计：把 script 换成 `D:/nibs/Saved/NibsT08/audit_xxxx_geo.py` / `compare_normals.py`

## 17. yyyy：xxxx 的分材质（按色拆槽）版本（2026-12-15 11:59）

目标：把 `/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx` 的 9 个骨骼网格做成「每个颜色一种材质」的分材质版本，输出 `/Game/NibsFFFFFFFFFFFFFFFFFFF/yyyy`。不重烘贴图、不重展 UV、不追求法线渐变，直接沿用插件已有的 T-08.2 / T-08.4 / T-08.5 流程（按原 BaseColor 贴图取色，每色一个纯色材质槽）。

### 17.1 步骤

1. **复制**：`EditorAssetLibrary.duplicate_asset` 把 `xxxx` 的 9 个 SkeletalMesh 原名复制到 `yyyy`（已存在则跳过）。
2. **T-08.2 颜色表**：`NibsT08ColorTableLibrary.build_color_tables(9 个 yyyy 路径)`，得 9 张表、120 色。表按 yyyy 路径落 `Saved/NibsT08/ColorTables`（与 xxxx 同名的 4 张自动写 `<名>_color_table_<CRC>.json`，不覆盖原表）。
3. **T-08.4 纯色材质**：允许根 `[/Game/RPGMonsterWave2PBR, /Game/NibsFFFFFFFFFFFFFFFFFFF]`，输出目录沿用 `/Game/RPGMonsterWave2PBR/NibsT08/Generated`（复用父材质 `M_NibsFlat_Opaque`）。94 个唯一色 MI：新建 51、复用 43。
4. **T-08.5 应用槽位**：`NibsT08ApplyLibrary.apply_slot_rebuild(9 个路径, Options{SandboxRoot=yyyy, AllowedRoots=两根, GeneratedRoot=Generated, bSaveAssets=true})`。传入路径要带对象名（`/Game/.../yyyy/Beholder_SK.Beholder_SK`），否则 ResolveColorTable 匹配不到表。

### 17.2 结果（yyyy，9 个网格，全部保存成功）

| 模型 | 三角形 | 槽位 前→后 | 渲染 Section | 槽名示例 | 材质 |
|---|---|---|---|---|---|
| Beholder_SK | 2015 | 1 → 7 | 7 | T08_C01_D636EE_Opaque | MI_Flat_D636EE |
| ChestMonster_SK | 1783 | 1 → 21 | 21 | T08_C01_DEA95F_Opaque | MI_Flat_DEA95F |
| FlyingDemon_SK | 6410 | 1 → 13 | 13 | T08_C01_2F0C83_Opaque | MI_Flat_2F0C83 |
| SK_BlueSlime | 3320 | 1 → 5 | 5 | T08_C01_0883EF_Opaque | MI_Flat_0883EF |
| SK_FlameKnight | 8018 | 1 → 13 | 13 | T08_C01_096801_Opaque | MI_Flat_096801 |
| SK_LittleDemon | 6822 | 1 → 11 | 11 | T08_C01_C20808_Opaque | MI_Flat_C20808 |
| SK_SkeletonMage1 | 5102 | 1 → 28 | 28 | T08_C01_0A2AA3_Opaque | MI_Flat_0A2AA3 |
| SK_StarFish | 4252 | 1 → 10 | 10 | T08_C01_F226F8_Opaque | MI_Flat_F226F8 |
| WormMonster_SK | 2250 | 1 → 12 | 12 | T08_C01_DEA95F_Opaque | MI_Flat_DEA95F |

- 合计 120 个材质槽、94 个唯一纯色 MI（全部为 `MaterialInstanceConstant`，父材质 `M_NibsFlat_Opaque`）。
- 每个槽名 `T08_C<序号>_<HEX>_Opaque`，对应材质 `MI_Flat_<HEX>`；软件加载 9 个资产核对槽数 = 渲染 Section 数，`BaseColor` 参数与槽名 HEX 换算值逐个一致（0 处不符）。
- 面数：各槽面数之和 = 该网格三角形数（无面丢失）。
- 法线/几何沿用原网格描述：与 xxxx 的网格描述法线平均差 0~0.009°、最大 0.05°（5° 内 100%）；渲染法线 99.7%~100% 在 5° 内（重建后 Section 拆分导致顶点数变多，如 Beholder 882→1084）。T-08.5 的切线匹配率 9/9 = 1.0。
- 源目录 `xxxx` 全部文件 mtime 未变（11:19）；`yyyy` 9 个文件保存时间 2026-12-15 11:59:17~11:59:19。

### 17.3 脚本与数据

- 准备（复制 + 颜色表 + Mi）：`Saved/NibsT08/yyyy_prepare.py` → `yyyy_prepare.json`
- 应用（T-08.5）：`Saved/NibsT08/yyyy_apply.py` → `yyyy_apply.json`
- 校验：`Saved/NibsT08/verify_yyyy.py` → `yyyy_verify.json`
- 汇总：`Saved/NibsT08/yyyy_summary.json`、`ApplyReports/T08_Apply_yyyy_Summary_20261215.json`
- 备份：运行前把 ColorTables / SlotLayouts / MaterialPlans 备份到 `Saved/NibsT08/_bak_yyyy/`

### 17.4 注意点

- `apply_slot_rebuild`（ApplySlotRebuild）**会强制 bApply=true**，只探测请用 `probe_slot_rebuild`；本次首调用即完成 9/9 应用。
- 同一资产**不要重复调用 apply_slot_rebuild**：槽位变成纯色 MI 后再跑，`SlotInfo` 找不到原调色板贴图（Wave4 的 `T_BasecolorDefault` 不在允许根内），会以「没有可读的调色板贴图」跳过；本次误跑第二次只对 4 个可重入（幂等），最终状态已校验无误。
- 允许写入根本次用 Options 传入，未改 `allowed_roots.txt`。

## 18. 覆盖率加权采样（1359）与 T-08 便捷面板（2026-12-15 14:10）

### 18.1 采样层改动（NibsT08Types.h / NibsT08Internal.* / NibsT08Unwrap.cpp）

原贴图是 512×512 的 16×16 调色板（每格 32px 纯平色，格间零过渡像素），原版「过渡自然」来自 GPU 双线性 + mip 链。我们原管线在采样阶段用最近邻 + 两道取众数门 + 小面质心平铺，边界软边靠后处理模糊涂抹，位置与形状都对不上原图。新增可选开关（默认关闭，不影响旧结果）：

- `bBakeCoverageSampling`（默认 false）：每个烘焙纹素取 N×N 子样本（`BakeCoverageSubsamples`，默认 4 → 16 次），子样本回旧 UV 用 `FPaletteSampler::SampleUVBilinear`（线性空间双线性）取原贴图，全程线性空间平均；**不做 CombineSubsamples / BoxDownsample 的取众数门控，也不走 flatten_faces 质心平铺**；BakeSupersampleScale 自动按 1 处理。
- 边界平滑仍在后处理按 `BakeSmoothRadius` / `BakeSmoothEdgeDelta` 执行（可设 0 关闭）。

### 18.2 产物：/Game/NibsFFFFFFFFFFFFFFFFFFF/1359（ChestMonster 三版）

| 网格 | 覆盖采样 | 后处理 delta/r | 岛 | 覆盖率 | 颜色自检 | 槽位 |
|---|---|---|---|---|---|---|
| ChestMonster_SK_s0 | 4×4 双线性 | 3 / 0（不平滑） | 175 | 53.7% | 1464/1783 | 双槽 |
| ChestMonster_SK_s1 | 4×4 双线性 | 3 / 1 | 175 | 53.7% | 1464/1783 | 双槽 |
| ChestMonster_SK_s2 | 4×4 双线性 | 3 / 2 | 175 | 53.7% | 1464/1783 | 双槽 |

说明：颜色自检从旧版 1783/1783 降到 1464/1783（82%），原因是自检拿「质心所在纹素」和「旧 UV 质心最近邻色」比，阈值 24；覆盖率采样会在色界纹素产生真实中间色，这些三角形（约 18%）必然判为不同。这属于自检口径与新采样语义的差异，不是烘焙失败。产物：`1359/ChestMonster_SK_s0|s1|s2.uasset`、`1359/Textures/T_Baked_ChestMonster_SK_s*`、`1359/Materials/M_T08_Baked_ChestMonster_SK_s*`；脚本 `Saved/NibsT08/bake_1359.py`，结果 `bake_1359.json`。

### 18.3 便捷面板（SNibsT08Panel）

- 代码：`Public/NibsT08Panel.h`、`Private/NibsT08Panel.cpp`；`NibsT08Menu.cpp` 注册 NomadTab（ID `NibsT08Panel`）并在 `Tools > NIBS` 增加「打开 T-08 便捷面板」。
- 面板分区（全部可点击，① ~ ⑥）：
  1. ① 展开 + 烘焙：允许写入根文本框、烘焙选中网格 / 当前目录按钮；
  2. ② 换皮槽（换皮槽位 0/1、容差 0~64、「读取选中网格色板」→ 彩色色块按钮（`#HEX · 面数`，已选显示 `[已选]`）、「预览划槽」、「清空换皮色」）；
  3. ③ 颜色边界：6 个预设按钮——现版 d8/r3、均衡 d3/r3、柔化 d3/r5、覆盖采样 s1(d3/r1)、覆盖采样 s2(d3/r2)、最终（换皮）（4×4 + d3/r2 + 槽 1 换皮 + 容差 8）；覆盖率加权采样开关、子采样 N、平滑半径、边界阈值；默认容差已改为 8；
  4. ④ 采样 / UV / 打包参数：贴图边长、UV 间距、超采样倍率、2×2 超采样、小面平铺及其阈值、双区槽（`T08_Body` + `T08_Skin`）、效果区容差、图表迭代/代价；
  5. ⑤ 分材质阶段：审计、生成颜色表、生成纯色材质、探测槽位重建、应用槽位重建（针对当前目录）；
  6. ⑥ 报告目录：打开烘焙报告 / 审计输出；底部状态栏显示每次执行结果。
- 展开方式：编辑器菜单 `Tools > NIBS > 打开 T-08 便捷面板`（可停靠）。

## 19. 1518最终 双槽换皮、目录规范化与 custom 材质统一（2026-12-15 晚）

### 19.1 目标与最终参数

- 以 `/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx` 的 9 只怪物为源，按位置独立复制烘焙到新的 `1518最终`（不引用旧版本子目录）。
- 固定双槽：`T08_Body`（本体）+ `T08_Skin`（换皮）；换皮槽位置可指定（`SpecialSlotIndex=0/1`，默认 1）；换皮色从所选骨骼网格自带材质引用的贴图色板中点击选取（`EffectZoneColors`），容差 `ColorTolerance=8`。
- 最终参数：贴图 1024、padding 6、覆盖率采样 4×4 双线性（`bBakeCoverageSampling=true`、`BakeCoverageSubsamples=4`）、边界平滑 `BakeSmoothEdgeDelta=3` / `BakeSmoothRadius=2`、双区槽开、容差 8。
- 新增只读接口：`UNibsT08UnwrapLibrary::PreviewSpecialZone`（按当前换皮色 / 容差统计换皮/本体面数与逐色命中）、`CollectPaletteSwatches`（读取网格自带材质贴图色板及各自面数），与烘焙共用同一套划槽判定。
- 烘焙自检：重建后按材质槽汇总渲染 Section 三角数，与划槽三角数比对并写入 warnings（9 只均无槽位告警）。槽位映射依赖 `ImportedMaterialSlotName`，顺序为 `[T08_Body, T08_Skin]`（或交换）。

### 19.2 烘焙结果（9 只，全部 2 槽）

| 怪物 | 换皮面 / 本体面 | UV 岛 | 覆盖率 | 颜色自检 | 退化三角 | 槽位 |
|---|---|---|---|---|---|---|
| Beholder_SK | 1115 / 900 | 82 | 58.3% | 1714/2015 | — | T08_Body, T08_Skin |
| ChestMonster_SK | 681 / 1102 | 175 | 53.7% | 1464/1783 | — | T08_Body, T08_Skin |
| FlyingDemon_SK | 3904 / 2506 | 217 | 49.7% | 5666/6406 | 8 | T08_Body, T08_Skin |
| SK_BlueSlime | 2424 / 896 | 122 | 56.6% | 2721/3320 | — | T08_Body, T08_Skin |
| SK_FlameKnight | 3054 / 4964 | 403 | 44.1% | 7479/7722 | 429 | T08_Body, T08_Skin |
| SK_LittleDemon | 2908 / 3914 | 233 | 53.2% | 5266/6748 | 207 | T08_Body, T08_Skin |
| SK_SkeletonMage1 | 3034 / 2068 | 144 | 52.1% | 4711/5083 | 18 | T08_Body, T08_Skin |
| SK_StarFish | 860 / 3392 | 115 | 57.7% | 3893/4240 | — | T08_Body, T08_Skin |
| WormMonster_SK | 601 / 1649 | 127 | 64.5% | 1956/2250 | — | T08_Body, T08_Skin |

说明：覆盖率采样下颜色自检按「质心所在纹素 vs 旧 UV 最近邻色」口径会出现中间色差异（不是 100%），属采样语义差异；退化三角未烘进贴图，只告警不拦截。

已知待确认：`SK_LittleDemon` 原场景同时覆盖 `M_Huo_01` 与 `M_Jinshu_01`，两槽方案只保留 `M_Huo_01`，290 面金属色会显示为火材质；如需保留金属表现需加第三槽或把金属色面排除出换皮槽。

### 19.3 目录规范化（按怪物名）

规范对齐 `Char/machinery`、`Char/Maxituan`：`/Game/AIAsset/Char/<怪物名>/{mesh, material, texture}`，每个怪物目录恰好 3 个资产：

| 怪物目录 | mesh | material | texture |
|---|---|---|---|
| Beholder | Beholder_SK | M_T08_Baked_Beholder_SK | T_Baked_Beholder_SK |
| ChestMonster | ChestMonster_SK | M_T08_Baked_ChestMonster_SK | T_Baked_ChestMonster_SK |
| FlyingDemon | FlyingDemon_SK | M_T08_Baked_FlyingDemon_SK | T_Baked_FlyingDemon_SK |
| BlueSlime | SK_BlueSlime | M_T08_Baked_SK_BlueSlime | T_Baked_SK_BlueSlime |
| FlameKnight | SK_FlameKnight | M_T08_Baked_SK_FlameKnight | T_Baked_SK_FlameKnight |
| LittleDemon | SK_LittleDemon | M_T08_Baked_SK_LittleDemon | T_Baked_SK_LittleDemon |
| SkeletonMage1 | SK_SkeletonMage1 | M_T08_Baked_SK_SkeletonMage1 | T_Baked_SK_SkeletonMage1 |
| StarFish | SK_StarFish | M_T08_Baked_SK_StarFish | T_Baked_SK_StarFish |
| WormMonster | WormMonster_SK | M_T08_Baked_WormMonster_SK | T_Baked_WormMonster_SK |

- 场景 `/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/Untitled` 中 18 个 actor 已指向新路径（9 个 `SkeletalMeshActor_26~34` 带元素材质覆盖，9 个 `64/85~92` 无覆盖），9 个元素覆盖均为 `/Game/A_MaterialShader/ELEMENT/<M_*>`, 槽位 `[None, M_*]`。
- 校验：9×3 资产可加载；每个材质仅依赖本怪物 `texture/T_Baked_*`；网格双槽 `T08_Body / T08_Skin` 指向本怪物材质；地图 0 空引用；旧 `Char/1`、`Char/1518最终` 目录与重定向器已清除。
- SVN：`Content/AIAsset/Char/<9 个怪物目录>` 共 63 条 `A`（9 目录 + 27 子目录 + 27 uasset），提交 r666「怪物更新」；场景 `Untitled.umap` 所在 `Content/LDS--Nibs...` 目录未纳管，需单独 `svn add` 才能纳入版本管理。

### 19.4 custom（元素）材质统一

- 统一目标：`/Game/A_MaterialShader/ELEMENT`（20 个 `M_*` 元素材质）+ `/Game/A_MaterialShader/UV`（`MF_T08_DualAxisProjection`、`MF_T08_Planar1Tap`）作为唯一正式一套。
- 处理：`relink_amat.py` 把材质图内 21 处对旧 `/Game/LDS--.../T08_Baked/Materials/ELEMENT`、`UV` 的依赖改到 `/Game/A_MaterialShader/*`；场景 9 处 override 材质切到新 ELEMENT。
- 复检（`verify_unify.py` → `verify_unify.json`，新进程）：`A_MaterialShader` 22/22 可加载，对旧 `/Game/LDS--`、`/Game/Nibs` 路径依赖 0 处；场景 9/9 override 指向新 ELEMENT、0 坏引用；成品 9 网格无 `/T08_Baked/`、`/NibsT08` 旧依赖。
- 遗留：旧 ELEMENT 副本仅被测试图 `/Game/LDS--.../T08_Baked/test` 引用——10 个 actor 的 override 用了旧 `M_Electric_01`（`SkeletalMeshActor_2/10~17/19`），改到新 `M_Electric_01` 或清空后即可删除旧目录。

### 19.5 面板变动（SNibsT08Panel）

- 新增 ② 换皮槽区块：换皮槽位（0/1）、容差（0~64）、读取选中网格色板、色块按钮（`#HEX · 面数`，已选显示 `[已选]`）、预览划槽、清空换皮色；原 ②~⑤ 顺延为 ③~⑥。
- 新增预设「最终（换皮）」：覆盖率采样 4×4 + delta 3 / radius 2 + 槽 1 换皮 + 容差 8；面板默认参数也改为上述最终参数（默认容差 12 → 8）。
- 双区槽参数改为 `T08_Body` + `T08_Skin`（材质都指向烘焙材质）；换皮槽位置见 ②。
- 色块按钮使用 `SBorder + WhiteBrush` 着色，避免 `SButton` 的 `ButtonColor` 不稳定问题。

### 19.6 复现脚本（本仓库 `Scripts/`）

- `preview_1518.py`（容差 4/8/12 预览）、`bake_1518.py`（9 只双槽烘焙）、`verify_1518.py`、`recheck_1518.py`、`verify_slot_mapping_1518.py`
- `update_umap_1518.py`（场景 9 个 actor 换网格与覆盖）、`inspect_amat.py`、`relink_amat.py`、`verify_unify.py`
- `split_char_by_monster.py`、`final_verify_split.py`（按怪物名拆分与最终校验）
- 注意：`bake_1518.py` 的 `DST_DIR` / 配置路径仍指向历史目录 `/Game/NibsFFFFFFFFFFFFFFFFFFF/1518最终` 与 `Saved/NibsT08/umap_element_skin_config.json`，若要按新目录规范重烘需改到 `Char/<怪物名>/{mesh,material,texture}`。

## 附录 A：关键 API 索引

| 用途 | 位置 |
|---|---|
| 骨骼网格网格描述读写 | `Engine/Source/Runtime/Engine/Classes/Engine/SkeletalMesh.h`（`GetMeshDescription` / `CloneMeshDescription` / `CommitMeshDescription`） |
| 静态网格网格描述读写 | `Engine/Source/Runtime/Engine/Classes/Engine/StaticMesh.h` |
| PolygonGroup 材质槽名 | `Engine/Source/Runtime/MeshConversion/Public/MeshDescriptionBuilder.h`（`AppendPolygonGroup(MaterialSlotName)`） |
| Section 材质索引 | `Engine/Source/Runtime/Engine/Public/Rendering/SkeletalMeshLODModel.h`（`FSkelMeshSection::MaterialIndex`） |
| UV 展开（xatlas） | `Engine/Plugins/Runtime/GeometryProcessing/Source/GeometryAlgorithms/Public/XAtlasWrapper.h`（`ComputeUVs`） |
| 现有工具框架 | `D:/nibs/Content/Python/init_unreal.py`、`D:/nibs/Content/Python/NibsTools/` |
| 骨骼网格法线/顶点色审计 | `D:/nibs/Source/NibsMeshTools/Public/NibsT08GeoAudit.h`（`AuditMesh` / `AuditContentPath` / `CompareRenderNormals`） |
