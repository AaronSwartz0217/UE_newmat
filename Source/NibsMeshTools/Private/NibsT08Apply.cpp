#include "NibsT08Apply.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IContentBrowserSingleton.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "JsonObjectConverter.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NibsT08ColorTable.h"
#include "NibsT08Internal.h"
#include "NibsT08Material.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SkinnedAssetCompiler.h"
#include "StaticMeshAttributes.h"

DEFINE_LOG_CATEGORY_STATIC(LogNibsT08Apply, Log, All);

using namespace NibsT08;

namespace
{
	const TCHAR* FlatInstancePrefix = TEXT("MI_Flat_");

	FString GetApplyReportDirInternal()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NibsT08"), TEXT("ApplyReports"));
	}

	FString ResolveOutputDir(const FNibsT08ApplyOptions& Options)
	{
		return Options.OutputDirOverride.IsEmpty() ? GetApplyReportDirInternal() : Options.OutputDirOverride;
	}

	FString NormalizeRoot(const FString& In)
	{
		FString Root = In.TrimStartAndEnd();
		while (Root.EndsWith(TEXT("/")))
		{
			Root.RemoveFromEnd(TEXT("/"));
		}
		return Root;
	}

	bool IsUnderRoot(const FString& Path, const FString& Root)
	{
		return !Root.IsEmpty()
			&& (Path.Equals(Root, ESearchCase::IgnoreCase) || Path.StartsWith(Root + TEXT("/"), ESearchCase::IgnoreCase));
	}

	bool IsUnderAnyRoot(const FString& Path, const TArray<FString>& Roots)
	{
		for (const FString& Root : Roots)
		{
			if (IsUnderRoot(Path, Root))
			{
				return true;
			}
		}
		return false;
	}

	FString SanitizeSlotName(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (const TCHAR Ch : In)
		{
			Out.AppendChar(FChar::IsWhitespace(Ch) ? TEXT('_') : Ch);
		}
		return Out;
	}

	/** 原槽语义：混合模式 + 双面（与 T-08.3 预演一致的分组键） */
	FString BuildSemanticLabel(const UMaterialInterface* Material)
	{
		if (!Material)
		{
			return TEXT("Unknown");
		}

		FString Label;
		switch (Material->GetBlendMode())
		{
		case BLEND_Opaque:
			Label = TEXT("Opaque");
			break;
		case BLEND_Masked:
			Label = TEXT("Masked");
			break;
		case BLEND_Translucent:
			Label = TEXT("Translucent");
			break;
		case BLEND_Additive:
			Label = TEXT("Additive");
			break;
		case BLEND_Modulate:
			Label = TEXT("Modulate");
			break;
		case BLEND_AlphaComposite:
			Label = TEXT("AlphaComposite");
			break;
		case BLEND_AlphaHoldout:
			Label = TEXT("AlphaHoldout");
			break;
		default:
			Label = TEXT("Other");
			break;
		}

		if (Material->IsTwoSided())
		{
			Label += TEXT("_TwoSided");
		}
		return Label;
	}

	/** 语义 ->（混合模式, 双面），用于推导父材质变体与 MI 名称 */
	void ParseSemantic(const FString& Semantic, FString& OutBlend, bool& bOutTwoSided)
	{
		FString Blend = Semantic.TrimStartAndEnd();
		bOutTwoSided = Blend.RemoveFromEnd(TEXT("_TwoSided"));
		if (Blend.IsEmpty() || Blend.Equals(TEXT("Unknown"), ESearchCase::IgnoreCase))
		{
			Blend = TEXT("Opaque");
		}
		OutBlend = Blend;
	}

	FString MakeFlatInstanceName(const FString& Hex, const FString& VariantKey)
	{
		const FString HexNoHash = Hex.Replace(TEXT("#"), TEXT("")).ToUpper();
		return VariantKey.Equals(TEXT("Opaque"), ESearchCase::IgnoreCase)
			? FString::Printf(TEXT("%s%s"), FlatInstancePrefix, *HexNoHash)
			: FString::Printf(TEXT("%s%s_%s"), FlatInstancePrefix, *HexNoHash, *VariantKey);
	}

	/** 原材质槽（名字 / 材质 / 语义） */
	struct FOriginalSlot
	{
		FString Name;
		UMaterialInterface* Material = nullptr;
		FString Semantic;
	};

	/** 应用后的目标槽（顺序 = 新的材质槽顺序 = PolygonGroup 顺序） */
	struct FTargetSlot
	{
		FString SlotName;
		FString ColorHex;
		FLinearColor LinearColor = FLinearColor::Black;
		FString Semantic;
		FString MaterialPath;
		UMaterialInterface* Material = nullptr;
		bool bFallback = false;
		int32 SourceSlotIndex = INDEX_NONE;
		int32 FaceCount = 0;
	};

	/** 单个 LOD 的取色结果（只读） */
	struct FLODWork
	{
		int32 LodIndex = 0;
		FString UvSource;
		int32 TriangleCount = 0;
		int32 PolygonCount = 0;
		int32 NonTriangleCount = 0;
		int32 SectionCountBefore = 0;
		float MatchRatio = 1.f;
		FString Diagnostics;
		FString Warnings;

		/** 按 PolygonID.GetValue() 索引 */
		TArray<int32> PolygonBin;
		TArray<int32> PolygonSrcSlot;
		/** 每个面 -> 目标槽下标（Targets 数组下标） */
		TArray<int32> PolygonSlot;
	};

	/** 最近颜色匹配（sRGB 8bit 通道平方距离） */
	int32 FindNearestBin(const TArray<FColor>& BinColors, const FColor& Sample)
	{
		int32 BestIndex = INDEX_NONE;
		int32 BestDistance = MAX_int32;
		for (int32 Index = 0; Index < BinColors.Num(); ++Index)
		{
			const FColor& Bin = BinColors[Index];
			const int32 DeltaR = FMath::Abs(static_cast<int32>(Bin.R) - static_cast<int32>(Sample.R));
			const int32 DeltaG = FMath::Abs(static_cast<int32>(Bin.G) - static_cast<int32>(Sample.G));
			const int32 DeltaB = FMath::Abs(static_cast<int32>(Bin.B) - static_cast<int32>(Sample.B));
			const int32 Distance = DeltaR * DeltaR + DeltaG * DeltaG + DeltaB * DeltaB;
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				BestIndex = Index;
			}
		}
		return BestIndex;
	}

	UTexture2D* FindPaletteTexture(const TArray<UTexture2D*>& Candidates, const FString& PaletteName)
	{
		if (PaletteName.IsEmpty() || PaletteName == TEXT("None"))
		{
			return nullptr;
		}
		for (UTexture2D* Texture : Candidates)
		{
			if (Texture && Texture->GetName() == PaletteName)
			{
				return Texture;
			}
		}
		return nullptr;
	}

	/** 材质换成纯色 MI 之后，调色板只能按名字回资产注册表里找（保证流程可重复执行） */
	UTexture2D* FindPaletteTextureInRegistry(const FString& PaletteName, const TArray<FString>& SearchRoots)
	{
		if (PaletteName.IsEmpty() || PaletteName == TEXT("None"))
		{
			return nullptr;
		}

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		FARFilter Filter;
		Filter.bRecursivePaths = true;
		Filter.ClassPaths.Add(UTexture2D::StaticClass()->GetClassPathName());
		for (const FString& Root : SearchRoots)
		{
			Filter.PackagePaths.Add(FName(*Root));
		}

		TArray<FAssetData> Assets;
		AssetRegistry.GetAssets(Filter, Assets);
		for (const FAssetData& Data : Assets)
		{
			if (Data.AssetName.ToString().Equals(PaletteName, ESearchCase::IgnoreCase))
			{
				return Cast<UTexture2D>(Data.GetAsset());
			}
		}
		return nullptr;
	}

	/** 颜色表：先按自身路径找；测试副本找不到时回退到允许根里同名资产的表（复用同一套颜色与人工校正） */
	bool ResolveColorTable(const FString& AssetPath, const FString& AssetName, const TArray<FString>& AllowedRoots, FNibsT08ColorTable& OutTable)
	{
		FNibsT08ColorTable Loaded;
		if (UNibsT08ColorTableLibrary::LoadColorTableForAsset(AssetPath, Loaded))
		{
			UNibsT08ColorTableLibrary::ApplyColorTableOverrides(Loaded, OutTable);
			return true;
		}

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		FARFilter Filter;
		Filter.bRecursivePaths = true;
		Filter.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());
		for (const FString& Root : AllowedRoots)
		{
			Filter.PackagePaths.Add(FName(*Root));
		}

		TArray<FAssetData> Assets;
		AssetRegistry.GetAssets(Filter, Assets);
		for (const FAssetData& Data : Assets)
		{
			if (!Data.AssetName.ToString().Equals(AssetName, ESearchCase::IgnoreCase))
			{
				continue;
			}
			if (UNibsT08ColorTableLibrary::LoadColorTableForAsset(Data.GetObjectPathString(), Loaded))
			{
				UNibsT08ColorTableLibrary::ApplyColorTableOverrides(Loaded, OutTable);
				return true;
			}
		}
		return false;
	}

	/**
	 * 单个 LOD 取色（只读）。
	 *
	 * 颜色来源是网格描述的三角形 UV0。注意这些资产的渲染 LOD0 是网格描述按
	 * LOD0 简化设置（PercentTriangles=0.5）生成的，所以三角形数只有网格描述的一半；
	 * 改造必须落在网格描述上，提交后引擎会按同一套简化设置重建 LOD。
	 */
	bool GatherLODColors(
		const FMeshDescription& MeshDescription,
		int32 LODIndex,
		const FNibsT08ColorTable& ColorTable,
		const TArray<FColor>& BinColors,
		const TArray<bool>& BinExcluded,
		const TArray<FString>& SlotSemantics,
		const TMap<FName, int32>& SlotIndexByName,
		const FPaletteSampler& Sampler,
		int32 SectionCountBefore,
		FLODWork& OutWork,
		FString& OutFail)
	{
		OutWork = FLODWork();
		OutWork.LodIndex = LODIndex;
		OutWork.UvSource = TEXT("MeshDescriptionUV");
		OutWork.SectionCountBefore = SectionCountBefore;
		OutWork.TriangleCount = MeshDescription.Triangles().Num();
		OutWork.PolygonCount = MeshDescription.Polygons().Num();

		if (OutWork.PolygonCount == 0)
		{
			OutFail = TEXT("网格描述没有面");
			return false;
		}

		FMeshDescriptionUVSource UVSource(MeshDescription);
		if (!UVSource.IsValid() || UVSource.GetTriangleCount() != OutWork.TriangleCount)
		{
			OutFail = TEXT("网格描述没有可用的三角形 UV0（无法按面取色）");
			return false;
		}

		const FStaticMeshConstAttributes Attributes(MeshDescription);
		const auto GroupSlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		const auto ResolveSlot = [&SlotIndexByName, &GroupSlotNames](const FPolygonGroupID GroupID) -> int32
		{
			if (!GroupSlotNames.IsValid())
			{
				return INDEX_NONE;
			}
			const int32* Found = SlotIndexByName.Find(GroupSlotNames.Get(GroupID));
			return Found ? *Found : INDEX_NONE;
		};

		const int32 Tolerance = FMath::Max(ColorTable.ColorQuantizeTolerance, 0);
		int32 FuzzyFaces = 0;
		int32 FuzzyMaxDelta = 0;
		int32 ExcludedFaces = 0;
		int32 BrokenFaces = 0;

		// 三角形 -> 颜色桶（按下标与 UVSource 内部的 TriangleIDs 顺序一致）
		TArray<int32> TriangleBin;
		TriangleBin.Init(INDEX_NONE, OutWork.TriangleCount);
		for (int32 TriangleIndex = 0; TriangleIndex < OutWork.TriangleCount; ++TriangleIndex)
		{
			FVector2f UVs[3];
			if (!UVSource.GetTriangleUVs(TriangleIndex, UVs))
			{
				++BrokenFaces;
				continue;
			}

			const FVector2f Center = (UVs[0] + UVs[1] + UVs[2]) / 3.f;
			const FColor Sample = Sampler.SampleUV(Center);
			const int32 BinIndex = FindNearestBin(BinColors, Sample);
			if (BinIndex == INDEX_NONE)
			{
				++BrokenFaces;
				continue;
			}
			if (BinExcluded.IsValidIndex(BinIndex) && BinExcluded[BinIndex])
			{
				++ExcludedFaces;
				continue;
			}

			const int32 DeltaR = FMath::Abs(static_cast<int32>(BinColors[BinIndex].R) - static_cast<int32>(Sample.R));
			const int32 DeltaG = FMath::Abs(static_cast<int32>(BinColors[BinIndex].G) - static_cast<int32>(Sample.G));
			const int32 DeltaB = FMath::Abs(static_cast<int32>(BinColors[BinIndex].B) - static_cast<int32>(Sample.B));
			const int32 MaxDelta = FMath::Max3(DeltaR, DeltaG, DeltaB);
			if (MaxDelta > Tolerance)
			{
				++FuzzyFaces;
				FuzzyMaxDelta = FMath::Max(FuzzyMaxDelta, MaxDelta);
			}
			TriangleBin[TriangleIndex] = BinIndex;
		}

		// 面 -> （颜色桶，原槽）；非三角形面按首个三角形归类（这类资产都是三角形面）
		OutWork.PolygonBin.Init(INDEX_NONE, MeshDescription.Polygons().GetArraySize());
		OutWork.PolygonSrcSlot.Init(INDEX_NONE, MeshDescription.Polygons().GetArraySize());
		for (const FPolygonID PolygonID : MeshDescription.Polygons().GetElementIDs())
		{
			const TArrayView<const FTriangleID> PolygonTriangles = MeshDescription.GetPolygonTriangles(PolygonID);
			if (PolygonTriangles.Num() == 0)
			{
				continue;
			}
			if (PolygonTriangles.Num() > 1)
			{
				++OutWork.NonTriangleCount;
			}

			const int32 TriangleValue = PolygonTriangles[0].GetValue();
			const int32 BinIndex = TriangleBin.IsValidIndex(TriangleValue) ? TriangleBin[TriangleValue] : INDEX_NONE;
			OutWork.PolygonBin[PolygonID.GetValue()] = BinIndex;
			OutWork.PolygonSrcSlot[PolygonID.GetValue()] = ResolveSlot(MeshDescription.GetTrianglePolygonGroup(PolygonTriangles[0]));
		}

		TArray<FString> Warnings;
		if (FuzzyFaces > 0)
		{
			Warnings.Add(FString::Printf(TEXT("%d 个三角形颜色超出量化容差 %d（最大通道差 %d）"), FuzzyFaces, Tolerance, FuzzyMaxDelta));
		}
		if (ExcludedFaces > 0)
		{
			Warnings.Add(FString::Printf(TEXT("%d 个三角形属于排除色，留在原槽"), ExcludedFaces));
		}
		if (BrokenFaces > 0)
		{
			Warnings.Add(FString::Printf(TEXT("%d 个三角形取不到 UV/颜色，留在原槽"), BrokenFaces));
		}
		if (OutWork.NonTriangleCount > 0)
		{
			Warnings.Add(FString::Printf(TEXT("%d 个非三角形面按首三角形归类"), OutWork.NonTriangleCount));
		}
		OutWork.Warnings = FString::Join(Warnings, TEXT("; "));
		OutWork.Diagnostics = FString::Printf(
			TEXT("网格描述 顶点 %d / 面 %d / 三角形 %d；渲染 LOD 现有 Section %d 个"),
			MeshDescription.Vertices().Num(),
			OutWork.PolygonCount,
			OutWork.TriangleCount,
			SectionCountBefore);
		return true;
	}

	/**
	 * 把单个 LOD 的面按目标槽重组到 PolygonGroup 上。
	 *
	 * PolygonGroup 的 ID 必须与材质槽下标一一对应（提交时 Face.MatIndex 用的是 GroupID 的值），
	 * 因此这里复用原组 ID、按需补建、从尾部删除多余组，保证 0..N-1 连续。
	 * 只改「面属于哪个组」，不动顶点与 UV。
	 */
	bool ApplyLOD(
		USkeletalMesh* Mesh,
		const FLODWork& Work,
		const TArray<FTargetSlot>& Targets,
		float& OutTangentMatchRatio,
		FString& OutFail)
	{
		OutTangentMatchRatio = 1.f;
		Mesh->ModifyMeshDescription(Work.LodIndex, /*bInAlwaysMarkPackageDirty*/ true);

		FMeshDescription* MeshDescription = Mesh->GetMeshDescription(Work.LodIndex);
		if (!MeshDescription)
		{
			OutFail = TEXT("取不到网格描述");
			return false;
		}

		TArray<FPolygonGroupID> OldGroupIDs;
		for (const FPolygonGroupID GroupID : MeshDescription->PolygonGroups().GetElementIDs())
		{
			OldGroupIDs.Add(GroupID);
		}
		for (int32 Index = 0; Index < OldGroupIDs.Num(); ++Index)
		{
			if (OldGroupIDs[Index].GetValue() != Index)
			{
				OutFail = TEXT("PolygonGroup ID 不连续，避免槽位错位已跳过");
				return false;
			}
		}

		const int32 TargetCount = Targets.Num();
		const int32 OldCount = OldGroupIDs.Num();
		if (TargetCount <= 0)
		{
			OutFail = TEXT("目标槽为空");
			return false;
		}

		FStaticMeshAttributes Attributes(*MeshDescription);
		if (!Attributes.GetPolygonGroupMaterialSlotNames().IsValid())
		{
			Attributes.Register();
		}
		TPolygonGroupAttributesRef<FName> SlotNameAttribute = Attributes.GetPolygonGroupMaterialSlotNames();
		if (!SlotNameAttribute.IsValid())
		{
			OutFail = TEXT("网格描述不能写 PolygonGroup 材质槽名");
			return false;
		}

		TArray<FPolygonGroupID> GroupIDs;
		GroupIDs.Reserve(TargetCount);
		for (int32 Index = 0; Index < FMath::Min(TargetCount, OldCount); ++Index)
		{
			GroupIDs.Add(OldGroupIDs[Index]);
		}
		for (int32 Index = OldCount; Index < TargetCount; ++Index)
		{
			const FPolygonGroupID NewGroupID = MeshDescription->CreatePolygonGroup();
			if (NewGroupID.GetValue() != Index)
			{
				OutFail = FString::Printf(TEXT("新建 PolygonGroup 的 ID 不连续（期望 %d，实际 %d）"), Index, NewGroupID.GetValue());
				return false;
			}
			GroupIDs.Add(NewGroupID);
		}

		for (int32 Index = 0; Index < TargetCount; ++Index)
		{
			SlotNameAttribute.Set(GroupIDs[Index], FName(*Targets[Index].SlotName));
		}

		for (const FPolygonID PolygonID : MeshDescription->Polygons().GetElementIDs())
		{
			const int32 SlotIndex = Work.PolygonSlot.IsValidIndex(PolygonID.GetValue())
				? Work.PolygonSlot[PolygonID.GetValue()]
				: INDEX_NONE;
			if (!Targets.IsValidIndex(SlotIndex))
			{
				OutFail = FString::Printf(TEXT("面 %d 没有目标槽"), PolygonID.GetValue());
				return false;
			}
			MeshDescription->SetPolygonPolygonGroup(PolygonID, GroupIDs[SlotIndex]);
		}

		// 从尾部删掉多余的原组（此时已经没有任何面指向它们）
		for (int32 Index = OldCount - 1; Index >= TargetCount; --Index)
		{
			MeshDescription->DeletePolygonGroup(OldGroupIDs[Index]);
		}

		// 提交前把原始切线写回顶点实例，避免重建时顶点被过度合并（1084 -> 882）
		OutTangentMatchRatio = RestoreImportedTangents(Mesh, Work.LodIndex, *MeshDescription);

		return true;
	}

	/** 一个网格的完整流程：取色 -> 目标槽 -> 材质 ->（可选）写网格描述并提交保存 */
	bool ProcessMesh(
		const FString& AssetPath,
		const FNibsT08ApplyOptions& Options,
		const TArray<FString>& AllowedRoots,
		const FString& SandboxRoot,
		const FString& GeneratedRoot,
		FNibsT08ApplyMeshResult& OutResult,
		FString& OutFail)
	{
		OutResult = FNibsT08ApplyMeshResult();
		OutResult.AssetPath = AssetPath;
		OutResult.AssetName = FPaths::GetBaseFilename(AssetPath);

		if (!IsUnderRoot(AssetPath, SandboxRoot))
		{
			OutFail = FString::Printf(TEXT("不在测试副本 %s 内，拒绝改动"), *SandboxRoot);
			return false;
		}
		if (!IsUnderAnyRoot(AssetPath, AllowedRoots))
		{
			OutFail = FString::Printf(TEXT("不在允许写入根（%s）内"), *FString::Join(AllowedRoots, TEXT(", ")));
			return false;
		}

		UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath);
		USkeletalMesh* Mesh = Cast<USkeletalMesh>(Asset);
		if (!Mesh)
		{
			OutFail = TEXT("只支持 SkeletalMesh（静态网格另有流程）");
			return false;
		}
		OutResult.AssetType = TEXT("SkeletalMesh");

		const int32 LODCount = Mesh->GetLODNum();
		OutResult.LODCount = LODCount;

		// 颜色表：自身路径优先，测试副本回退到同名源资产的颜色表
		FNibsT08ColorTable ColorTable;
		if (!ResolveColorTable(AssetPath, OutResult.AssetName, AllowedRoots, ColorTable))
		{
			OutFail = TEXT("没有可用颜色表（先跑 T-08.2）");
			return false;
		}
		if (ColorTable.Colors.Num() == 0)
		{
			OutFail = TEXT("颜色表为空");
			return false;
		}
		OutResult.ColorCount = ColorTable.ColorCount;

		// 原材质槽
		TArray<FOriginalSlot> OriginalSlots;
		TArray<FName> SlotNames;
		TArray<UMaterialInterface*> SlotMaterials;
		for (const FSkeletalMaterial& Material : Mesh->GetMaterials())
		{
			FOriginalSlot Slot;
			Slot.Name = Material.MaterialSlotName.IsNone()
				? FString::Printf(TEXT("Slot%d"), OriginalSlots.Num())
				: Material.MaterialSlotName.ToString();
			Slot.Material = Material.MaterialInterface.Get();
			Slot.Semantic = BuildSemanticLabel(Slot.Material);
			OriginalSlots.Add(Slot);

			SlotNames.Add(Material.MaterialSlotName);
			SlotMaterials.Add(Slot.Material);
		}
		OutResult.SlotCountBefore = OriginalSlots.Num();

		TMap<FName, int32> SlotIndexByName;
		for (int32 Index = 0; Index < SlotNames.Num(); ++Index)
		{
			SlotIndexByName.Add(SlotNames[Index], Index);
		}

		// 调色板
		FSlotInfo SlotInfo;
		CollectSlotInfo(SlotMaterials, SlotNames, SlotInfo);
		FPaletteSampler Sampler;
		FString PaletteName;
		bool bSamplerValid = false;
		if (UTexture2D* PaletteTexture = FindPaletteTexture(SlotInfo.Textures, ColorTable.PaletteTexture))
		{
			bSamplerValid = Sampler.Init(PaletteTexture);
			PaletteName = PaletteTexture->GetName();
		}
		if (!bSamplerValid)
		{
			bSamplerValid = PickPalette(FNibsT08AuditOptions(), SlotInfo.Textures, Sampler, PaletteName);
		}
		if (!bSamplerValid)
		{
			if (UTexture2D* PaletteTexture = FindPaletteTextureInRegistry(ColorTable.PaletteTexture, AllowedRoots))
			{
				bSamplerValid = Sampler.Init(PaletteTexture);
				PaletteName = PaletteTexture->GetName();
			}
		}
		if (!bSamplerValid)
		{
			OutFail = TEXT("没有可读的调色板贴图，取不到面颜色");
			return false;
		}

		TArray<FColor> BinColors;
		TArray<bool> BinExcluded;
		for (const FNibsT08ColorBin& Bin : ColorTable.Colors)
		{
			BinColors.Add(HexToColor(NormalizeHex(Bin.Hex)));
			BinExcluded.Add(Bin.bExcluded);
		}

		TArray<FString> SlotSemantics;
		for (const FOriginalSlot& Slot : OriginalSlots)
		{
			SlotSemantics.Add(Slot.Semantic);
		}

		// 逐 LOD 取色
		const FSkeletalMeshRenderData* RenderDataBefore = Mesh->GetResourceForRendering();
		TArray<FLODWork> Works;
		TArray<FString> FailReasons;
		for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
		{
			const FMeshDescription* MeshDescription = Mesh->GetMeshDescription(LODIndex);
			if (!MeshDescription)
			{
				FailReasons.Add(FString::Printf(TEXT("LOD%d 没有网格描述"), LODIndex));
				continue;
			}

			const int32 SectionCountBefore = (RenderDataBefore && RenderDataBefore->LODRenderData.IsValidIndex(LODIndex))
				? RenderDataBefore->LODRenderData[LODIndex].RenderSections.Num()
				: 0;

			FLODWork Work;
			FString FailReason;
			if (!GatherLODColors(*MeshDescription, LODIndex, ColorTable, BinColors, BinExcluded, SlotSemantics,
				SlotIndexByName, Sampler, SectionCountBefore, Work, FailReason))
			{
				FailReasons.Add(FString::Printf(TEXT("LOD%d：%s"), LODIndex, *FailReason));
				continue;
			}
			Works.Add(Work);
		}
		Sampler.Shutdown();

		if (Works.Num() != LODCount)
		{
			OutFail = FailReasons.Num() > 0 ? FString::Join(FailReasons, TEXT("; ")) : FString(TEXT("没有可处理的 LOD"));
			return false;
		}

		// 目标槽：先按（颜色，语义）定序，最后追加原槽兜底
		struct FPairInfo
		{
			int32 BinIndex = INDEX_NONE;
			FString Semantic;
		};
		TMap<FString, FPairInfo> PairMap;
		TSet<int32> FallbackSlots;

		for (const FLODWork& Work : Works)
		{
			for (int32 PolygonValue = 0; PolygonValue < Work.PolygonBin.Num(); ++PolygonValue)
			{
				const int32 BinIndex = Work.PolygonBin[PolygonValue];
				const int32 SrcSlot = Work.PolygonSrcSlot.IsValidIndex(PolygonValue) ? Work.PolygonSrcSlot[PolygonValue] : INDEX_NONE;
				if (BinIndex == INDEX_NONE)
				{
					FallbackSlots.Add(SrcSlot);
					continue;
				}
				const FString Semantic = SlotSemantics.IsValidIndex(SrcSlot) ? SlotSemantics[SrcSlot] : FString(TEXT("Unknown"));
				PairMap.FindOrAdd(FString::Printf(TEXT("%d|%s"), BinIndex, *Semantic)) = FPairInfo{ BinIndex, Semantic };
			}
		}

		TArray<FPairInfo> Pairs;
		Pairs.Reserve(PairMap.Num());
		for (const TPair<FString, FPairInfo>& Pair : PairMap)
		{
			Pairs.Add(Pair.Value);
		}
		Pairs.Sort([](const FPairInfo& Left, const FPairInfo& Right)
		{
			if (Left.BinIndex != Right.BinIndex)
			{
				return Left.BinIndex < Right.BinIndex;
			}
			return Left.Semantic < Right.Semantic;
		});

		TArray<int32> FallbackOrder = FallbackSlots.Array();
		FallbackOrder.Sort();

		TArray<FTargetSlot> Targets;
		TMap<FString, int32> SlotIndexByKey;
		for (const FPairInfo& Pair : Pairs)
		{
			if (!ColorTable.Colors.IsValidIndex(Pair.BinIndex))
			{
				continue;
			}
			const FNibsT08ColorBin& Bin = ColorTable.Colors[Pair.BinIndex];

			FTargetSlot Target;
			Target.ColorHex = Bin.Hex;
			Target.LinearColor = Bin.LinearColor;
			Target.Semantic = Pair.Semantic;

			const FString BaseName = Bin.SlotName.IsEmpty()
				? FString::Printf(TEXT("T08_C%02d_%s"), Pair.BinIndex + 1, *Bin.Hex.RightChop(1))
				: Bin.SlotName;
			Target.SlotName = SanitizeSlotName(BaseName + TEXT("_") + Pair.Semantic);

			FString Blend;
			bool bTwoSided = false;
			ParseSemantic(Pair.Semantic, Blend, bTwoSided);
			const FString VariantKey = bTwoSided ? Blend + TEXT("_TwoSided") : Blend;
			Target.MaterialPath = GeneratedRoot + TEXT("/") + MakeFlatInstanceName(Bin.Hex, VariantKey);

			SlotIndexByKey.Add(FString::Printf(TEXT("%d|%s"), Pair.BinIndex, *Pair.Semantic), Targets.Num());
			Targets.Add(Target);
		}

		for (const int32 SrcSlot : FallbackOrder)
		{
			FTargetSlot Target;
			Target.bFallback = true;
			Target.SourceSlotIndex = SrcSlot;
			Target.Semantic = SlotSemantics.IsValidIndex(SrcSlot) ? SlotSemantics[SrcSlot] : FString(TEXT("Unknown"));
			Target.SlotName = SanitizeSlotName(
				OriginalSlots.IsValidIndex(SrcSlot) ? OriginalSlots[SrcSlot].Name : FString(TEXT("T08_Fallback")));
			if (OriginalSlots.IsValidIndex(SrcSlot))
			{
				Target.Material = OriginalSlots[SrcSlot].Material;
			}
			Targets.Add(Target);
		}

		if (Targets.Num() == 0)
		{
			OutFail = TEXT("没有可重建的槽位（颜色表与网格没有交集）");
			return false;
		}

		// 双区域模式：效果区一个槽、其余一个槽，材质默认沿用原材质
		TSet<int32> EffectBins;
		if (Options.bDualZone)
		{
			TArray<FString> RequestedHexes;
			for (const FString& Hex : Options.EffectZoneColors)
			{
				RequestedHexes.Add(Hex.Replace(TEXT("#"), TEXT("")).ToUpper());
			}
			for (int32 BinIndex = 0; BinIndex < ColorTable.Colors.Num(); ++BinIndex)
			{
				const FString BinHex = ColorTable.Colors[BinIndex].Hex.Replace(TEXT("#"), TEXT("")).ToUpper();
				if (RequestedHexes.Contains(BinHex))
				{
					EffectBins.Add(BinIndex);
				}
			}
			if (EffectBins.Num() == 0)
			{
				int32 BestBin = INDEX_NONE;
				int32 BestFaces = -1;
				for (int32 BinIndex = 0; BinIndex < ColorTable.Colors.Num(); ++BinIndex)
				{
					if (ColorTable.Colors[BinIndex].bExcluded)
					{
						continue;
					}
					if (ColorTable.Colors[BinIndex].FaceCount > BestFaces)
					{
						BestFaces = ColorTable.Colors[BinIndex].FaceCount;
						BestBin = BinIndex;
					}
				}
				if (BestBin != INDEX_NONE)
				{
					EffectBins.Add(BestBin);
				}
			}

			Targets.Reset();
			SlotIndexByKey.Reset();
			for (int32 Zone = 0; Zone < 2; ++Zone)
			{
				FTargetSlot Target;
				Target.bFallback = true; // 沿用原材质，不走纯色 MI
				if (Options.DualZoneSlotNames.IsValidIndex(Zone) && !Options.DualZoneSlotNames[Zone].IsEmpty())
				{
					Target.SlotName = SanitizeSlotName(Options.DualZoneSlotNames[Zone]);
				}
				else
				{
					Target.SlotName = Zone == 0 ? FString(TEXT("T08_Zone_Effect")) : FString(TEXT("T08_Zone_Base"));
				}
				if (OriginalSlots.Num() > 0)
				{
					Target.Material = OriginalSlots[0].Material;
					Target.MaterialPath = OriginalSlots[0].Material ? OriginalSlots[0].Material->GetPathName() : FString();
				}
				if (Options.DualZoneMaterialPaths.IsValidIndex(Zone) && !Options.DualZoneMaterialPaths[Zone].IsEmpty())
				{
					if (UMaterialInterface* Loaded = LoadObject<UMaterialInterface>(nullptr, *Options.DualZoneMaterialPaths[Zone]))
					{
						Target.Material = Loaded;
						Target.MaterialPath = Loaded->GetPathName();
					}
				}
				Targets.Add(Target);
			}
		}

		if (Targets.Num() > Options.MaxSlots)
		{
			OutFail = FString::Printf(TEXT("目标槽数 %d 超过上限 %d，请先合并颜色"), Targets.Num(), Options.MaxSlots);
			return false;
		}

		// 纯色 MI 必须已由 T-08.4 生成
		TArray<FString> MissingMaterials;
		for (FTargetSlot& Target : Targets)
		{
			if (Target.bFallback)
			{
				continue;
			}
			Target.Material = LoadObject<UMaterialInterface>(nullptr, *Target.MaterialPath);
			if (!Target.Material)
			{
				MissingMaterials.Add(Target.MaterialPath);
			}
		}
		if (MissingMaterials.Num() > 0)
		{
			OutFail = FString::Printf(
				TEXT("缺少 %d 个纯色 MI（先跑 T-08.4 生成纯色材质），例如 %s"),
				MissingMaterials.Num(),
				*MissingMaterials[0]);
			return false;
		}

		// 面 -> 目标槽
		for (FLODWork& Work : Works)
		{
			Work.PolygonSlot.Init(INDEX_NONE, Work.PolygonBin.Num());
			for (int32 PolygonValue = 0; PolygonValue < Work.PolygonBin.Num(); ++PolygonValue)
			{
				const int32 BinIndex = Work.PolygonBin[PolygonValue];
				const int32 SrcSlot = Work.PolygonSrcSlot.IsValidIndex(PolygonValue) ? Work.PolygonSrcSlot[PolygonValue] : INDEX_NONE;
				if (BinIndex == INDEX_NONE)
				{
					Work.PolygonSlot[PolygonValue] = Targets.IndexOfByPredicate([&](const FTargetSlot& Candidate)
					{
						return Candidate.bFallback && Candidate.SourceSlotIndex == SrcSlot;
					});
					continue;
				}
				const FString Semantic = SlotSemantics.IsValidIndex(SrcSlot) ? SlotSemantics[SrcSlot] : FString(TEXT("Unknown"));
				const int32* Found = SlotIndexByKey.Find(FString::Printf(TEXT("%d|%s"), BinIndex, *Semantic));
				Work.PolygonSlot[PolygonValue] = Found ? *Found : INDEX_NONE;
			}
		}

		// 双区域：面直接按是否属于效果区分到 0（效果区）/ 1（其余）
		if (Options.bDualZone)
		{
			for (FLODWork& Work : Works)
			{
				Work.PolygonSlot.Init(1, Work.PolygonBin.Num());
				for (int32 PolygonValue = 0; PolygonValue < Work.PolygonBin.Num(); ++PolygonValue)
				{
					const int32 BinIndex = Work.PolygonBin[PolygonValue];
					Work.PolygonSlot[PolygonValue] = (BinIndex != INDEX_NONE && EffectBins.Contains(BinIndex)) ? 0 : 1;
				}
			}
		}

		OutResult.SlotCountAfter = Targets.Num();
		for (const FTargetSlot& Target : Targets)
		{
			OutResult.SlotNames.Add(Target.SlotName);
			OutResult.SlotMaterials.Add(Target.MaterialPath);
		}

		// 报告（探测阶段同样输出）
		for (const FLODWork& Work : Works)
		{
			FNibsT08ApplyLODResult LODResult;
			LODResult.LodIndex = Work.LodIndex;
			LODResult.UvSource = Work.UvSource;
			LODResult.TriangleCount = Work.TriangleCount;
			LODResult.PolygonCount = Work.PolygonCount;
			LODResult.NonTrianglePolygonCount = Work.NonTriangleCount;
			LODResult.SectionCountBefore = Work.SectionCountBefore;
			LODResult.TriangleMatchRatio = Work.MatchRatio;
			LODResult.MatchDiagnostics = Work.Diagnostics;
			LODResult.Warnings = Work.Warnings;

			TArray<int32> LODFaces;
			LODFaces.Init(0, Targets.Num());
			int32 FallbackFaces = 0;
			for (const int32 SlotIndex : Work.PolygonSlot)
			{
				if (Targets.IsValidIndex(SlotIndex))
				{
					++LODFaces[SlotIndex];
				}
				else
				{
					++FallbackFaces;
				}
			}
			LODResult.FallbackPolygons = FallbackFaces;

			int32 ActiveSlots = 0;
			const int32 TotalFaces = Work.PolygonCount;
			for (int32 SlotIndex = 0; SlotIndex < Targets.Num(); ++SlotIndex)
			{
				if (LODFaces[SlotIndex] <= 0)
				{
					continue;
				}
				++ActiveSlots;

				FNibsT08SlotGroup Group;
				Group.NewSlotIndex = SlotIndex + 1;
				Group.SlotName = Targets[SlotIndex].SlotName;
				Group.ColorHex = Targets[SlotIndex].ColorHex;
				Group.LinearColor = Targets[SlotIndex].LinearColor;
				Group.Semantic = Targets[SlotIndex].Semantic;
				Group.FaceCount = LODFaces[SlotIndex];
				Group.FaceRatio = TotalFaces > 0 ? static_cast<float>(LODFaces[SlotIndex]) / static_cast<float>(TotalFaces) : 0.f;
				Group.bExcludedColor = Targets[SlotIndex].bFallback;
				LODResult.Groups.Add(Group);
				LODResult.AssignedPolygons += LODFaces[SlotIndex];
			}
			LODResult.SectionCountAfter = ActiveSlots;
			OutResult.Lods.Add(LODResult);
		}

		if (!Options.bApply)
		{
			OutResult.Message = FString::Printf(
				TEXT("%s：%d 色 -> %d 个槽（原 %d 个槽），探测完成（未改动资产）"),
				*OutResult.AssetName, OutResult.ColorCount, OutResult.SlotCountAfter, OutResult.SlotCountBefore);
			return true;
		}

		// 1) 对齐材质槽
		TArray<FSkeletalMaterial> NewMaterials;
		NewMaterials.Reserve(Targets.Num());
		for (const FTargetSlot& Target : Targets)
		{
			NewMaterials.Emplace(Target.Material, FName(*Target.SlotName), FName(*Target.SlotName));
		}

		Mesh->Modify();
		Mesh->GetMaterials() = NewMaterials;

		// 记录原始渲染顶点数（用前面已取的 RenderDataBefore）
		if (RenderDataBefore)
		{
			for (FNibsT08ApplyLODResult& LODResult : OutResult.Lods)
			{
				if (RenderDataBefore->LODRenderData.IsValidIndex(LODResult.LodIndex))
				{
					LODResult.OriginalVertexCount = static_cast<int32>(
						RenderDataBefore->LODRenderData[LODResult.LodIndex].StaticVertexBuffers.PositionVertexBuffer.GetNumVertices());
				}
			}
		}

		// 2) 逐 LOD 重画 PolygonGroup
		TArray<FString> ApplyFails;
		for (int32 WorkIndex = 0; WorkIndex < Works.Num(); ++WorkIndex)
		{
			const FLODWork& Work = Works[WorkIndex];
			FString FailReason;
			float TangentMatchRatio = 1.f;
			if (!ApplyLOD(Mesh, Work, Targets, TangentMatchRatio, FailReason))
			{
				ApplyFails.Add(FString::Printf(TEXT("LOD%d：%s"), Work.LodIndex, *FailReason));
			}
			else if (OutResult.Lods.IsValidIndex(WorkIndex))
			{
				OutResult.Lods[WorkIndex].TangentMatchRatio = TangentMatchRatio;
			}
		}
		if (ApplyFails.Num() > 0)
		{
			OutFail = FString::Join(ApplyFails, TEXT("; "));
			return false;
		}

		// 3) 提交网格描述并重建 LOD 与渲染数据（引擎会按 LOD0 的简化设置重建）
		ITargetPlatformManagerModule& PlatformManager =
			FModuleManager::LoadModuleChecked<ITargetPlatformManagerModule>(TEXT("TargetPlatform"));
		const ITargetPlatform* RunningPlatform = PlatformManager.GetRunningTargetPlatform();
		for (const FLODWork& Work : Works)
		{
			Mesh->CommitMeshDescription(Work.LodIndex);
			Mesh->BuildLODModel(RunningPlatform, Work.LodIndex);
		}
		Mesh->Build();
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });

		// 4) 核对：Section 数、材质下标、面数
		TArray<FString> FatalWarnings;
		TArray<FString> SoftWarnings;
		const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
		for (FNibsT08ApplyLODResult& LODResult : OutResult.Lods)
		{
			if (!RenderData || !RenderData->LODRenderData.IsValidIndex(LODResult.LodIndex))
			{
				FatalWarnings.Add(FString::Printf(TEXT("LOD%d 重建后没有渲染数据"), LODResult.LodIndex));
				continue;
			}
			const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODResult.LodIndex];
			LODResult.SectionCountAfter = LODData.RenderSections.Num();
			LODResult.bCommitted = true;

			LODResult.RebuiltVertexCount = static_cast<int32>(
				LODData.StaticVertexBuffers.PositionVertexBuffer.GetNumVertices());

			bool bBadMaterial = false;
			int32 RenderTriangles = 0;
			for (const FSkelMeshRenderSection& RenderSection : LODData.RenderSections)
			{
				RenderTriangles += static_cast<int32>(RenderSection.NumTriangles);
				if (RenderSection.MaterialIndex >= static_cast<uint16>(Targets.Num()))
				{
					bBadMaterial = true;
				}
			}
			if (bBadMaterial)
			{
				FatalWarnings.Add(FString::Printf(TEXT("LOD%d 有 Section 的材质下标越界"), LODResult.LodIndex));
			}
			if (RenderTriangles <= 0)
			{
				FatalWarnings.Add(FString::Printf(TEXT("LOD%d 重建后没有三角形"), LODResult.LodIndex));
			}
			if (LODResult.SectionCountAfter != LODResult.Groups.Num())
			{
				// LOD0 带简化（这些怪物 PercentTriangles=0.5），面数太少的小色块会被简化掉，
				// 所以 Section 数少一点是正常现象，只提示不拦。
				SoftWarnings.Add(FString::Printf(TEXT("LOD%d 简化后 Section %d 个（重排时 %d 个）"),
					LODResult.LodIndex, LODResult.SectionCountAfter, LODResult.Groups.Num()));
			}
		}

		OutResult.bModified = true;
		if (FatalWarnings.Num() > 0)
		{
			// 核对不过就不保存，避免把坏数据写进资产
			OutFail = FString::Join(FatalWarnings, TEXT("; "));
			return false;
		}

		// 5) 保存
		if (Options.bSaveAssets)
		{
			TArray<UPackage*> Packages;
			Packages.Add(Mesh->GetOutermost());
			Mesh->GetOutermost()->MarkPackageDirty();
			OutResult.bSaved = FEditorFileUtils::PromptForCheckoutAndSave(Packages, /*bCheckDirty*/ false, /*bPromptToSave*/ false)
				== FEditorFileUtils::EPromptReturnCode::PR_Success;
		}

		OutResult.Message = FString::Printf(
			TEXT("%s：%d 色 -> %d 个槽（原 %d 个槽）%s%s"),
			*OutResult.AssetName,
			OutResult.ColorCount,
			OutResult.SlotCountAfter,
			OutResult.SlotCountBefore,
			OutResult.bSaved ? TEXT("，已保存") : TEXT("，已重建（未保存）"),
			SoftWarnings.Num() > 0 ? *FString::Printf(TEXT("；%s"), *FString::Join(SoftWarnings, TEXT("; "))) : TEXT(""));
		return true;
	}

	/** 目录下全部网格资产路径 */
	TArray<FString> CollectMeshPaths(const FString& RootPath)
	{
		TArray<FString> AssetPaths;
		if (RootPath.IsEmpty())
		{
			return AssetPaths;
		}

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		FARFilter Filter;
		Filter.bRecursivePaths = true;
		Filter.PackagePaths.Add(FName(*RootPath));
		Filter.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());
		Filter.ClassPaths.Add(UStaticMesh::StaticClass()->GetClassPathName());

		TArray<FAssetData> AssetDataList;
		AssetRegistry.GetAssets(Filter, AssetDataList);
		AssetPaths.Reserve(AssetDataList.Num());
		for (const FAssetData& AssetData : AssetDataList)
		{
			AssetPaths.Add(AssetData.GetObjectPathString());
		}
		return AssetPaths;
	}

	FString SanitizeScopeName(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (const TCHAR Ch : In)
		{
			Out.AppendChar((FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-')) ? Ch : TEXT('_'));
		}
		return Out.IsEmpty() ? FString(TEXT("Batch")) : Out;
	}

	void SaveReportJson(const FNibsT08ApplyResult& Result, const FString& JsonPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(JsonPath), true);

		TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		if (!FJsonObjectConverter::UStructToJsonObject(FNibsT08ApplyResult::StaticStruct(), &Result, JsonObject))
		{
			return;
		}
		JsonObject->RemoveField(TEXT("jsonPath"));
		JsonObject->RemoveField(TEXT("csvPath"));

		FString JsonText;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&JsonText);
		if (FJsonSerializer::Serialize(JsonObject, Writer))
		{
			FFileHelper::SaveStringToFile(JsonText, *JsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}
	}

	void SaveReportCsv(const FNibsT08ApplyResult& Result, const FString& CsvPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(CsvPath), true);

		TArray<FString> Lines;
		Lines.Add(TEXT("AssetPath,LOD,UvSource,SectionBefore,SectionAfter,SlotName,Hex,Semantic,Faces,Fallback,Material,Applied"));
		for (const FNibsT08ApplyMeshResult& Mesh : Result.Meshes)
		{
			for (const FNibsT08ApplyLODResult& LOD : Mesh.Lods)
			{
				for (const FNibsT08SlotGroup& Group : LOD.Groups)
				{
					const int32 SlotIndex = Group.NewSlotIndex - 1;
					const FString MaterialPath = Mesh.SlotMaterials.IsValidIndex(SlotIndex) ? Mesh.SlotMaterials[SlotIndex] : FString();
					Lines.Add(FString::Printf(
						TEXT("%s,%d,%s,%d,%d,%s,%s,%s,%d,%d,%s,%d"),
						*Mesh.AssetPath,
						LOD.LodIndex,
						*LOD.UvSource,
						LOD.SectionCountBefore,
						LOD.SectionCountAfter,
						*Group.SlotName,
						*Group.ColorHex,
						*Group.Semantic,
						Group.FaceCount,
						Group.bExcludedColor ? 1 : 0,
						*MaterialPath,
						LOD.bCommitted ? 1 : 0));
				}
			}
		}
		FFileHelper::SaveStringArrayToFile(Lines, *CsvPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	void RunBatch(const TArray<FString>& AssetPaths, const FString& ScopeName, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult)
	{
		OutResult = FNibsT08ApplyResult();
		OutResult.OutputDir = ResolveOutputDir(Options);

		FNibsT08MaterialOptions MaterialOptions;
		MaterialOptions.AllowedRoots = Options.AllowedRoots;
		const TArray<FString> AllowedRoots = UNibsT08MaterialLibrary::GetAllowedRoots(MaterialOptions);
		const FString SandboxRoot = NormalizeRoot(Options.SandboxRoot.IsEmpty()
			? FString(TEXT("/Game/NibsT08Sandbox"))
			: Options.SandboxRoot);
		const FString GeneratedRoot = Options.GeneratedRoot.IsEmpty()
			? NormalizeRoot(AllowedRoots[0]) + TEXT("/NibsT08/Generated")
			: NormalizeRoot(Options.GeneratedRoot);
		OutResult.SandboxRoot = SandboxRoot;

		TArray<FString> SkippedReasons;
		for (const FString& AssetPath : AssetPaths)
		{
			if (AssetPath.IsEmpty())
			{
				continue;
			}

			FNibsT08ApplyMeshResult MeshResult;
			FString FailReason;
			if (ProcessMesh(AssetPath, Options, AllowedRoots, SandboxRoot, GeneratedRoot, MeshResult, FailReason))
			{
				OutResult.TotalSlotCount += MeshResult.SlotCountAfter;
				if (MeshResult.bModified)
				{
					++OutResult.ModifiedCount;
				}
				OutResult.Meshes.Add(MeshResult);
			}
			else
			{
				++OutResult.SkippedCount;
				SkippedReasons.Add(FString::Printf(TEXT("%s：%s"), *FPaths::GetBaseFilename(AssetPath), *FailReason));
			}
		}

		OutResult.MeshCount = OutResult.Meshes.Num();
		OutResult.AppliedCount = OutResult.ModifiedCount;

		const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
		const FString BasePath = FPaths::Combine(
			OutResult.OutputDir,
			FString::Printf(TEXT("T08_Apply_%s_%s%s"),
				*SanitizeScopeName(ScopeName),
				*Stamp,
				Options.bApply ? TEXT("") : TEXT("_dryrun")));
		OutResult.JsonPath = BasePath + TEXT(".json");
		OutResult.CsvPath = BasePath + TEXT(".csv");
		SaveReportJson(OutResult, OutResult.JsonPath);
		if (Options.bWriteCsv)
		{
			SaveReportCsv(OutResult, OutResult.CsvPath);
		}

		OutResult.Message = FString::Printf(
			TEXT("T-08.5 槽位重建%s：处理 %d 个网格（槽位总数 %d），跳过 %d 个，改动 %d 个。\n沙盒：%s\n允许写入根：%s\n报告：%s"),
			Options.bApply ? TEXT("（已应用）") : TEXT("（探测，未改动资产）"),
			OutResult.MeshCount,
			OutResult.TotalSlotCount,
			OutResult.SkippedCount,
			OutResult.ModifiedCount,
			*SandboxRoot,
			*FString::Join(AllowedRoots, TEXT(", ")),
			*OutResult.JsonPath);
		if (SkippedReasons.Num() > 0)
		{
			OutResult.Message += TEXT("\n跳过明细：\n") + FString::Join(SkippedReasons, TEXT("\n"));
		}
		UE_LOG(LogNibsT08Apply, Log, TEXT("[NibsT08] %s"), *OutResult.Message);
	}

	TArray<FString> CollectSelectedMeshPaths()
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FAssetData> SelectedAssets;
		ContentBrowserModule.Get().GetSelectedAssets(SelectedAssets);

		TArray<FString> AssetPaths;
		for (const FAssetData& AssetData : SelectedAssets)
		{
			const UObject* Asset = AssetData.GetAsset();
			if (Cast<USkeletalMesh>(Asset) || Cast<UStaticMesh>(Asset))
			{
				AssetPaths.Add(AssetData.GetObjectPathString());
			}
		}
		AssetPaths.Sort();
		return AssetPaths;
	}
}

