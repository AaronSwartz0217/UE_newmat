#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture2D.h"
#include "NibsT08Types.generated.h"

/**
 * T-08.1 审计产物：一个量化后的颜色桶。
 * 颜色以 sRGB 8bit 口径聚合（与调色板源图取值一致），Hex 形如 #RRGGBB。
 */
USTRUCT(BlueprintType)
struct FNibsT08ColorBin
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Hex;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FLinearColor LinearColor = FLinearColor::Black;

	/** 归入该颜色的面数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 FaceCount = 0;

	/** 占该 LOD 总面数的比例 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	float FaceRatio = 0.0f;

	/** 稳定材质槽名（T-08.3 建材质时使用），形如 T08_C01_FFAA00 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString SlotName;

	/** 人工校正里被排除的颜色：保留数据但不计入颜色数与占比 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bExcluded = false;
};

/** 单个 LOD 的审计结果 */
USTRUCT(BlueprintType)
struct FNibsT08LODStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 LODIndex = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TriangleCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 PolygonCount = 0;

	/** 逐面 UV 包围盒小于等于 texel 阈值（像素点 UV）的面数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 PixelFaceCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	float PixelFaceRatio = 0.0f;

	/** 量化去重后的颜色数；未找到可用调色板时为 -1 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorCount = -1;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Summary;

	/** 读取失败原因（无 UV / 无网格描述 / 无调色板等） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Failure;
};

/** 单个资产的审计结果（CSV 一行） */
USTRUCT(BlueprintType)
struct FNibsT08AuditRow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetPath;

	/** SkeletalMesh / StaticMesh */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetType;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 LODCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 UVChannelCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 MaterialSlotCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 MorphTargetCount = 0;

	/** 非 Opaque 材质槽数量（透明/遮罩等语义，T-08.3 必须沿用） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 NonOpaqueSlotCount = 0;

	/** 双面材质槽数量 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TwoSidedSlotCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString SlotNames;

	/** 材质里引用到的全部贴图（| 分隔） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString PaletteCandidates;

	/** 实际用于取色的调色板贴图 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString PaletteUsed;

	/** LOD0 的像素点 UV 面占比 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	float PixelFaceRatio = 0.0f;

	/** LOD0 量化去重后的颜色数（预估材质槽数）；-1 表示未取到色 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorCount = -1;

	/** PixelUV / Mixed / Normal / NoUV / Error */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Verdict;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString LODSummary;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Notes;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08LODStats> LODs;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08ColorBin> Colors;
};

/** 审计参数 */
USTRUCT(BlueprintType)
struct FNibsT08AuditOptions
{
	GENERATED_BODY()

	/** 面 UV 包围盒（以 texel 计）不超过该值即认为该面是像素点 UV */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	float PixelUVTexelThreshold = 1.5f;

	/** 像素点 UV 面占比达到该值即判定整模型为像素 UV */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	float PixelUVRatioThreshold = 0.6f;

	/** 颜色量化容差：sRGB 8bit 每通道最大差值，0 表示不合并 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 ColorQuantizeTolerance = 6;

	/** 未指定调色板时，用于估算 texel 尺寸的贴图边长下限 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 FallbackTexelSize = 1024;

	/** 指定调色板贴图；为空则自动从材质引用贴图中挑选 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	UTexture2D* PaletteTextureOverride = nullptr;

	/** 是否写 CSV */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bWriteCsv = true;

	/** CSV 输出目录；为空则为 Saved/NibsT08 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString OutputDirOverride;
};

/** 审计汇总 */
USTRUCT(BlueprintType)
struct FNibsT08AuditResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08AuditRow> Rows;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString CsvPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 AssetCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 PixelUVMeshCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/**
 * T-08.2 一条人工校正规则（JSON 里手改）。
 * 颜色支持 #RRGGBB / RRGGBB / #RGB 三种写法。
 * Action：
 *   merge   —— From 的面数并入 To，From 消失
 *   replace —— From 改色成 To（撞到已有的 To 时自动合并）
 *   exclude —— From 不参与输出（保留数据，颜色数与占比不计）
 */
USTRUCT(BlueprintType)
struct FNibsT08ColorOverride
{
	GENERATED_BODY()

