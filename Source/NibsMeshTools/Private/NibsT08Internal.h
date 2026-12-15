#pragma once

#include "CoreMinimal.h"
#include "MeshDescription.h"
#include "NibsT08Types.h"

class UMaterialInterface;
class UTexture2D;
class FStaticMeshVertexBuffer;

/**
 * NibsMeshTools 模块内部共享实现（非 UObject、不参与反射）。
 * T-08.1 审计与 T-08.3 槽位布局共用：调色板采样、UV 来源抽象、材质槽信息、颜色/CSV 工具。
 */
namespace NibsT08
{
	// ------------------------------------------------------------------
	// 文本与颜色工具
	// ------------------------------------------------------------------

	FString CsvQuote(const FString& In);

	FString ColorToHex(const FColor& Color);

	/** 统一成 #RRGGBB；非法返回空串（支持 #RGB 简写与不带 # / 0x 的写法） */
	FString NormalizeHex(const FString& In);

	FLinearColor HexToLinearColor(const FString& NormalizedHex);

	FColor HexToColor(const FString& NormalizedHex);

	FString JoinTextures(const TArray<UTexture2D*>& Textures);

	FString JoinNames(const TArray<FString>& Names);

	// ------------------------------------------------------------------
	// 调色板采样：直接读源图，按 UV 逐 texel 解码，不整张缓存
	// ------------------------------------------------------------------

	struct FPaletteSampler
	{
		UTexture2D* Texture = nullptr;
		int32 Width = 0;
		int32 Height = 0;
		ETextureSourceFormat Format = TSF_Invalid;
		const uint8* Data = nullptr;
		bool bLocked = false;

		bool Init(UTexture2D* InTexture);
		void Shutdown();
		bool IsValid() const;

		/** 最近邻取色，UV 越界按 clamp 处理；返回值是源图显示空间（sRGB 8bit）颜色 */
		FColor SampleUV(const FVector2f& UV) const;

		/** 双线性取色（线性空间插值），模拟 GPU 采样原贴图的软边；返回线性颜色 */
		FLinearColor SampleUVBilinear(const FVector2f& UV) const;
	};

	/** 在已量化颜色表里按通道容差找相同颜色，返回下标；找不到返回 INDEX_NONE */
	int32 FindExistingColor(const TArray<FColor>& Distinct, const FColor& Candidate, int32 Tolerance);

	// ------------------------------------------------------------------
	// UV 来源抽象
	// 骨骼网格的网格描述常常只有 UV 元素、没有三角形 UV 映射，
	// 此时 UV 只存在于渲染数据的顶点缓冲里，需要回退读取。
	// ------------------------------------------------------------------

	class FUVTriangleSource
	{
	public:
		virtual ~FUVTriangleSource() = default;

		virtual bool IsValid() const = 0;
		virtual int32 GetTriangleCount() const = 0;
		virtual bool GetTriangleUVs(int32 TriangleIndex, FVector2f (&OutUVs)[3]) const = 0;
	};

	/** 从网格描述的三角形 UV 属性读取 */
	class FMeshDescriptionUVSource : public FUVTriangleSource
	{
	public:
		explicit FMeshDescriptionUVSource(const FMeshDescription& InMesh);

		virtual bool IsValid() const override { return bValid; }
		virtual int32 GetTriangleCount() const override { return TriangleIDs.Num(); }
		virtual bool GetTriangleUVs(int32 TriangleIndex, FVector2f (&OutUVs)[3]) const override;

	private:
		const FMeshDescription& Mesh;
		TArray<FTriangleID> TriangleIDs;
		bool bValid = false;
	};

	/** 从骨骼网格渲染数据的顶点缓冲读取 UV0 */
	class FSkeletalRenderUVSource : public FUVTriangleSource
	{
	public:
		bool Init(const class USkeletalMesh* InMesh, int32 LODIndex);

		virtual bool IsValid() const override { return bValid; }
		virtual int32 GetTriangleCount() const override { return Indices.Num() / 3; }
		virtual bool GetTriangleUVs(int32 TriangleIndex, FVector2f (&OutUVs)[3]) const override;

	private:
		const FStaticMeshVertexBuffer* VertexBuffer = nullptr;
		TArray<uint32> Indices;
		bool bValid = false;
	};

	// ------------------------------------------------------------------
	// 材质槽信息（按槽顺序：名字 / 材质 / 语义计数 / 引用到的贴图）
	// ------------------------------------------------------------------

	struct FSlotInfo
	{
		TArray<FString> SlotNames;
		TArray<UMaterialInterface*> Materials;
		int32 NonOpaqueSlotCount = 0;
		int32 TwoSidedSlotCount = 0;
		TArray<UTexture2D*> Textures;
	};

	void CollectSlotInfo(const TArray<UMaterialInterface*>& SlotMaterials, const TArray<FName>& SlotNameList, FSlotInfo& OutInfo);

	/** 调色板贴图打分：名字像底色、sRGB、颜色数适中（不是 1x1 白图/照片细节图）得分高 */
	int32 PaletteTextureScore(UTexture2D* Texture);

	bool PickPalette(const FNibsT08AuditOptions& Options, const TArray<UTexture2D*>& Candidates, FPaletteSampler& OutSampler, FString& OutPaletteName);

	// ------------------------------------------------------------------
	// 切线回填
	// ------------------------------------------------------------------

	/**
	 * 从原始 LOD 顶点按（位置, UV0）把切线回填到网格描述的顶点实例。
	 * CommitMeshDescription 之后重建时描述里没有切线会按平面法线处理，
	 * 同位置的顶点会被大量合并（实测 1084 -> 882），外观出现硬边。
	 * 返回匹配比例（0..1）。必须在改 UV0 之前调用。
	 */
	float RestoreImportedTangents(class USkeletalMesh* Mesh, int32 LodIndex, FMeshDescription& MeshDescription);
}
