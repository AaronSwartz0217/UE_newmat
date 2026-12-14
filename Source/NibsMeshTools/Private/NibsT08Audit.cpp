#include "NibsT08Audit.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureDefines.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IContentBrowserSingleton.h"
#include "Math/Float16.h"
#include "Materials/MaterialInterface.h"
#include "MeshAttributes.h"
#include "MeshDescription.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "Rendering/MultiSizeIndexContainer.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "RHIFeatureLevel.h"

DEFINE_LOG_CATEGORY_STATIC(LogNibsT08, Log, All);

namespace
{
	// ------------------------------------------------------------------
	// 输出目录 / 文本工具
	// ------------------------------------------------------------------

	FString ResolveOutputDir(const FNibsT08AuditOptions& Options)
	{
		return Options.OutputDirOverride.IsEmpty()
			? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NibsT08"))
			: Options.OutputDirOverride;
	}

	FString CsvQuote(const FString& In)
	{
		return FString::Printf(TEXT("\"%s\""), *In.Replace(TEXT("\""), TEXT("\"\"")));
	}

	FString ColorToHex(const FColor& Color)
	{
		return FString::Printf(TEXT("#%02X%02X%02X"), Color.R, Color.G, Color.B);
	}

	FString JoinTextures(const TArray<UTexture2D*>& Textures)
	{
		FString Joined;
		for (const UTexture2D* Texture : Textures)
		{
			if (!Texture)
			{
				continue;
			}
			if (!Joined.IsEmpty())
			{
				Joined += TEXT("|");
			}
			Joined += Texture->GetName();
		}
		return Joined;
	}

	FString JoinNames(const TArray<FString>& Names)
	{
		FString Joined;
		for (const FString& Name : Names)
		{
			if (!Joined.IsEmpty())
			{
				Joined += TEXT("|");
			}
			Joined += Name;
		}
		return Joined;
	}

	// ------------------------------------------------------------------
	// 调色板采样：直接读源图，按需逐 texel 解码，不整张缓存
	// ------------------------------------------------------------------

	struct FPaletteSampler
	{
		UTexture2D* Texture = nullptr;
		int32 Width = 0;
		int32 Height = 0;
		ETextureSourceFormat Format = TSF_Invalid;
		const uint8* Data = nullptr;
		bool bLocked = false;

		bool Init(UTexture2D* InTexture)
		{
			Shutdown();
			Texture = InTexture;
			if (!Texture || !Texture->Source.IsValid() || Texture->Source.GetNumMips() <= 0)
			{
				Texture = nullptr;
				return false;
			}

			Width = static_cast<int32>(Texture->Source.GetSizeX());
			Height = static_cast<int32>(Texture->Source.GetSizeY());
			if (Width <= 0 || Height <= 0)
			{
				Texture = nullptr;
				return false;
			}

			Format = Texture->Source.GetFormat();
			Data = Texture->Source.LockMipReadOnly(0);
			bLocked = Data != nullptr;
			if (!bLocked)
			{
				Texture = nullptr;
			}
			return bLocked;
		}

		void Shutdown()
		{
			if (bLocked && Texture)
			{
				Texture->Source.UnlockMip(0);
			}
			bLocked = false;
			Data = nullptr;
			Texture = nullptr;
			Width = 0;
			Height = 0;
			Format = TSF_Invalid;
		}

		bool IsValid() const
		{
			return bLocked && Data != nullptr && Width > 0 && Height > 0;
		}

		/** 最近邻取色，UV 越界按 clamp 处理；返回值是源图显示空间（sRGB 8bit）颜色 */
		FColor SampleUV(const FVector2f& UV) const
		{
			if (!IsValid())
			{
				return FColor(255, 0, 255);
			}

			const int32 X = FMath::Clamp(FMath::FloorToInt(UV.X * static_cast<float>(Width)), 0, Width - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt(UV.Y * static_cast<float>(Height)), 0, Height - 1);
			const int64 TexelIndex = static_cast<int64>(Y) * Width + X;

			switch (Format)
			{
			case TSF_BGRA8:
			{
				const uint8* Pixel = Data + TexelIndex * 4;
				return FColor(Pixel[2], Pixel[1], Pixel[0], Pixel[3]);
			}
			case TSF_G8:
			{
				const uint8 Gray = Data[TexelIndex];
				return FColor(Gray, Gray, Gray, 255);
			}
			case TSF_RGBA16:
			{
				const uint16* Pixel = reinterpret_cast<const uint16*>(Data) + TexelIndex * 4;
				const FLinearColor Linear(Pixel[0] / 65535.f, Pixel[1] / 65535.f, Pixel[2] / 65535.f, Pixel[3] / 65535.f);
				return Linear.ToFColor(true);
			}
			case TSF_RGBA16F:
			{
				const FFloat16* Pixel = reinterpret_cast<const FFloat16*>(Data) + TexelIndex * 4;
				const FLinearColor Linear(Pixel[0].GetFloat(), Pixel[1].GetFloat(), Pixel[2].GetFloat(), Pixel[3].GetFloat());
				return Linear.ToFColor(true);
			}
			case TSF_RGBA32F:
			{
				const float* Pixel = reinterpret_cast<const float*>(Data) + TexelIndex * 4;
				return FLinearColor(Pixel[0], Pixel[1], Pixel[2], Pixel[3]).ToFColor(true);
			}
			case TSF_G16:
			{
				const uint16 Gray = reinterpret_cast<const uint16*>(Data)[TexelIndex];
				return FLinearColor(Gray / 65535.f, Gray / 65535.f, Gray / 65535.f, 1.f).ToFColor(true);
			}
			case TSF_R16F:
			{
				const FFloat16 Gray = reinterpret_cast<const FFloat16*>(Data)[TexelIndex];
				return FLinearColor(Gray.GetFloat(), Gray.GetFloat(), Gray.GetFloat(), 1.f).ToFColor(true);
			}
			case TSF_R32F:
			{
				const float Gray = reinterpret_cast<const float*>(Data)[TexelIndex];
				return FLinearColor(Gray, Gray, Gray, 1.f).ToFColor(true);
			}
			default:
				return FColor(255, 0, 255);
			}
		}
	};