	/** 被处理的原色 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString From;

	/** 目标颜色（merge / replace 使用） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString To;

	/** merge / replace / exclude */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString Action = TEXT("merge");

	/** 备注，不参与计算 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString Note;
};

/**
 * T-08.2 颜色表：落盘为 Saved/NibsT08/ColorTables/<资产名>_color_table.json，
 * 可手工编辑 Colors / Overrides 后重新"应用校正"。
 * Hex 是唯一权威颜色值，LinearColor / FaceRatio / SlotName 都会在应用校正时重算。
 */
USTRUCT(BlueprintType)
struct FNibsT08ColorTable
{
	GENERATED_BODY()

	/** JSON 结构版本，便于以后迁移 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 FormatVersion = 1;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetPath;

	/** 资产名，同时决定 JSON 文件名 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetName;

	/** SkeletalMesh / StaticMesh */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetType;

	/** 取色用的调色板贴图 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString PaletteTexture;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorQuantizeTolerance = 6;

	/** 生成颜色表时使用的 LOD（当前固定 0） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 LodIndex = 0;

	/** 该 LOD 的三角形总数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TotalFaces = 0;

	/** 应用校正后的有效颜色数（不含 excluded） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorCount = 0;

	/** 应用校正后的有效面数（不含 excluded） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ActiveFaceCount = 0;

	/** LOD0 像素点 UV 面占比，用于快速判断该表是否值得做 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	float PixelFaceRatio = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Verdict;

	/** 是否存在人工校正（写入了 Overrides） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bManualAdjusted = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08ColorBin> Colors;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08ColorOverride> Overrides;

	/** 运行期字段，不写入 JSON */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString JsonPath;

	/** 运行期字段，不写入 JSON */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString CsvPath;

	/** 运行期字段，不写入 JSON */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** 批量颜色表结果 */
USTRUCT(BlueprintType)
struct FNibsT08ColorTableResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08ColorTable> Tables;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TableCount = 0;

	/** 所有表有效颜色数之和 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TotalColorCount = 0;

	/** 无法生成/读取的表数量 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SkippedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString OutputDir;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** T-08.3 重组分组里的一个来源材质槽 */
USTRUCT(BlueprintType)
struct FNibsT08SlotSource
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 MaterialSlotIndex = -1;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString SlotName;

	/** 原槽语义（Opaque / Masked / Translucent，双面追加 _TwoSided） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Semantic;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 FaceCount = 0;
};

/**
 * T-08.3 一个重组后的材质槽（对应一个 PolygonGroup / Section）。
 * 分组键 =（量化颜色，原材质槽语义），同色同语义的多个原槽会合并。
 */
USTRUCT(BlueprintType)
struct FNibsT08SlotGroup
{
	GENERATED_BODY()

	/** 重组后的槽序号，按颜色表顺序 + 语义排序 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 NewSlotIndex = 0;

	/** 稳定槽名：<颜色表槽名>_<语义>，例如 T08_C03_020202_Opaque */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString SlotName;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString ColorHex;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FLinearColor LinearColor = FLinearColor::Black;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Semantic;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 FaceCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	float FaceRatio = 0.0f;

	/** 该颜色被人工排除：保留数据，本次预演不重建该槽 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bExcludedColor = false;

	/** 语义是否与该组所有来源槽一致（分组正确性的自检） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bSemanticPreserved = true;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SourceSlotCount = 0;

	/** 来源槽名（| 分隔） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString SourceSlots;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08SlotSource> Sources;
};

/** T-08.3 单个 LOD 的槽位布局（预演，不改资产） */
USTRUCT(BlueprintType)
struct FNibsT08LODSlotLayout
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 LodIndex = 0;

