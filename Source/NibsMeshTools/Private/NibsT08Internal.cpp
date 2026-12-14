#include "NibsT08Internal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureDefines.h"
#include "Math/Float16.h"
#include "Materials/MaterialInterface.h"
#include "MeshAttributes.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "Rendering/MultiSizeIndexContainer.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "RHIFeatureLevel.h"
#include "StaticMeshAttributes.h"

namespace NibsT08
{
	// ------------------------------------------------------------------
	// 文本与颜色工具
	// ------------------------------------------------------------------

	FString CsvQuote(const FString& In)
	{
		return FString::Printf(TEXT("\"%s\""), *In.Replace(TEXT("\""), TEXT("\"\"")));
	}

	FString ColorToHex(const FColor& Color)
	{
		return FString::Printf(TEXT("#%02X%02X%02X"), Color.R, Color.G, Color.B);
	}

	FString NormalizeHex(const FString& In)
	{
		FString Hex = In.TrimStartAndEnd();
		Hex.RemoveFromStart(TEXT("#"));
		Hex.RemoveFromStart(TEXT("0x"));
		Hex.RemoveFromStart(TEXT("0X"));

		if (Hex.Len() == 3)
		{
			FString Expanded;
			Expanded.Reserve(6);
			for (const TCHAR Ch : Hex)
			{
				Expanded.AppendChar(Ch);
				Expanded.AppendChar(Ch);
			}
			Hex = Expanded;
		}

		Hex.ToUpperInline();
		if (Hex.Len() != 6)
		{
			return FString();
		}
		for (const TCHAR Ch : Hex)
		{
			if (!FChar::IsHexDigit(Ch))
			{
				return FString();
			}
		}
		return FString::Printf(TEXT("#%s"), *Hex);
	}

	FColor HexToColor(const FString& NormalizedHex)
	{
		if (NormalizedHex.Len() != 7)
		{
			return FColor(0, 0, 0, 255);
		}
		const int32 R = static_cast<int32>(FParse::HexNumber(*NormalizedHex.Mid(1, 2)));
		const int32 G = static_cast<int32>(FParse::HexNumber(*NormalizedHex.Mid(3, 2)));
		const int32 B = static_cast<int32>(FParse::HexNumber(*NormalizedHex.Mid(5, 2)));
		return FColor(static_cast<uint8>(R), static_cast<uint8>(G), static_cast<uint8>(B), 255);
	}

	FLinearColor HexToLinearColor(const FString& NormalizedHex)
	{
		return FLinearColor::FromSRGBColor(HexToColor(NormalizedHex));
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
	// 调色板采样
	// ------------------------------------------------------------------

	bool FPaletteSampler::Init(UTexture2D* InTexture)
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

	void FPaletteSampler::Shutdown()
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

	bool FPaletteSampler::IsValid() const
	{
		return bLocked && Data != nullptr && Width > 0 && Height > 0;
	}

	FColor FPaletteSampler::SampleUV(const FVector2f& UV) const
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
	// UV 来源
	// ------------------------------------------------------------------

	FMeshDescriptionUVSource::FMeshDescriptionUVSource(const FMeshDescription& InMesh)
		: Mesh(InMesh)
	{
		if (Mesh.GetNumUVElementChannels() <= 0)
		{
			return;
		}

		// UV 在网格描述里是「顶点实例」属性（MeshAttribute::VertexInstance::TextureCoordinate），
		// 骨骼网格的网格描述没有静态网格那套三角形 UV 索引，所以这里按 vertex instance 直接取，
		// 静态网格与骨骼网格都适用。
		const FStaticMeshConstAttributes Attributes(Mesh);
		if (!Attributes.GetVertexInstanceUVs().IsValid() || Attributes.GetVertexInstanceUVs().GetNumChannels() <= 0)
		{
			return;
		}

		for (const FTriangleID TriangleID : Mesh.Triangles().GetElementIDs())
		{
			TriangleIDs.Add(TriangleID);
		}
		bValid = TriangleIDs.Num() > 0;
	}

	bool FMeshDescriptionUVSource::GetTriangleUVs(int32 TriangleIndex, FVector2f (&OutUVs)[3]) const
	{
		if (!TriangleIDs.IsValidIndex(TriangleIndex))
		{
			return false;
		}

		const TArrayView<const FVertexInstanceID> Instances = Mesh.GetTriangleVertexInstances(TriangleIDs[TriangleIndex]);
		if (Instances.Num() < 3)
		{
			return false;
		}

		const FStaticMeshConstAttributes Attributes(Mesh);
		const TVertexInstanceAttributesConstRef<FVector2f> VertexInstanceUVs = Attributes.GetVertexInstanceUVs();
		if (!VertexInstanceUVs.IsValid())
		{
			return false;
		}

		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			OutUVs[Corner] = VertexInstanceUVs.Get(Instances[Corner], 0);
		}
		return true;
	}

	bool FSkeletalRenderUVSource::Init(const USkeletalMesh* InMesh, int32 LODIndex)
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

	bool FSkeletalRenderUVSource::GetTriangleUVs(int32 TriangleIndex, FVector2f (&OutUVs)[3]) const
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

	// ------------------------------------------------------------------
	// 材质槽信息
	// ------------------------------------------------------------------

	void CollectSlotInfo(const TArray<UMaterialInterface*>& SlotMaterials, const TArray<FName>& SlotNameList, FSlotInfo& OutInfo)
	{
		for (const FName& SlotName : SlotNameList)
		{
			OutInfo.SlotNames.Add(SlotName.ToString());
		}

		for (UMaterialInterface* Material : SlotMaterials)
		{
			OutInfo.Materials.Add(Material);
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
}