	// ------------------------------------------------------------------
	// 颜色量化
	// ------------------------------------------------------------------

	int32 FindExistingColor(const TArray<FColor>& Distinct, const FColor& Candidate, int32 Tolerance)
	{
		for (int32 Index = 0; Index < Distinct.Num(); ++Index)
		{
			const FColor& Existing = Distinct[Index];
			if (FMath::Abs(static_cast<int32>(Existing.R) - static_cast<int32>(Candidate.R)) <= Tolerance
				&& FMath::Abs(static_cast<int32>(Existing.G) - static_cast<int32>(Candidate.G)) <= Tolerance
				&& FMath::Abs(static_cast<int32>(Existing.B) - static_cast<int32>(Candidate.B)) <= Tolerance)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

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
		explicit FMeshDescriptionUVSource(const FMeshDescription& InMesh)
			: Mesh(InMesh)
		{
			if (Mesh.GetNumUVElementChannels() <= 0)
			{
				return;
			}

			const FMeshConstAttributes Attributes(Mesh);
			const TTriangleAttributesConstRef<TArrayView<FUVID>> TriangleUVs = Attributes.GetTriangleUVIndices();
			if (!TriangleUVs.IsValid() || TriangleUVs.GetNumChannels() <= 0)
			{
				return;
			}

			for (const FTriangleID TriangleID : Mesh.Triangles().GetElementIDs())
			{
				TriangleIDs.Add(TriangleID);
			}
			bValid = TriangleIDs.Num() > 0;
		}

		virtual bool IsValid() const override { return bValid; }
		virtual int32 GetTriangleCount() const override { return TriangleIDs.Num(); }

		virtual bool GetTriangleUVs(int32 TriangleIndex, FVector2f (&OutUVs)[3]) const override
		{
			if (!TriangleIDs.IsValidIndex(TriangleIndex))
			{
				return false;
			}

			const FMeshConstAttributes Attributes(Mesh);
			const TUVAttributesConstRef<FVector2f> UVAttribute = Attributes.GetUVCoordinates(0);
			const TTriangleAttributesConstRef<TArrayView<FUVID>> TriangleUVs = Attributes.GetTriangleUVIndices();
			const TArrayView<const FUVID> UVIds = TriangleUVs.Get(TriangleIDs[TriangleIndex]);
			if (UVIds.Num() < 3)
			{
				return false;
			}

			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (!Mesh.IsUVValid(UVIds[Corner], 0))
				{
					return false;
				}
				OutUVs[Corner] = UVAttribute.Get(UVIds[Corner]);
			}
			return true;
		}

	private:
		const FMeshDescription& Mesh;
		TArray<FTriangleID> TriangleIDs;
		bool bValid = false;
	};

	/** 从骨骼网格渲染数据的顶点缓冲读取 UV0 */
	class FSkeletalRenderUVSource : public FUVTriangleSource
	{
	public:
		bool Init(USkeletalMesh* InMesh, int32 LODIndex)
		{
			if (!InMesh)
			{
				return false;
			}

			const FSkeletalMeshRenderData* RenderData = InMesh->GetResourceForRendering();
			if (!RenderData || !RenderData->LODRenderData.IsValidIndex(LODIndex))
			{
				return false;
			}

			const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
			if (!LODData.MultiSizeIndexContainer.IsIndexBufferValid())
			{
				return false;
			}

			LODData.MultiSizeIndexContainer.GetIndexBuffer(Indices);
			VertexBuffer = &LODData.StaticVertexBuffers.StaticMeshVertexBuffer;
			if (!VertexBuffer || VertexBuffer->GetNumTexCoords() == 0 || Indices.Num() < 3)
			{
				return false;
			}

			bValid = true;
			return true;
		}

		virtual bool IsValid() const override { return bValid; }
		virtual int32 GetTriangleCount() const override { return Indices.Num() / 3; }