	/** UV 来源：MeshDescription / RenderData */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString UvSource;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TriangleCount = 0;

	/** 成功归入某个颜色的三角形数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 AssignedTriangles = 0;

	/** 无 UV 或采样失败，未归类的三角形数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 UnmappedTriangles = 0;

	/** 重组前该 LOD 的 Section 数（渲染数据为准，取不到时按用到的原槽数） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SectionCountBefore = 0;

	/** 重组后需要新建的 Section 数（不含被排除颜色的分组） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SectionCountAfter = 0;

	/** 被排除颜色覆盖的面数（这些面保留原槽，不计入重组后 Section 数） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ExcludedFaces = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08SlotGroup> Groups;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Warnings;
};

/** T-08.3 资产级槽位布局（预演，不改资产） */
USTRUCT(BlueprintType)
struct FNibsT08SlotLayout
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 FormatVersion = 1;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetName;

	/** SkeletalMesh / StaticMesh */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetType;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString PaletteTexture;

	/** 颜色表有效颜色数（应用校正后） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorCount = 0;

	/** 各 LOD 重组后 Section 数的最大值 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 MaxSlotCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bExceedsRecommended = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bExceedsFeasible = false;

	/** 全部 LOD 的语义保持检查是否通过 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bSemanticsPreserved = true;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08LODSlotLayout> Lods;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString JsonPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString CsvPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** T-08.3 预演参数 */
USTRUCT(BlueprintType)
struct FNibsT08SlotLayoutOptions
{
	GENERATED_BODY()

	/** 推荐段数上限，超过给出提示（文档口径：≤8 推荐） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 MaxRecommendedSlots = 8;

	/** 可行段数上限，超过建议先提高颜色量化或排除颜色（文档口径：>16 不建议） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 MaxFeasibleSlots = 16;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bWriteCsv = true;

	/** 输出目录；为空则为 Saved/NibsT08/SlotLayouts */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString OutputDirOverride;
};

/** T-08.3 批量预演结果 */
USTRUCT(BlueprintType)
struct FNibsT08SlotLayoutResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08SlotLayout> Layouts;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 LayoutCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SkippedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 MaxSlotCount = 0;

	/** 超过推荐 / 可行阈值的资产数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 OverRecommendedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString OutputDir;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** T-08.4 父材质变体（按混合模式 + 双面，目标 ≤3 个） */
USTRUCT(BlueprintType)
struct FNibsT08MaterialVariant
{
	GENERATED_BODY()

	/** 变体键，例如 Opaque / Opaque_TwoSided / Masked */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString VariantKey;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString BlendMode = TEXT("Opaque");

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bTwoSided = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString ParentMaterialPath;

	/** 该变体下的纯色数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bExisted = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bCreated = false;
};

/** T-08.4 一个纯色 MI（按颜色全局去重） */
USTRUCT(BlueprintType)
struct FNibsT08MaterialEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString ColorHex;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FLinearColor LinearColor = FLinearColor::Black;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString VariantKey;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString MaterialName;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString MaterialPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 AssetCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 FaceCount = 0;

	/** 用到该颜色的资产名（| 分隔，最多 8 个） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Assets;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bExisted = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bCreated = false;
};

/** T-08.4 材质方案（批次级，颜色全局去重） */
USTRUCT(BlueprintType)
struct FNibsT08MaterialPlan
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 FormatVersion = 1;

	/** 计划名，决定落盘文件名 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString ScopeName;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FString> SourceRoots;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString GeneratedRoot;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 AssetCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 VariantCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bExceedsVariantLimit = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bAssetsCreated = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08MaterialVariant> Variants;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08MaterialEntry> Entries;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString JsonPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString CsvPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** T-08.4 参数 */
USTRUCT(BlueprintType)
struct FNibsT08MaterialOptions
{
	GENERATED_BODY()

