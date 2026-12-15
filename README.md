# UE_newmat

NIBS 工具集 T-08「场景像素材质矫正」的方案与实现仓库。

目标是解决外部交付资产（怪物 SkeletalMesh + 动画）的"像素点 UV + 共享调色板贴图"问题：把 UV0 重排为正常展开布局，并用"纯色数组 + 父级材质"的方式重建材质结构，同时保证资产路径、引用、骨骼与动画不变。

## 文档

- [T-08 纯色材质数组方案](docs/T-08-flat-color-array.md) —— 方案、模块拆解、使用方式（第 11 节）、工作原理（第 12 节）、UV 拆分守则（第 13 节）、环境与本地路径（第 14 节）、性能阈值、风险与验收标准

飞书云文档「工具 T-08: 场景像素材质矫正」与本仓库文档保持同步。

## 方案要点

- **父材质 1 个（按语义最多 3 个变体）+ N 个纯色 MI**，颜色走 MI 参数，不建 N 个父材质，避免 Shader 变体爆炸；
- 按 **（颜色 + 原材质槽语义）** 重组 PolygonGroup，每个颜色一个材质槽；
- UV0 按 per-corner 重展开，**不增删顶点、不改拓扑**，SkinWeight / Morph / 动画零影响；
- 资产原地提交保存，路径与外部引用不变；
- 全流程只读审计 → 预演 → 分批写入 → 批次回退。

## 目录约定（后续实现）

```
docs/                     方案与验收文档
Source/NibsMeshTools/     内置编辑器模块（Type=Editor）
```

工具编号沿用 NIBS 工具集 T-XX 体系，日志与备份统一放在工程 `Saved/NibsT08/` 下。

## 实现进度

### T-08.1 像素 UV 与颜色审计（已完成，只读）

- 模块：`Source/NibsMeshTools`（Editor 模块，接入 `SeamlessEditor.Target.cs` 与 `Seamless.uproject`，`PostEngineInit` 加载）；
- 入口：`Tools > NIBS > NIBS T-08 审计：选中资产 / 当前目录`，以及蓝图库 `UNibsT08AuditLibrary`（Python 可直接调用）；
- 判定口径：逐三角形 UV0 包围盒 → texel 尺寸，包围盒 ≤ 阈值（默认 1.5 texel）记为像素点 UV；占比 ≥ 阈值（默认 0.6）判定整模型为像素 UV；
- 取色：从材质引用的贴图中按「名字 + sRGB + 颜色数」打分选调色板，逐面按 UV 中心最近邻取色，sRGB 8bit 空间按通道差值量化去重（默认 6）；
- UV 来源：优先网格描述的三角形 UV 属性；骨骼网格网格描述缺少三角形 UV 时自动回退到渲染数据顶点缓冲的 UV0；
- 输出：`Saved/NibsT08/T08_Audit_<时间戳>.csv`（逐资产）+ `..._colors.csv`（颜色桶：Hex / 线性色 / 面数 / 占比）；
- 实测：工程内 693 个 SkeletalMesh 一次扫描完成，判定像素 UV 64 个，颜色槽 5~27 个（RPGMonsterWave4PBR、MonsterForSurvivalGame 等调色板怪物）；
- 只读：不写任何资产，不需要备份与回退。

CSV 字段：`AssetPath, AssetType, LODCount, UVChannels, Slots, SlotNames, NonOpaqueSlots, TwoSidedSlots, MorphTargets, TrianglesLOD0, PixelFaceRatioLOD0, ColorCountLOD0, PaletteUsed, PaletteCandidates, Verdict, LODSummary, Notes`。

`Verdict` 取值：`PixelUV` / `Mixed` / `Normal` / `NoUV`。

### T-08.2 颜色表落盘与人工校正（已完成，只读）

- 模块文件：`Public/NibsT08ColorTable.h` + `Private/NibsT08ColorTable.cpp`（蓝图库 `UNibsT08ColorTableLibrary`），类型扩展在 `NibsT08Types.h`；
- 入口：`Tools > NIBS > NIBS T-08.2 颜色表：选中资产 / 当前目录 / 应用颜色表校正 / 打开颜色表目录`；
- 落盘：`Saved/NibsT08/ColorTables/<资产名>_color_table.json`，同名 `.csv` 便于表格查看；同名不同路径的资产自动追加 8 位 CRC 后缀，避免互相覆盖；
- 复用 T-08.1 审计（同一次扫描、同一量化口径）生成资产级颜色表：`assetPath / paletteTexture / colorQuantizeTolerance / lodIndex / totalFaces / pixelFaceRatio / verdict / colors[] / overrides[]`；
- 颜色桶字段：`hex`（唯一权威值）、`linearColor`（每次应用校正按 hex 重算）、`faceCount`、`faceRatio`、`slotName`、`bExcluded`；
- 人工校正：手改 JSON 的 `overrides[]`，`action` 支持
  - `merge`：From 的面数并入 To，From 消失；
  - `replace`：From 改色成 To，撞上已有 To 时自动合并；
  - `exclude`：保留数据但不计入颜色数与占比；