// ----------------------------------------------------------------------
// 对外入口
// ----------------------------------------------------------------------

FString UNibsT08ApplyLibrary::GetApplyReportDir()
{
	return GetApplyReportDirInternal();
}

void UNibsT08ApplyLibrary::OpenApplyReportDir()
{
	const FString Dir = GetApplyReportDirInternal();
	IFileManager::Get().MakeDirectory(*Dir, true);
	FPlatformProcess::ExploreFolder(*Dir);
}

bool UNibsT08ApplyLibrary::ProbeSlotRebuild(const TArray<FString>& AssetPaths, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult)
{
	FNibsT08ApplyOptions ProbeOptions = Options;
	ProbeOptions.bApply = false;

	TArray<FString> SortedPaths = AssetPaths;
	SortedPaths.Sort();
	RunBatch(SortedPaths, TEXT("Selected"), ProbeOptions, OutResult);
	return OutResult.MeshCount > 0;
}

bool UNibsT08ApplyLibrary::ProbeSlotRebuildForContentPath(const FString& RootPath, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult)
{
	TArray<FString> AssetPaths = CollectMeshPaths(RootPath);
	FNibsT08ApplyOptions ProbeOptions = Options;
	ProbeOptions.bApply = false;

	if (AssetPaths.Num() == 0)
	{
		OutResult = FNibsT08ApplyResult();
		OutResult.SandboxRoot = Options.SandboxRoot;
		OutResult.OutputDir = ResolveOutputDir(Options);
		OutResult.Message = FString::Printf(TEXT("目录下没有网格：%s"), *RootPath);
		return false;
	}

	AssetPaths.Sort();
	RunBatch(AssetPaths, FPaths::GetCleanFilename(RootPath), ProbeOptions, OutResult);
	return OutResult.MeshCount > 0;
}