	/** 允许写/改的资产根目录；为空则默认只允许 /Game/RPGMonsterWave2PBR */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	TArray<FString> AllowedRoots;

	/** 生成物输出目录；为空则为 <允许根>/NibsT08/Generated */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString GeneratedRoot;

	/** 是否真的创建资产；预演时保持 false */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bCreateAssets = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bWriteCsv = true;

	/** 父材质变体上限，超过则不发创建 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 MaxParentVariants = 3;
};

/** T-08.5 单个 LOD 的应用结果 */
USTRUCT(BlueprintType)
struct FNibsT08ApplyLODResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 LodIndex = 0;

	/** 颜色来源：MeshDescriptionUV / RenderDataUV */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString UvSource;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TriangleCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 PolygonCount = 0;

	/** 非三角形面数：无法按面拆色，按该面首个三角形归类 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 NonTrianglePolygonCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SectionCountBefore = 0;

	/** 应用后实际有面的材质槽数（= 预期 Section 数） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SectionCountAfter = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 AssignedPolygons = 0;

	/** 归不到颜色（缺 UV / 颜色被排除）而留在原槽的面数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 FallbackPolygons = 0;

	/** 渲染数据三角形与网格描述三角形的匹配比例（1 表示全部按位置对上） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	float TriangleMatchRatio = 1.f;

	/** 位置匹配的诊断信息（包围盒、样例质心），用于排查坐标系/缩放差异 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString MatchDiagnostics;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bCommitted = false;

	/** 提交前原始 LOD 顶点数（用于核对重建是否发生顶点合并） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 OriginalVertexCount = 0;

	/** 重建后 LOD 顶点数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 RebuiltVertexCount = 0;

	/** 从原始 LOD 顶点把切线写回网格描述的匹配比例（1 表示全部按位置+UV 对上） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	float TangentMatchRatio = 1.f;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08SlotGroup> Groups;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Warnings;
};

/** T-08.5 单个网格的应用结果 */
USTRUCT(BlueprintType)
struct FNibsT08ApplyMeshResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetName;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetType;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 LODCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SlotCountBefore = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SlotCountAfter = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorCount = 0;

	/** 应用后的槽名（与材质槽顺序一致） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FString> SlotNames;

	/** 应用后的槽材质路径（与 SlotNames 一一对应，可能为空表示原槽） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FString> SlotMaterials;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bModified = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bSaved = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08ApplyLODResult> Lods;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** T-08.5 参数 */
USTRUCT(BlueprintType)
struct FNibsT08ApplyOptions
{
	GENERATED_BODY()

	/** 允许写/改的资产根；为空时读 allowed_roots.txt，再退回 /Game/RPGMonsterWave2PBR */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	TArray<FString> AllowedRoots;

	/** 纯色 MI 所在目录；为空时用 /Game/RPGMonsterWave2PBR/NibsT08/Generated */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString GeneratedRoot;

	/** 实验沙盒根：只允许改这下面的网格，默认 /Game/NibsT08Sandbox */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString SandboxRoot = TEXT("/Game/NibsT08Sandbox");

	/** false = 只探测（只读），true = 真的重建槽位并提交保存 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bApply = false;

	/** 应用后是否保存包 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bSaveAssets = true;

	/** 每个资产允许的最大材质槽数，超过直接拒绝 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 MaxSlots = 32;

	/** 双区域模式：效果区单独一个槽、其余一个槽，不再按颜色拆槽 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bDualZone = false;

	/** 双区域模式下属于效果区的颜色（#RRGGBB 或 RRGGBB）；为空时取面数最多的颜色 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	TArray<FString> EffectZoneColors;

	/** 双区域模式的两个槽名：[0]=效果区、[1]=非效果区 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	TArray<FString> DualZoneSlotNames;

	/** 双区域模式的两个材质路径；为空时两个槽都沿用网格原本的材质 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	TArray<FString> DualZoneMaterialPaths;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bWriteCsv = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString OutputDirOverride;
};

/** T-08.5 批量结果 */
USTRUCT(BlueprintType)
struct FNibsT08ApplyResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08ApplyMeshResult> Meshes;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 MeshCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 AppliedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ModifiedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SkippedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TotalSlotCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString SandboxRoot;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString OutputDir;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString JsonPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString CsvPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** T-08.7 单个 LOD 的展开/烘焙结果 */
USTRUCT(BlueprintType)
struct FNibsT08BakeLODResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 LodIndex = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TriangleCount = 0;

