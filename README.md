# UE_newmat

NIBS 工具集 T-08「场景像素材质矫正」的方案与实现仓库。

目标是解决外部交付资产（怪物 SkeletalMesh + 动画）的"像素点 UV + 共享调色板贴图"问题：把 UV0 重排为正常展开布局，并用"纯色数组 + 父级材质"的方式重建材质结构，同时保证资产路径、引用、骨骼与动画不变。

## 文档

- [T-08 纯色材质数组方案](docs/T-08-flat-color-array.md) —— 方案、模块拆解、性能阈值、风险与验收标准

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

### 后续

- T-08.3 材质槽重组（按颜色 + 原槽语义，预演优先）
- T-08.4 父材质与纯色 MI（父材质 ≤ 3 变体，MI 全局按颜色去重）
- T-08.5 UV0 重展开（per-corner，不增删顶点）
- T-08.6 提交与批次回退（备份 + 单行 JSONL）
- T-08.7 面板与报告（内置回退入口）