bool UNibsT08ApplyLibrary::ProbeSlotRebuildForSelected(const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult)
{
	TArray<FString> AssetPaths = CollectSelectedMeshPaths();
	if (AssetPaths.Num() == 0)
	{
		OutResult = FNibsT08ApplyResult();
		OutResult.OutputDir = ResolveOutputDir(Options);
		OutResult.Message = TEXT("内容浏览器没有选中 SkeletalMesh / StaticMesh");
		return false;
	}
	return ProbeSlotRebuild(AssetPaths, Options, OutResult);
}

bool UNibsT08ApplyLibrary::ApplySlotRebuild(const TArray<FString>& AssetPaths, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult)
{
	FNibsT08ApplyOptions ApplyOptions = Options;
	ApplyOptions.bApply = true;

	TArray<FString> SortedPaths = AssetPaths;
	SortedPaths.Sort();
	RunBatch(SortedPaths, TEXT("Selected"), ApplyOptions, OutResult);
	return OutResult.ModifiedCount > 0;
}

bool UNibsT08ApplyLibrary::ApplyDualZoneForContentPath(const FString& RootPath, const TArray<FString>& EffectZoneColors,
	const FString& EffectSlotName, const FString& BaseSlotName, bool bApply, FNibsT08ApplyResult& OutResult)
{
	TArray<FString> AssetPaths = CollectMeshPaths(RootPath);
	FNibsT08ApplyOptions Options;
	Options.bDualZone = true;
	Options.EffectZoneColors = EffectZoneColors;
	Options.bApply = bApply;
	Options.DualZoneSlotNames.Add(EffectSlotName);
	Options.DualZoneSlotNames.Add(BaseSlotName);

	if (AssetPaths.Num() == 0)
	{
		OutResult = FNibsT08ApplyResult();
		OutResult.SandboxRoot = Options.SandboxRoot;
		OutResult.OutputDir = ResolveOutputDir(Options);
		OutResult.Message = FString::Printf(TEXT("目录下没有网格：%s"), *RootPath);
		return false;
	}

	AssetPaths.Sort();
	RunBatch(AssetPaths, FPaths::GetCleanFilename(RootPath) + TEXT("_DualZone"), Options, OutResult);
	return OutResult.MeshCount > 0;
}

bool UNibsT08ApplyLibrary::ApplySlotRebuildForContentPath(const FString& RootPath, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult)
{
	TArray<FString> AssetPaths = CollectMeshPaths(RootPath);
	FNibsT08ApplyOptions ApplyOptions = Options;
	ApplyOptions.bApply = true;

	if (AssetPaths.Num() == 0)
	{
		OutResult = FNibsT08ApplyResult();
		OutResult.SandboxRoot = Options.SandboxRoot;
		OutResult.OutputDir = ResolveOutputDir(Options);
		OutResult.Message = FString::Printf(TEXT("目录下没有网格：%s"), *RootPath);
		return false;
	}

	AssetPaths.Sort();
	RunBatch(AssetPaths, FPaths::GetCleanFilename(RootPath), ApplyOptions, OutResult);
	return OutResult.ModifiedCount > 0;
}