- 应用校正后重算：有效颜色数 `colorCount`、有效面数 `activeFaceCount`、逐色占比（排除色不计入分母）、稳定槽名 `T08_C01_FFAA00`（用户手改的槽名保留，自动名重排）；
- 再次生成同一资产的颜色表时会保留已有 JSON 的 `overrides`、手改槽名与排除标记，方便调完量化容差后重跑；
- 冒烟（Mushroom_SK，7 色）：生成 → 手改「次小色排除 + 最小色并入最大色」→ 应用校正，颜色 7 → 5（排除 1），占比合计 1.0，槽名无重复，JSON 回写保留校正规则，资产文件未被改动。

JSON 字段名是 lowerCamelCase（`assetPath`、`colors`、`overrides`、`bExcluded` 等），可直接用文本编辑器手改。

### T-08.3 材质槽重组（预演已完成，只读）

- 模块文件：`Public/NibsT08SlotLayout.h` + `Private/NibsT08SlotLayout.cpp`（蓝图库 `UNibsT08SlotLayoutLibrary`）；同时把审计与颜色表共用的采样 / UV 来源 / 材质槽信息抽到 `Private/NibsT08Internal.h/.cpp`；
- 入口：`Tools > NIBS > NIBS T-08.3 槽位布局预演：选中资产 / 当前目录 / 打开槽位布局目录`；
- 分组键 = **（量化后颜色，原材质槽语义）**：透明 / 遮罩 / 双面语义跟着原槽走，同色同语义的多个原槽合并，避免透明面被改成不透明；
- 语义标签：`Opaque / Masked / Translucent / Additive / Modulate / AlphaComposite`，双面追加 `_TwoSided`，取不到材质时为 `Unknown`；
- 槽名：`<颜色表槽名>_<语义>`，例如 `T08_C03_020202_Opaque`，与颜色表的人工改名联动；
- 逐 LOD 归色：UV 优先取网格描述三角形 UV，取不到回退渲染数据顶点缓冲；每面按 UV 中心重采样调色板，匹配到颜色表最近色（超出量化容差会记录提示）；骨骼网格的原槽按 `FSkelMeshRenderSection.MaterialIndex` 归属，静态网格按 PolygonGroup 的 `MaterialSlotName` 归属；
- 输出：每 LOD 的新槽位（序号、槽名、颜色、语义、面数、占比、来源槽与各自面数）、重组前后 Section 数、未归类面数、排除色面数；落盘 `Saved/NibsT08/SlotLayouts/<资产名>_slot_layout.json` + `.csv`；
- 阈值告警：最大重组段数 > 8 记「超过推荐」，> 16 记「超过可行」，提示先合并颜色；
- 颜色表即输入：已落盘的 T-08.2 颜色表（含人工校正）优先使用，缺失时按默认参数自动生成一次；
- 预演只读：不写资产、不建材质；T-08.4 才生成父材质与纯色 MI；
- 冒烟（Mushroom_SK，单槽 `lambert1`）：7 色 → 7 槽，Section 1 → 7，占比合计 1.0；颜色表排除 1 色 + 合并 1 色后 → 5 槽 + 1 个排除分组（46 面保留原槽），Section 1 → 5，语义保持为真，资产文件未被改动。

### T-08.4 父材质与纯色 MI（已实现，预演默认只读）