		virtual bool GetTriangleUVs(int32 TriangleIndex, FVector2f (&OutUVs)[3]) const override
		{
			const int32 BaseIndex = TriangleIndex * 3;
			if (!bValid || BaseIndex + 2 >= Indices.Num())
			{
				return false;
			}

			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				OutUVs[Corner] = VertexBuffer->GetVertexUV(Indices[BaseIndex + Corner], 0);
			}
			return true;
		}

	private:
		const FStaticMeshVertexBuffer* VertexBuffer = nullptr;
		TArray<uint32> Indices;
		bool bValid = false;
	};

	// ------------------------------------------------------------------
	// 按三角形判定像素 UV 并取色
	// ------------------------------------------------------------------

	void AuditUVSource(
		const FUVTriangleSource& Source,
		const FPaletteSampler& Sampler,
		int32 LODIndex,
		const FNibsT08AuditOptions& Options,
		FNibsT08LODStats& OutStats,
		TArray<FNibsT08ColorBin>& OutBins)
	{
		OutStats.LODIndex = LODIndex;
		OutStats.TriangleCount = Source.GetTriangleCount();

		if (!Source.IsValid())
		{
			OutStats.Failure = TEXT("无可用 UV 数据");
			return;
		}

		const float TexelThreshold = FMath::Max(Options.PixelUVTexelThreshold, 0.01f);
		const int32 Tolerance = FMath::Max(Options.ColorQuantizeTolerance, 0);
		const float TexelWidth = Sampler.IsValid() ? static_cast<float>(Sampler.Width) : static_cast<float>(FMath::Max(Options.FallbackTexelSize, 1));
		const float TexelHeight = Sampler.IsValid() ? static_cast<float>(Sampler.Height) : static_cast<float>(FMath::Max(Options.FallbackTexelSize, 1));

		TArray<FColor> DistinctColors;
		TArray<int32> DistinctCounts;
		int32 PixelFaceCount = 0;
		int32 SampledFaceCount = 0;

		for (int32 TriangleIndex = 0; TriangleIndex < Source.GetTriangleCount(); ++TriangleIndex)
		{
			FVector2f Corners[3];
			if (!Source.GetTriangleUVs(TriangleIndex, Corners))
			{
				continue;
			}

			FVector2f MinUV(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
			FVector2f MaxUV(TNumericLimits<float>::Lowest(), TNumericLimits<float>::Lowest());
			FVector2f SumUV(0.f, 0.f);

			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector2f& UV = Corners[Corner];
				MinUV.X = FMath::Min(MinUV.X, UV.X);
				MinUV.Y = FMath::Min(MinUV.Y, UV.Y);
				MaxUV.X = FMath::Max(MaxUV.X, UV.X);
				MaxUV.Y = FMath::Max(MaxUV.Y, UV.Y);
				SumUV += UV;
			}

			const float SpanU = (MaxUV.X - MinUV.X) * TexelWidth;
			const float SpanV = (MaxUV.Y - MinUV.Y) * TexelHeight;
			if (FMath::Max(SpanU, SpanV) <= TexelThreshold)
			{
				++PixelFaceCount;
			}

			if (Sampler.IsValid())
			{
				const FVector2f Center = SumUV / 3.f;
				const FColor Sampled = Sampler.SampleUV(Center);
				const int32 Existing = FindExistingColor(DistinctColors, Sampled, Tolerance);
				if (Existing == INDEX_NONE)
				{
					DistinctColors.Add(Sampled);
					DistinctCounts.Add(1);
				}
				else
				{
					++DistinctCounts[Existing];
				}
				++SampledFaceCount;
			}
		}

		OutStats.PixelFaceCount = PixelFaceCount;
		OutStats.PixelFaceRatio = OutStats.TriangleCount > 0
			? static_cast<float>(PixelFaceCount) / static_cast<float>(OutStats.TriangleCount)
			: 0.f;
		OutStats.ColorCount = SampledFaceCount > 0 ? DistinctColors.Num() : -1;

		// 按面数从多到少输出颜色桶
		TArray<int32> Order;
		Order.Reserve(DistinctColors.Num());
		for (int32 Index = 0; Index < DistinctColors.Num(); ++Index)
		{
			Order.Add(Index);
		}
		Order.Sort([&DistinctCounts](int32 Left, int32 Right)
		{
			return DistinctCounts[Left] > DistinctCounts[Right];
		});

		for (const int32 Index : Order)
		{
			FNibsT08ColorBin Bin;
			Bin.Hex = ColorToHex(DistinctColors[Index]);
			Bin.LinearColor = FLinearColor::FromSRGBColor(DistinctColors[Index]);
			Bin.FaceCount = DistinctCounts[Index];
			Bin.FaceRatio = SampledFaceCount > 0
				? static_cast<float>(DistinctCounts[Index]) / static_cast<float>(SampledFaceCount)
				: 0.f;
			OutBins.Add(Bin);
		}
	}

	/** 网格描述来源的审计包装（静态网格走这里；骨骼网格网格描述无三角形 UV 时回退渲染数据） */
	bool AuditMeshDescription(
		const FMeshDescription& MeshDescription,
		const FPaletteSampler& Sampler,
		int32 LODIndex,
		const FNibsT08AuditOptions& Options,
		FNibsT08LODStats& OutStats,
		TArray<FNibsT08ColorBin>& OutBins)
	{
		FMeshDescriptionUVSource Source(MeshDescription);
		AuditUVSource(Source, Sampler, LODIndex, Options, OutStats, OutBins);
		OutStats.PolygonCount = MeshDescription.Polygons().Num();
		if (!Source.IsValid())
		{
			OutStats.TriangleCount = MeshDescription.Triangles().Num();
			OutStats.Failure = FString::Printf(TEXT("网格描述无三角形 UV（UV 元素通道 %d）"), MeshDescription.GetNumUVElementChannels());
			return false;
		}
		return true;
	}

	// ------------------------------------------------------------------
	// 材质槽信息
	// ------------------------------------------------------------------

	struct FSlotInfo
	{
		TArray<FString> SlotNames;
		int32 NonOpaqueSlotCount = 0;
		int32 TwoSidedSlotCount = 0;
		TArray<UTexture2D*> Textures;
	};

	void CollectSlotInfo(const TArray<UMaterialInterface*>& SlotMaterials, const TArray<FName>& SlotNameList, FSlotInfo& OutInfo)
	{
		for (const FName& SlotName : SlotNameList)
		{
			OutInfo.SlotNames.Add(SlotName.ToString());
		}

		for (UMaterialInterface* Material : SlotMaterials)
		{
			if (!Material)
			{
				continue;
			}

			if (Material->GetBlendMode() != BLEND_Opaque)
			{
				++OutInfo.NonOpaqueSlotCount;
			}
			if (Material->IsTwoSided())
			{
				++OutInfo.TwoSidedSlotCount;
			}

			TArray<UTexture*> UsedTextures;
			Material->GetUsedTextures(UsedTextures, EMaterialQualityLevel::High, /*bAllQualityLevels*/ true, GMaxRHIFeatureLevel, /*bAllFeatureLevels*/ true);
			// 实例材质可能只返回自身覆盖的贴图，补上父材质
			if (UMaterialInterface* BaseMaterial = Material->GetMaterial())
			{
				if (BaseMaterial != Material)
				{
					BaseMaterial->GetUsedTextures(UsedTextures, EMaterialQualityLevel::High, true, GMaxRHIFeatureLevel, true);
				}
			}

			const int32 BeforeCount = OutInfo.Textures.Num();
			for (UTexture* Texture : UsedTextures)
			{
				if (UTexture2D* Texture2D = Cast<UTexture2D>(Texture))
				{
					OutInfo.Textures.AddUnique(Texture2D);
				}
			}

			// 兜底：按资产依赖包扫描贴图（部分材质表达式不参与 GetUsedTextures）
			if (OutInfo.Textures.Num() == BeforeCount)
			{
				IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
				TArray<FName> Dependencies;
				AssetRegistry.GetDependencies(Material->GetOutermost()->GetFName(), Dependencies, UE::AssetRegistry::EDependencyCategory::Package);

				for (const FName& Dependency : Dependencies)
				{
					const FString PackageName = Dependency.ToString();
					const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *PackageName, *FPackageName::GetShortName(PackageName));
					if (UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *ObjectPath))
					{
						OutInfo.Textures.AddUnique(Texture);
					}
				}
			}
		}
	}

	/** 调色板贴图打分：名字像底色、sRGB、颜色数适中（不是 1x1 白图/照片细节图）得分高 */
	int32 PaletteTextureScore(UTexture2D* Texture)
	{
		if (!Texture)
		{
			return -1000;
		}

		int32 Score = 0;
		const FString Name = Texture->GetName().ToLower();

		static const TCHAR* PositiveKeys[] = { TEXT("pal"), TEXT("color"), TEXT("colour"), TEXT("diffuse"), TEXT("albedo"), TEXT("basecolor"), TEXT("_bc"), TEXT("tex") };
		static const TCHAR* NegativeKeys[] = { TEXT("normal"), TEXT("rough"), TEXT("metal"), TEXT("mask"), TEXT("orm"), TEXT("specular"), TEXT("opacity"), TEXT("emissive") };

		for (const TCHAR* Key : PositiveKeys)
		{
			if (Name.Contains(Key))
			{
				Score += 2;
				break;
			}
		}
		for (const TCHAR* Key : NegativeKeys)
		{
			if (Name.Contains(Key))
			{
				Score -= 3;
			}
		}

		Score += Texture->SRGB ? 2 : -2;

		FPaletteSampler Probe;
		if (!Probe.Init(Texture))
		{
			return Score - 1;
		}

		if (Probe.Width <= 1 || Probe.Height <= 1)
		{
			Score -= 5;
		}

		// 粗采样统计颜色数：调色板颜色少而稳定，照片/细节图颜色多
		const int32 Grid = 16;
		TSet<uint32> DistinctColors;
		for (int32 Y = 0; Y < Grid; ++Y)
		{
			for (int32 X = 0; X < Grid; ++X)
			{
				const FVector2f UV(
					(static_cast<float>(X) + 0.5f) / static_cast<float>(Grid),
					(static_cast<float>(Y) + 0.5f) / static_cast<float>(Grid));
				DistinctColors.Add(Probe.SampleUV(UV).ToPackedARGB());
			}
		}
		Probe.Shutdown();

		const int32 ColorCount = DistinctColors.Num();
		if (ColorCount <= 1)
		{
			Score -= 5;
		}
		else if (ColorCount <= 8)
		{
			Score += 3;
		}
		else if (ColorCount <= 64)
		{
			Score += 2;
		}
		else if (ColorCount <= 256)
		{
			Score += 1;
		}
		else
		{
			Score -= 2;
		}

		return Score;
	}

	bool PickPalette(
		const FNibsT08AuditOptions& Options,
		const TArray<UTexture2D*>& Candidates,
		FPaletteSampler& OutSampler,
		FString& OutPaletteName)
	{
		TArray<UTexture2D*> TryList;
		if (Options.PaletteTextureOverride)
		{
			TryList.Add(Options.PaletteTextureOverride);
		}

		TArray<UTexture2D*> SortedCandidates;
		for (UTexture2D* Candidate : Candidates)
		{
			if (Candidate && !SortedCandidates.Contains(Candidate))
			{
				SortedCandidates.Add(Candidate);
			}
		}

		TArray<TPair<int32, UTexture2D*>> Scored;
		Scored.Reserve(SortedCandidates.Num());
		for (UTexture2D* Candidate : SortedCandidates)
		{
			Scored.Emplace(PaletteTextureScore(Candidate), Candidate);
		}
		Scored.Sort([](const TPair<int32, UTexture2D*>& Left, const TPair<int32, UTexture2D*>& Right)
		{
			return Left.Key > Right.Key;
		});
		for (const TPair<int32, UTexture2D*>& Entry : Scored)
		{
			TryList.AddUnique(Entry.Value);
		}

		for (UTexture2D* Candidate : TryList)
		{
			if (Candidate && OutSampler.Init(Candidate))
			{
				OutPaletteName = Candidate->GetName();
				return true;
			}
		}

		OutPaletteName = TEXT("None");
		return false;
	}

	FString VerdictFromRatio(float Ratio, const FNibsT08AuditOptions& Options, bool bHasUV)
	{
		if (!bHasUV)
		{
			return TEXT("NoUV");
		}
		if (Ratio >= Options.PixelUVRatioThreshold)
		{
			return TEXT("PixelUV");
		}
		if (Ratio >= 0.2f)
		{
			return TEXT("Mixed");
		}
		return TEXT("Normal");
	}

	// ------------------------------------------------------------------
	// 单资产审计
	// ------------------------------------------------------------------

	void FinishRow(FNibsT08AuditRow& Row, const FNibsT08AuditOptions& Options, bool bSamplerValid)
	{
		FString Summary;
		FString Notes;
		for (const FNibsT08LODStats& LOD : Row.LODs)
		{
			if (!Summary.IsEmpty())
			{
				Summary += TEXT(" | ");
			}
			Summary += FString::Printf(
				TEXT("LOD%d[tris=%d,pixel=%.1f%%,colors=%d]"),
				LOD.LODIndex,
				LOD.TriangleCount,
				LOD.PixelFaceRatio * 100.f,
				LOD.ColorCount);

			if (!LOD.Failure.IsEmpty())
			{
				if (!Notes.IsEmpty())
				{
					Notes += TEXT("; ");
				}
				Notes += FString::Printf(TEXT("LOD%d: %s"), LOD.LODIndex, *LOD.Failure);
			}
		}
		Row.LODSummary = Summary;

		if (!bSamplerValid)
		{
			if (!Notes.IsEmpty())
			{
				Notes += TEXT("; ");
			}
			Notes += TEXT("未找到可用调色板贴图，颜色数未统计");
		}
		if (Row.NonOpaqueSlotCount > 0)
		{
			if (!Notes.IsEmpty())
			{
				Notes += TEXT("; ");
			}
			Notes += FString::Printf(TEXT("非 Opaque 槽 %d 个（T-08.3 需沿用语义）"), Row.NonOpaqueSlotCount);
		}
		if (Row.TwoSidedSlotCount > 0)
		{
			if (!Notes.IsEmpty())
			{
				Notes += TEXT("; ");
			}
			Notes += FString::Printf(TEXT("双面槽 %d 个"), Row.TwoSidedSlotCount);
		}
		Row.Notes = Notes;

		const bool bHasUV = Row.UVChannelCount > 0;
		Row.Verdict = VerdictFromRatio(Row.PixelFaceRatio, Options, bHasUV);
	}

	void AuditSkeletalMesh(USkeletalMesh* Mesh, const FNibsT08AuditOptions& Options, FNibsT08AuditRow& Row)
	{
		Row.AssetType = TEXT("SkeletalMesh");
		Row.LODCount = Mesh->GetLODNum();
		Row.MorphTargetCount = Mesh->GetMorphTargets().Num();

		const TArray<FSkeletalMaterial>& Materials = Mesh->GetMaterials();
		TArray<UMaterialInterface*> SlotMaterials;
		TArray<FName> SlotNames;
		for (const FSkeletalMaterial& Material : Materials)
		{
			SlotMaterials.Add(Material.MaterialInterface.Get());
			SlotNames.Add(Material.MaterialSlotName);
		}

		FSlotInfo SlotInfo;
		CollectSlotInfo(SlotMaterials, SlotNames, SlotInfo);
		Row.MaterialSlotCount = SlotInfo.SlotNames.Num();
		Row.SlotNames = JoinNames(SlotInfo.SlotNames);
		Row.NonOpaqueSlotCount = SlotInfo.NonOpaqueSlotCount;
		Row.TwoSidedSlotCount = SlotInfo.TwoSidedSlotCount;
		Row.PaletteCandidates = JoinTextures(SlotInfo.Textures);

		FPaletteSampler Sampler;
		FString PaletteName;
		const bool bSamplerValid = PickPalette(Options, SlotInfo.Textures, Sampler, PaletteName);
		Row.PaletteUsed = PaletteName;

		FString RenderDataNote;
		for (int32 LODIndex = 0; LODIndex < Row.LODCount; ++LODIndex)
		{
			FNibsT08LODStats Stats;
			TArray<FNibsT08ColorBin> Bins;

			FMeshDescription MeshDescription;
			if (Mesh->HasMeshDescription(LODIndex) && Mesh->CloneMeshDescription(LODIndex, MeshDescription))
			{
				if (!AuditMeshDescription(MeshDescription, Sampler, LODIndex, Options, Stats, Bins))
				{
					// 网格描述没有三角形 UV：回退到渲染数据的顶点缓冲
					FSkeletalRenderUVSource RenderSource;
					if (RenderSource.Init(Mesh, LODIndex))
					{
						Stats = FNibsT08LODStats();
						Bins.Reset();
						AuditUVSource(RenderSource, Sampler, LODIndex, Options, Stats, Bins);
						RenderDataNote += FString::Printf(TEXT("LOD%d UV 取自渲染数据; "), LODIndex);
					}
				}
			}
			else
			{
				FSkeletalRenderUVSource RenderSource;
				if (RenderSource.Init(Mesh, LODIndex))
				{
					AuditUVSource(RenderSource, Sampler, LODIndex, Options, Stats, Bins);
					RenderDataNote += FString::Printf(TEXT("LOD%d 无网格描述，UV 取自渲染数据; "), LODIndex);
				}
				else
				{
					Stats.LODIndex = LODIndex;
					Stats.Failure = TEXT("无网格描述且无渲染数据");
				}
			}

			if (LODIndex == 0)
			{
				Row.UVChannelCount = MeshDescription.GetNumUVElementChannels();
				if (const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering())
				{
					if (RenderData->LODRenderData.IsValidIndex(0))
					{
						Row.UVChannelCount = FMath::Max<int32>(Row.UVChannelCount, static_cast<int32>(RenderData->LODRenderData[0].GetNumTexCoords()));
					}
				}
				Row.PixelFaceRatio = Stats.PixelFaceRatio;
				Row.ColorCount = Stats.ColorCount;
				Row.Colors = Bins;
			}
			Row.LODs.Add(Stats);
		}

		FinishRow(Row, Options, bSamplerValid);
		if (!RenderDataNote.IsEmpty())
		{
			Row.Notes = RenderDataNote + Row.Notes;
		}
		Sampler.Shutdown();
	}

	void AuditStaticMesh(UStaticMesh* Mesh, const FNibsT08AuditOptions& Options, FNibsT08AuditRow& Row)
	{
		Row.AssetType = TEXT("StaticMesh");
		Row.LODCount = Mesh->GetNumLODs();

		const TArray<FStaticMaterial>& Materials = Mesh->GetStaticMaterials();
		TArray<UMaterialInterface*> SlotMaterials;
		TArray<FName> SlotNames;
		for (const FStaticMaterial& Material : Materials)
		{
			SlotMaterials.Add(Material.MaterialInterface.Get());
			SlotNames.Add(Material.MaterialSlotName);
		}

		FSlotInfo SlotInfo;
		CollectSlotInfo(SlotMaterials, SlotNames, SlotInfo);
		Row.MaterialSlotCount = SlotInfo.SlotNames.Num();
		Row.SlotNames = JoinNames(SlotInfo.SlotNames);
		Row.NonOpaqueSlotCount = SlotInfo.NonOpaqueSlotCount;
		Row.TwoSidedSlotCount = SlotInfo.TwoSidedSlotCount;
		Row.PaletteCandidates = JoinTextures(SlotInfo.Textures);

		FPaletteSampler Sampler;
		FString PaletteName;
		const bool bSamplerValid = PickPalette(Options, SlotInfo.Textures, Sampler, PaletteName);
		Row.PaletteUsed = PaletteName;

		for (int32 LODIndex = 0; LODIndex < Row.LODCount; ++LODIndex)
		{
			FNibsT08LODStats Stats;
			TArray<FNibsT08ColorBin> Bins;

			const FMeshDescription* MeshDescription = Mesh->GetMeshDescription(LODIndex);
			if (!MeshDescription)
			{
				Stats.LODIndex = LODIndex;
				Stats.Failure = TEXT("该 LOD 无网格描述");
			}
			else
			{
				AuditMeshDescription(*MeshDescription, Sampler, LODIndex, Options, Stats, Bins);
			}

			if (LODIndex == 0)
			{
				Row.UVChannelCount = Mesh->GetNumUVChannels(0);
				Row.PixelFaceRatio = Stats.PixelFaceRatio;
				Row.ColorCount = Stats.ColorCount;
				Row.Colors = Bins;
			}
			Row.LODs.Add(Stats);
		}

		FinishRow(Row, Options, bSamplerValid);
		Sampler.Shutdown();
	}

	void AuditObject(UObject* Asset, const FNibsT08AuditOptions& Options, TArray<FNibsT08AuditRow>& OutRows)
	{
		if (!Asset)
		{
			return;
		}

		FNibsT08AuditRow Row;
		Row.AssetPath = Asset->GetPathName();

		if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Asset))
		{
			AuditSkeletalMesh(SkeletalMesh, Options, Row);
		}
		else if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Asset))
		{
			AuditStaticMesh(StaticMesh, Options, Row);
		}
		else
		{
			return;
		}

		OutRows.Add(Row);
	}

	// ------------------------------------------------------------------
	// CSV
	// ------------------------------------------------------------------

	bool WriteCsvs(const FNibsT08AuditOptions& Options, const TArray<FNibsT08AuditRow>& Rows, FString& OutCsvPath)
	{
		const FString OutputDir = ResolveOutputDir(Options);
		IFileManager::Get().MakeDirectory(*OutputDir, true);

		const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
		const FString RowCsvPath = FPaths::Combine(OutputDir, FString::Printf(TEXT("T08_Audit_%s.csv"), *Stamp));
		const FString ColorCsvPath = FPaths::Combine(OutputDir, FString::Printf(TEXT("T08_Audit_%s_colors.csv"), *Stamp));

		TArray<FString> Lines;
		Lines.Add(TEXT("AssetPath,AssetType,LODCount,UVChannels,Slots,SlotNames,NonOpaqueSlots,TwoSidedSlots,MorphTargets,TrianglesLOD0,PixelFaceRatioLOD0,ColorCountLOD0,PaletteUsed,PaletteCandidates,Verdict,LODSummary,Notes"));

		for (const FNibsT08AuditRow& Row : Rows)
		{
			const int32 TrianglesLOD0 = Row.LODs.Num() > 0 ? Row.LODs[0].TriangleCount : 0;
			Lines.Add(FString::Printf(
				TEXT("%s,%s,%d,%d,%d,%s,%d,%d,%d,%d,%.4f,%d,%s,%s,%s,%s,%s"),
				*CsvQuote(Row.AssetPath),
				*CsvQuote(Row.AssetType),
				Row.LODCount,
				Row.UVChannelCount,
				Row.MaterialSlotCount,
				*CsvQuote(Row.SlotNames),
				Row.NonOpaqueSlotCount,
				Row.TwoSidedSlotCount,
				Row.MorphTargetCount,
				TrianglesLOD0,
				Row.PixelFaceRatio,
				Row.ColorCount,
				*CsvQuote(Row.PaletteUsed),
				*CsvQuote(Row.PaletteCandidates),
				*CsvQuote(Row.Verdict),
				*CsvQuote(Row.LODSummary),
				*CsvQuote(Row.Notes)));
		}

		if (!FFileHelper::SaveStringArrayToFile(Lines, *RowCsvPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogNibsT08, Error, TEXT("[NibsT08] 写入审计 CSV 失败：%s"), *RowCsvPath);
			return false;
		}

		TArray<FString> ColorLines;
		ColorLines.Add(TEXT("AssetPath,LOD,Hex,LinearR,LinearG,LinearB,FaceCount,FaceRatio"));
		for (const FNibsT08AuditRow& Row : Rows)
		{
			if (Row.Colors.Num() == 0)
			{
				continue;
			}
			for (const FNibsT08ColorBin& Bin : Row.Colors)
			{
				ColorLines.Add(FString::Printf(
					TEXT("%s,0,%s,%.5f,%.5f,%.5f,%d,%.4f"),
					*CsvQuote(Row.AssetPath),
					*Bin.Hex,
					Bin.LinearColor.R,
					Bin.LinearColor.G,
					Bin.LinearColor.B,
					Bin.FaceCount,
					Bin.FaceRatio));
			}
		}
		FFileHelper::SaveStringArrayToFile(ColorLines, *ColorCsvPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

		OutCsvPath = RowCsvPath;
		return true;
	}

	void FinalizeResult(FNibsT08AuditResult& OutResult, const FNibsT08AuditOptions& Options)
	{
		OutResult.AssetCount = OutResult.Rows.Num();
		OutResult.PixelUVMeshCount = 0;
		for (const FNibsT08AuditRow& Row : OutResult.Rows)
		{
			if (Row.Verdict == TEXT("PixelUV"))
			{
				++OutResult.PixelUVMeshCount;
			}
		}

		FString CsvPath;
		const bool bCsvOk = !Options.bWriteCsv || WriteCsvs(Options, OutResult.Rows, CsvPath);
		OutResult.CsvPath = CsvPath;

		FString CsvText = TEXT("未写 CSV");
		if (bCsvOk && !CsvPath.IsEmpty())
		{
			CsvText = FString::Printf(TEXT("CSV：%s"), *CsvPath);
		}

		OutResult.Message = FString::Printf(
			TEXT("T-08.1 审计完成：资产 %d 个，判定像素 UV %d 个。%s"),
			OutResult.AssetCount,
			OutResult.PixelUVMeshCount,
			*CsvText);

		UE_LOG(LogNibsT08, Log, TEXT("[NibsT08] %s"), *OutResult.Message);
	}
}