	/** xatlas 切出的 UV 岛数量 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ChartCount = 0;

	/** 送去展开的顶点数（按位置去重后） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SoupVertexCount = 0;

	/** 新 UV 三角形面积之和（0..1，衡量图集利用率） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	float UVAreaCoverage = 0.f;

	/** 烘焙进贴图的三角形数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 BakedTriangles = 0;

	/** 烘焙贴图里被填到的 texel 数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 BakedTexels = 0;

	/** 自检：新 UV 质心处的烘焙色与旧 UV 质心采样色一致的三角形数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorMatchTriangles = 0;

	/** 自检参与比较的三角形数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 ColorMatchTested = 0;

	/** 顶点色渐变处理说明（全白 / 已烘入贴图） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString VertexColorNote;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SectionCountAfter = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bCommitted = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Warnings;
};

/** T-08.7 单个网格的展开/烘焙结果 */
USTRUCT(BlueprintType)
struct FNibsT08BakeMeshResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString AssetName;

	/** 取色用的源贴图（原材质里的底色图） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString PaletteTexture;

	/** 生成的烘焙贴图 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString TexturePath;

	/** 生成的父材质（2 个槽共用） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString MaterialPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TextureSize = 0;

	/** 效果区面数 / 非效果区面数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 EffectFaces = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 BaseFaces = 0;

	/** 实际用来判定效果区的颜色（请求色里在网格上真实出现的） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FString> MatchedEffectColors;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FString> SlotNames;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FString> SlotMaterials;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bModified = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bSaved = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08BakeLODResult> Lods;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** T-08.7 参数 */
USTRUCT(BlueprintType)
struct FNibsT08BakeOptions
{
	GENERATED_BODY()

