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