// ----------------------------------------------------------------------
// 对外入口
// ----------------------------------------------------------------------

bool UNibsT08AuditLibrary::AuditAssetPaths(const TArray<FString>& AssetPaths, const FNibsT08AuditOptions& Options, FNibsT08AuditResult& OutResult)
{
	OutResult = FNibsT08AuditResult();
	TArray<UObject*> Assets;
	for (const FString& Path : AssetPaths)
	{
		if (Path.IsEmpty())
		{
			continue;
		}
		if (UObject* Asset = LoadObject<UObject>(nullptr, *Path))
		{
			Assets.Add(Asset);
		}
		else
		{
			UE_LOG(LogNibsT08, Warning, TEXT("[NibsT08] 无法加载资产：%s"), *Path);
		}
	}

	return AuditAssets(Assets, Options, OutResult);
}

bool UNibsT08AuditLibrary::AuditAssets(const TArray<UObject*>& Assets, const FNibsT08AuditOptions& Options, FNibsT08AuditResult& OutResult)
{
	OutResult = FNibsT08AuditResult();

	TArray<UObject*> Meshes;
	for (UObject* Asset : Assets)
	{
		if (Cast<USkeletalMesh>(Asset) || Cast<UStaticMesh>(Asset))
		{
			Meshes.AddUnique(Asset);
		}
	}
	Meshes.Sort([](const UObject& Left, const UObject& Right)
	{
		return Left.GetPathName() < Right.GetPathName();
	});

	for (UObject* Mesh : Meshes)
	{
		AuditObject(Mesh, Options, OutResult.Rows);
	}

	FinalizeResult(OutResult, Options);
	return OutResult.AssetCount > 0;
}