	/** 允许改写的资产根；被处理的网格必须在这下面（只动副本，不动源目录） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString AllowedWriteRoot = TEXT("/Game/T08_Baked");

	/** false = 只计算 UV 与覆盖率，不写 UV/贴图/材质，也不保存 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bApply = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bSaveAssets = true;

	/** 烘焙贴图边长 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 TextureSize = 1024;

	/** UV 岛之间的间隔 texel（防止采样串色）；>4 时岛边缘更不易露缝 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 Padding = 2;

	/** xatlas 图表生长迭代次数；越高图表越完整、缝越少 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 ChartMaxIterations = 1;

	/** xatlas 图表生长代价上限；越高允许跨更多曲率合并，岛更少更大 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	float ChartMaxCost = 2.0f;

	/** 法线偏差权重；越低越允许在曲面处继续生长，岛更少 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	float ChartNormalDeviationWeight = 2.0f;

	/** 图表面积上限（UV 空间）；0 = 不限制 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	float ChartMaxArea = 0.0f;

	/** 打包用暴力搜索，排列更紧、岛间距更均匀（网格不大时开销可接受） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bBruteForcePack = false;

	/** 图表按 4x4 对齐打包，减少采样跨越岛边界的概率 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bBlockAlignPack = false;

	/** 允许对「单纹素面」做纯色化：像素点 UV 的面在旧 UV 里只覆盖一个纹素，这类面按单色平铺可去除插值噪点；
	 *  具体哪些面算单纹素面由 FaceFlatAreaThreshold 决定，不是无脑全平铺 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bFlattenFaces = true;

	/** 混合采样：仅当某个面在旧 UV 里覆盖的纹素面积不超过该阈值时，才把这个面按单色平铺；
	 *  超过阈值（真正有贴图面积的面）改为逐纹素采样，保住原贴图的真实细节与渐变 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	float FaceFlatAreaThreshold = 1.5f;


	/** 逐纹素采样时做 2x2 超采样：四样本接近则在线性空间平均（平滑真实渐变），相差大则取众数（不凭空造中间色） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bSupersampleBake = true;

	/** 烘焙倍率：按 N 倍分辨率光栅化后做 NxN 盒式降采样，模拟原贴图的 BC 压缩混色，
	 *  让颜色边界产生真实的中间色（1=不模拟，2=推荐） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 BakeSupersampleScale = 2;

	/** 覆盖率加权采样：每个烘焙纹素取 N×N 子样本，在源贴图做双线性采样并全程线性空间平均，
	 *  不做「取众数」门控、不按面质心平铺；边界过渡由真实覆盖比例产生（更接近原贴图抗锯齿边） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bBakeCoverageSampling = false;

	/** 覆盖率采样的每纹素子采样边长（N×N，默认 4 → 每纹素 16 次采样） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 BakeCoverageSubsamples = 4;

	/** 烘焙贴图是否生成 mip（远处缩小时由 mip 平均继续柔化像素感） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bGenerateMips = true;

	/** 色块边界定向平滑半径（texel，0=关闭）：只对颜色跳变处做扩边混合，
	 *  把硬台阶变成有宽度的渐变，不影响大片同色区域 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 BakeSmoothRadius = 3;

	/** 判定为「颜色跳变」的通道差阈值；低于该值的相邻纹素视为同一色块，不参与平滑 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 BakeSmoothEdgeDelta = 8;

	/** true = 拆 2 个槽（本体槽 + 换皮槽），false = 保持原来的单个槽 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	bool bDualZone = true;

	/** 换皮槽（装被选中颜色=效果区的面）放在哪个材质槽位：0 或 1（默认 1 = 第二个槽位）；另一个槽为本体槽 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 SpecialSlotIndex = 1;

	/** 属于换皮槽（效果区）的颜色；为空时取面数最多的颜色 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	TArray<FString> EffectZoneColors;

	/** 换皮槽（特殊/效果槽）名字 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString EffectSlotName = TEXT("T08_Skin");

	/** 本体槽名字 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString BaseSlotName = TEXT("T08_Body");

	/** 面颜色判定为「属于某个请求色」的通道容差（sRGB 8bit） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	int32 ColorTolerance = 12;

	/** 报告目录；为空则为 Saved/NibsT08/BakeReports */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NIBS|T08")
	FString OutputDirOverride;
};

/** T-08.7 批量结果 */
USTRUCT(BlueprintType)
struct FNibsT08BakeResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FNibsT08BakeMeshResult> Meshes;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 MeshCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 AppliedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SkippedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString OutputDir;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString JsonPath;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};

/** 换皮槽（效果区）划槽预览（只读，不改资产） */
USTRUCT(BlueprintType)
struct FNibsT08EffectPreview
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;

	/** 命中换皮槽的面数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 EffectFaces = 0;

	/** 其余（本体槽）面数 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 BaseFaces = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 TotalFaces = 0;

	/** 实际命中的请求色（规范化 #RRGGBB） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FString> MatchedColors;

	/** 请求了但没有任何面命中的颜色 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<FString> MissingColors;

	/** 各请求色各自命中的面数（与 MatchedColors 一一对应） */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	TArray<int32> MatchedColorFaces;

	/** 实际用于取色的底色贴图 */
	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString PaletteTexture;
};

/** 测试副本复制结果 */
USTRUCT(BlueprintType)
struct FNibsT08SandboxResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString SourceRoot;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString SandboxRoot;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 AssetCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 CopiedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	int32 SkippedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "NIBS|T08")
	FString Message;
};