- 模块文件：`Public/NibsT08Material.h` + `Private/NibsT08Material.cpp`（蓝图库 `UNibsT08MaterialLibrary`）；
- 入口：`Tools > NIBS > NIBS T-08.4 材质方案预演：当前目录 / 选中资产`、`生成纯色材质：当前目录`、`打开材质方案目录`，以及 `NIBS T-08 复制测试副本：当前目录`；
- 安全边界（用户要求）：`FNibsT08MaterialOptions.AllowedRoots` 默认为 `/Game/RPGMonsterWave2PBR`，目录或输出根不在允许范围内直接拒绝、不扫不写；生成只新增材质资产，不改动现有网格/材质/特效；
- 允许写入根可自行维护：`Saved/NibsT08/allowed_roots.txt`（一行一个、支持逗号分隔、`#` 注释），菜单「NIBS T-08 编辑允许写入根」会创建并打开该文件，保存后下次操作生效；
- 测试副本：`CreateSandboxCopy` 把当前目录资产复制到 `/Game/NibsT08Sandbox/<目录名>`，实验只在副本上做，源目录不动；
- 方案：父材质按（混合模式 + 双面）分变体（上限默认 3，超过拒绝创建），每个唯一颜色一个 MI，批次内全局去重；
- 父材质参数：`BaseColor`（Vector Parameter），非 Opaque 追加 `Opacity` 并连到 Opacity / OpacityMask，Masked 的 Clip 值 0.33；
- 命名：父材质 `M_NibsFlat_<变体>`，MI `MI_Flat_<HEX>`（非 Opaque 追加 `_<变体>`），默认输出 `<允许根>/NibsT08/Generated`；
- 方案落盘：`Saved/NibsT08/MaterialPlans/<计划名>_material_plan.json` + `.csv`（颜色、变体、资产数、面数、来源资产）；
- 预演只读：`bCreateAssets` 默认 false，预演不写任何资产；菜单里的「生成纯色材质」会先弹确认框；
- 冒烟：允许根之外的 `/Game/MonsterForSurvivalGame` 被直接拒绝（返回空）；`/Game/RPGMonsterWave2PBR` 预演得到 11 个网格 / 1 个 Opaque 变体 / 86 个唯一色，未创建资产；在 `NibsT08/SmokeTest` 下真实创建 1 个父材质 + 12 个 MI（BaseColor 与颜色表一致）后已清理，源网格未被改动。

### T-08.5 材质槽重建（已实现并在测试副本上跑通）

- 模块文件：`Public/NibsT08Apply.h` + `Private/NibsT08Apply.cpp`（蓝图库 `UNibsT08ApplyLibrary`）；
- 入口：`Tools > NIBS > NIBS T-08.5 槽位重建探测：当前目录`、`应用纯色槽位：当前目录`、`打开报告目录`；
- 做法：逐面用旧 UV0（纹素中心）从调色板取色 → 归到颜色表最近色 → 按 **（颜色，原槽语义）** 重建网格描述的 PolygonGroup 与材质槽 → 每槽挂 T-08.4 生成的 `MI_Flat_<HEX>` → `CommitMeshDescription` + 重建 LOD/渲染数据 + 保存；
- 安全边界：只允许改 `SandboxRoot`（默认 `/Game/NibsT08Sandbox`）下的网格，且必须在允许写入根内；探测默认只读，应用前弹确认；
- 报告：`Saved/NibsT08/ApplyReports/T08_Apply_<目录>_<时间>[_dryrun].json/.csv`，逐 LOD 列出槽名、颜色、语义、面数、Section 前后数量、材质路径、是否已提交；
- 关键实测结论（决定了实现路径）：
  - 这些怪物的 **LOD0 是网格描述按 `PercentTriangles=0.5` 简化生成的**（网格描述 4794 面 → 渲染 2396 面），所以改造必须落在网格描述上，提交后引擎按同一套简化设置重建；
  - 只改 `FSkeletalMeshLODModel` 不持久：编辑器 `Build()` 会从网格描述重建（或命中 DDC 覆盖 Sections），改完重开就回退；
  - 骨骼网格的网格描述没有静态网格那套三角形 UV 索引，UV 要按 **vertex instance** 属性读（`GetVertexInstanceUVs()`），这是 T-08.1~08.3 之前回退渲染数据的原因，已修正 `FMeshDescriptionUVSource`；
  - PolygonGroup 的 ID 必须与材质槽下标一一对应（提交时 `Face.MatIndex` 用的是 GroupID 的值），实现里复用原组 ID、按需补建、从尾部删除，保证 `0..N-1` 连续；
  - LOD0 简化会吃掉面数过少的小色块，Section 数可能比色数少 1（实测 LizardWarrior_SK 14 色 → 13 个 Section），只提示不拦；
- 实测（`/Game/NibsT08Sandbox/RPGMonsterWave2PBR`，11 个怪物副本）：11/11 全部 1 槽 → 7~20 槽（合计 152 槽），材质全部指向 `MI_Flat_<HEX>`，新进程重新加载后 Section 与槽保持不变；源目录 11 个网格 mtime 全部未变。

### 后续

- T-08.5b UV0 重展开（per-corner，不增删顶点；网格描述已确认带 UV0）
- T-08.6 提交与批次回退（备份 + 单行 JSONL）
- T-08.7 面板与报告（内置回退入口）