bool UNibsT08AuditLibrary::AuditContentPath(const FString& RootPath, const FNibsT08AuditOptions& Options, FNibsT08AuditResult& OutResult)
{
	OutResult = FNibsT08AuditResult();
	if (RootPath.IsEmpty())
	{
		OutResult.Message = TEXT("审计目录为空");
		return false;
	}

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	FARFilter Filter;
	Filter.bRecursivePaths = true;
	Filter.PackagePaths.Add(FName(*RootPath));
	Filter.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());
	Filter.ClassPaths.Add(UStaticMesh::StaticClass()->GetClassPathName());

	TArray<FAssetData> AssetDataList;
	AssetRegistry.GetAssets(Filter, AssetDataList);

	TArray<UObject*> Assets;
	Assets.Reserve(AssetDataList.Num());
	for (const FAssetData& AssetData : AssetDataList)
	{
		if (UObject* Asset = AssetData.GetAsset())
		{
			Assets.Add(Asset);
		}
	}

	return AuditAssets(Assets, Options, OutResult);
}

bool UNibsT08AuditLibrary::AuditSelectedAssets(const FNibsT08AuditOptions& Options, FNibsT08AuditResult& OutResult)
{
	OutResult = FNibsT08AuditResult();

	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	TArray<FAssetData> SelectedAssets;
	ContentBrowserModule.Get().GetSelectedAssets(SelectedAssets);

	TArray<UObject*> Assets;
	Assets.Reserve(SelectedAssets.Num());
	for (const FAssetData& AssetData : SelectedAssets)
	{
		if (UObject* Asset = AssetData.GetAsset())
		{
			Assets.Add(Asset);
		}
	}

	if (Assets.Num() == 0)
	{
		OutResult.Message = TEXT("内容浏览器没有选中资产");
		UE_LOG(LogNibsT08, Warning, TEXT("[NibsT08] %s"), *OutResult.Message);
		return false;
	}

	return AuditAssets(Assets, Options, OutResult);
}

void UNibsT08AuditLibrary::OpenAuditOutputDir()
{
	const FString OutputDir = GetAuditOutputDir();
	IFileManager::Get().MakeDirectory(*OutputDir, true);
	FPlatformProcess::ExploreFolder(*OutputDir);
}

FString UNibsT08AuditLibrary::GetAuditOutputDir()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NibsT08"));
}
