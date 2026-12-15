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
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "RHIFeatureLevel.h"
#include "StaticMeshAttributes.h"

DEFINE_LOG_CATEGORY_STATIC(LogNibsT08Internal, Log, All);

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

	FLinearColor FPaletteSampler::SampleUVBilinear(const FVector2f& UV) const
	{
		if (!IsValid())
		{
			return FLinearColor(1.f, 0.f, 1.f, 1.f);
		}

		const float FX = UV.X * static_cast<float>(Width) - 0.5f;
		const float FY = UV.Y * static_cast<float>(Height) - 0.5f;
		const int32 X0 = FMath::FloorToInt(FX);
		const int32 Y0 = FMath::FloorToInt(FY);
		const float TX = FX - static_cast<float>(X0);
		const float TY = FY - static_cast<float>(Y0);

		const auto Fetch = [this](int32 X, int32 Y)
		{
			X = FMath::Clamp(X, 0, Width - 1);
			Y = FMath::Clamp(Y, 0, Height - 1);
			return FLinearColor(SampleUV(FVector2f(
				(static_cast<float>(X) + 0.5f) / static_cast<float>(Width),
				(static_cast<float>(Y) + 0.5f) / static_cast<float>(Height))));
		};

		const FLinearColor C00 = Fetch(X0, Y0);
		const FLinearColor C10 = Fetch(X0 + 1, Y0);
		const FLinearColor C01 = Fetch(X0, Y0 + 1);
		const FLinearColor C11 = Fetch(X0 + 1, Y0 + 1);
		const FLinearColor Top = C00 + (C10 - C00) * TX;
		const FLinearColor Bottom = C01 + (C11 - C01) * TX;
		return Top + (Bottom - Top) * TY;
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

	// ------------------------------------------------------------------
	// 切线回填
	// ------------------------------------------------------------------

	float RestoreImportedTangents(USkeletalMesh* Mesh, int32 LodIndex, FMeshDescription& MeshDescription)
	{
		FStaticMeshAttributes Attributes(MeshDescription);
		if (!Attributes.GetVertexInstanceNormals().IsValid() || !Attributes.GetVertexInstanceTangents().IsValid())
		{
			Attributes.Register();
		}

		auto Positions = Attributes.GetVertexPositions();
		auto Normals = Attributes.GetVertexInstanceNormals();
		auto Tangents = Attributes.GetVertexInstanceTangents();
		auto BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
		auto UVs = Attributes.GetVertexInstanceUVs();
		if (!Normals.IsValid() || !Tangents.IsValid())
		{
			return 0.f;
		}

		// 1) 先看网格描述自带的法线是否完整。
		//    导入时写入网格描述的角点法线就是原始平滑法线（渐变来源），
		//    用另一套顶点去「回填」只会覆盖掉它们，反而把渐变弄坏。
		int32 Total = 0;
		int32 ZeroNormal = 0;
		for (const FVertexInstanceID InstanceID : MeshDescription.VertexInstances().GetElementIDs())
		{
			++Total;
			if (Normals.Get(InstanceID).IsNearlyZero())
			{
				++ZeroNormal;
			}
		}
		if (Total == 0)
		{
			return 0.f;
		}

		auto RunSelfCheck = [&]()
		{
			int32 FlatCorners = 0;
			int32 ComparedCorners = 0;
			int32 EmptyCorners = 0;
			double SumDeviation = 0.0;
			for (const FTriangleID TriangleID : MeshDescription.Triangles().GetElementIDs())
			{
				const TArrayView<const FVertexInstanceID> Instances = MeshDescription.GetTriangleVertexInstances(TriangleID);
				if (Instances.Num() < 3)
				{
					continue;
				}
				const FVector3f P0 = Positions[MeshDescription.GetVertexInstanceVertex(Instances[0])];
				const FVector3f P1 = Positions[MeshDescription.GetVertexInstanceVertex(Instances[1])];
				const FVector3f P2 = Positions[MeshDescription.GetVertexInstanceVertex(Instances[2])];
				const FVector3f FaceNormal = FVector3f::CrossProduct(P1 - P0, P2 - P0).GetSafeNormal();
				if (FaceNormal.IsNearlyZero())
				{
					continue;
				}
				for (const FVertexInstanceID Instance : Instances)
				{
					++ComparedCorners;
					const FVector3f CornerNormal = Normals.Get(Instance);
					if (CornerNormal.IsNearlyZero())
					{
						++EmptyCorners;
						continue;
					}
					// 导入数据的法线朝向与面绕序可能相反，取绝对值判断是否与面法线重合（硬边）
					const float AbsDot = FMath::Abs(FVector3f::DotProduct(CornerNormal.GetSafeNormal(), FaceNormal));
					SumDeviation += FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(AbsDot, 0.f, 1.f)));
					if (AbsDot > 0.99985f)
					{
						++FlatCorners;
					}
				}
			}
			if (ComparedCorners > 0)
			{
				UE_LOG(LogNibsT08Internal, Log,
					TEXT("[NibsT08] LOD%d 法线自检：面片硬边角点 %d/%d (%.1f%%)，空法线 %d，与面法线平均夹角 %.1f°（越小越接近平滑渐变）"),
					LodIndex, FlatCorners, ComparedCorners,
					100.f * static_cast<float>(FlatCorners) / static_cast<float>(ComparedCorners),
					EmptyCorners, static_cast<float>(SumDeviation / ComparedCorners));
			}
		};

		if (ZeroNormal == 0)
		{
			UE_LOG(LogNibsT08Internal, Log,
				TEXT("[NibsT08] LOD%d 保留网格描述原法线 %d/%d（未覆盖，平滑渐变保持原样）"),
				LodIndex, Total, Total);
			RunSelfCheck();
			return 1.f;
		}

		// 2) 只有缺失（零向量）法线才需要回填：从原始 LOD 顶点按最近位置容错匹配，仅补空位
		const FSkeletalMeshModel* ImportedModel = Mesh ? Mesh->GetImportedModel() : nullptr;
		if (!ImportedModel || !ImportedModel->LODModels.IsValidIndex(LodIndex))
		{
			RunSelfCheck();
			return static_cast<float>(Total - ZeroNormal) / static_cast<float>(Total);
		}
		TArray<FSoftSkinVertex> OriginalVerts;
		ImportedModel->LODModels[LodIndex].GetVertices(OriginalVerts);
		if (OriginalVerts.Num() == 0)
		{
			RunSelfCheck();
			return static_cast<float>(Total - ZeroNormal) / static_cast<float>(Total);
		}

		// 位置键给一个宽松的网格索引：同键内取最近的实际位置，容忍小数点后的量化误差
		TMap<FString, TArray<int32>> CoarseLookup;
		CoarseLookup.Reserve(OriginalVerts.Num());
		auto MakeCoarseKey = [](const FVector3f& Position)
		{
			return FString::Printf(TEXT("%d_%d_%d"),
				FMath::RoundToInt(Position.X * 10.f),
				FMath::RoundToInt(Position.Y * 10.f),
				FMath::RoundToInt(Position.Z * 10.f));
		};
		for (int32 Index = 0; Index < OriginalVerts.Num(); ++Index)
		{
			CoarseLookup.FindOrAdd(MakeCoarseKey(FVector3f(OriginalVerts[Index].Position))).Add(Index);
		}

		int32 Filled = 0;
		int32 StillEmpty = 0;
		for (const FVertexInstanceID InstanceID : MeshDescription.VertexInstances().GetElementIDs())
		{
			if (!Normals.Get(InstanceID).IsNearlyZero())
			{
				continue;
			}
			const FVertexID VertexID = MeshDescription.GetVertexInstanceVertex(InstanceID);
			if (!MeshDescription.IsVertexValid(VertexID))
			{
				++StillEmpty;
				continue;
			}
			const FVector3f Position = Positions[VertexID];
			const TArray<int32>* Candidates = CoarseLookup.Find(MakeCoarseKey(Position));
			int32 BestIndex = INDEX_NONE;
			if (Candidates)
			{
				float BestDistance = MAX_flt;
				for (const int32 Candidate : *Candidates)
				{
					const float Distance = FVector3f::DistSquared(Position, FVector3f(OriginalVerts[Candidate].Position));
					if (Distance < BestDistance)
					{
						BestDistance = Distance;
						BestIndex = Candidate;
					}
				}
			}
			if (BestIndex == INDEX_NONE)
			{
				++StillEmpty;
				continue;
			}
			const FSoftSkinVertex& Source = OriginalVerts[BestIndex];
			const FVector3f Normal = FVector3f(Source.TangentZ.X, Source.TangentZ.Y, Source.TangentZ.Z).GetSafeNormal();
			const FVector3f TangentX = Source.TangentX.GetSafeNormal();
			if (Normal.IsNearlyZero() || TangentX.IsNearlyZero())
			{
				++StillEmpty;
				continue;
			}
			Normals.Set(InstanceID, Normal);
			Tangents.Set(InstanceID, TangentX);
			if (BinormalSigns.IsValid())
			{
				const float Sign = FVector3f::DotProduct(FVector3f::CrossProduct(Normal, TangentX), Source.TangentY) < 0.f ? -1.f : 1.f;
				BinormalSigns.Set(InstanceID, Sign);
			}
			++Filled;
		}

		UE_LOG(LogNibsT08Internal, Log,
			TEXT("[NibsT08] LOD%d 仅回填空法线 %d/%d（原有法线保留，仍为空 %d，原始顶点 %d）"),
			LodIndex, Filled, Total, StillEmpty, OriginalVerts.Num());
		RunSelfCheck();
		return static_cast<float>(Total - StillEmpty) / static_cast<float>(Total);
	}
}

