#include "NibsT08SlotLayout.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IContentBrowserSingleton.h"
#include "JsonObjectConverter.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NibsT08Audit.h"
#include "NibsT08ColorTable.h"
#include "NibsT08Internal.h"
#include "Rendering/MultiSizeIndexContainer.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StaticMeshAttributes.h"

DEFINE_LOG_CATEGORY_STATIC(LogNibsT08Slot, Log, All);

using namespace NibsT08;

namespace
{
	const TCHAR* SlotLayoutFileSuffix = TEXT("_slot_layout");

	FString GetSlotLayoutDirInternal()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NibsT08"), TEXT("SlotLayouts"));
	}

	FString ResolveOutputDir(const FNibsT08SlotLayoutOptions& Options)
	{
		return Options.OutputDirOverride.IsEmpty() ? GetSlotLayoutDirInternal() : Options.OutputDirOverride;
	}

	/** 槽名里不能带换行/引号，空白统一换成下划线 */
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

	/** 原槽语义：混合模式 + 双面，作为分组键的一半 */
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

	/** 一个三角形的几何 + 原材质槽（-1 表示取不到槽） */
	struct FTriangleSample
	{
		FVector2f UVs[3];
		int32 MaterialSlot = INDEX_NONE;
		bool bValidUV = false;
	};

	/** 网格描述来源：三角形 UV + PolygonGroup 材质槽名 → 槽序号 */
	bool GatherFromMeshDescription(
		const FMeshDescription& MeshDescription,
		const TFunctionRef<int32(const FName&)> ResolveSlotIndex,
		TArray<FTriangleSample>& OutTriangles,
		int32& OutSectionCount,
		FString& OutWarning)
	{
		OutTriangles.Reset();

		FMeshDescriptionUVSource UVSource(MeshDescription);
		if (!UVSource.IsValid())
		{
			OutWarning = TEXT("网格描述无三角形 UV");
			return false;
		}

		const FStaticMeshConstAttributes Attributes(MeshDescription);
		const auto GroupSlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		const bool bHasSlotNames = GroupSlotNames.IsValid();

		TArray<FTriangleID> TriangleIDs;
		TriangleIDs.Reserve(MeshDescription.Triangles().Num());
		for (const FTriangleID TriangleID : MeshDescription.Triangles().GetElementIDs())
		{
			TriangleIDs.Add(TriangleID);
		}

		OutTriangles.Reserve(TriangleIDs.Num());
		TSet<int32> UsedSlots;
		for (int32 Index = 0; Index < TriangleIDs.Num(); ++Index)
		{
			FTriangleSample Sample;
			Sample.bValidUV = UVSource.GetTriangleUVs(Index, Sample.UVs);
			if (bHasSlotNames)
			{
				const FPolygonGroupID GroupID = MeshDescription.GetTrianglePolygonGroup(TriangleIDs[Index]);
				Sample.MaterialSlot = ResolveSlotIndex(GroupSlotNames.Get(GroupID));
			}
			if (Sample.MaterialSlot >= 0)
			{
				UsedSlots.Add(Sample.MaterialSlot);
			}
			OutTriangles.Add(Sample);
		}

		if (!bHasSlotNames)
		{
			OutWarning = TEXT("网格描述无 PolygonGroup 材质槽名，按未知槽处理");
		}
		OutSectionCount = UsedSlots.Num();
		return true;
	}

	/** 骨骼网格渲染数据来源：三角形 UV + RenderSection.MaterialIndex */
	bool GatherFromSkeletalRenderData(
		const USkeletalMesh* Mesh,
		int32 LODIndex,
		TArray<FTriangleSample>& OutTriangles,
		int32& OutSectionCount,
		FString& OutWarning)
	{
		OutTriangles.Reset();

		const FSkeletalMeshRenderData* RenderData = Mesh ? Mesh->GetResourceForRendering() : nullptr;
		if (!RenderData || !RenderData->LODRenderData.IsValidIndex(LODIndex))
		{
			OutWarning = FString::Printf(TEXT("LOD%d 无渲染数据"), LODIndex);
			return false;
		}

		FSkeletalRenderUVSource UVSource;
		if (!UVSource.Init(Mesh, LODIndex))
		{
			OutWarning = FString::Printf(TEXT("LOD%d 渲染数据没有可用 UV0"), LODIndex);
			return false;
		}

		const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
		const int32 TriangleCount = UVSource.GetTriangleCount();

		TArray<int32> TriangleMaterial;
		TriangleMaterial.Init(INDEX_NONE, TriangleCount);
		for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
		{
			const int32 FirstTriangle = static_cast<int32>(Section.BaseIndex / 3);
			const int32 SectionTriangles = static_cast<int32>(Section.NumTriangles);
			for (int32 Offset = 0; Offset < SectionTriangles; ++Offset)
			{
				const int32 TriangleIndex = FirstTriangle + Offset;
				if (TriangleMaterial.IsValidIndex(TriangleIndex))
				{
					TriangleMaterial[TriangleIndex] = static_cast<int32>(Section.MaterialIndex);
				}
			}
		}

		OutTriangles.Reserve(TriangleCount);
		for (int32 Index = 0; Index < TriangleCount; ++Index)
		{
			FTriangleSample Sample;
			Sample.MaterialSlot = TriangleMaterial.IsValidIndex(Index) ? TriangleMaterial[Index] : INDEX_NONE;
			Sample.bValidUV = UVSource.GetTriangleUVs(Index, Sample.UVs);
			OutTriangles.Add(Sample);
		}

		OutSectionCount = LODData.RenderSections.Num();
		return true;
	}

	/** 最近颜色匹配：sRGB 8bit 通道平方距离 */
	int32 FindNearestBin(const TArray<FColor>& BinColors, const FColor& Sample, int32& OutMaxDelta)
	{
		int32 BestIndex = INDEX_NONE;
		int32 BestDistance = MAX_int32;
		OutMaxDelta = 0;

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
				OutMaxDelta = FMath::Max3(DeltaR, DeltaG, DeltaB);
				BestIndex = Index;
			}
		}
		return BestIndex;
	}

	/** 按（颜色，语义）分组，输出单个 LOD 的槽位布局 */
	void BuildLODLayout(
		const TArray<FTriangleSample>& Triangles,
		int32 LODIndex,
		int32 SectionCountBefore,
		const FString& UvSource,
		const FNibsT08ColorTable& ColorTable,
		const TArray<FColor>& BinColors,
		const TArray<bool>& BinExcluded,
		const TArray<FString>& SlotNames,
		const TArray<FString>& SlotSemantics,
		const FPaletteSampler& Sampler,
		FNibsT08LODSlotLayout& OutLayout)
	{
		OutLayout = FNibsT08LODSlotLayout();
		OutLayout.LodIndex = LODIndex;
		OutLayout.UvSource = UvSource;
		OutLayout.TriangleCount = Triangles.Num();
		OutLayout.SectionCountBefore = SectionCountBefore;

		if (!Sampler.IsValid() || BinColors.Num() == 0)
		{
			OutLayout.Warnings = TEXT("没有可用调色板或颜色表为空，未做分组");
			return;
		}

		struct FGroupAccum
		{
			int32 BinIndex = INDEX_NONE;
			FString Semantic;
			int32 FaceCount = 0;
			TMap<int32, int32> SourceFaces;
		};

		TArray<FGroupAccum> Accums;
		TMap<FString, int32> IndexByKey;
		int32 FuzzyFaces = 0;
		int32 FuzzyMaxDelta = 0;

		const int32 Tolerance = FMath::Max(ColorTable.ColorQuantizeTolerance, 0);

		for (const FTriangleSample& Triangle : Triangles)
		{
			if (!Triangle.bValidUV)
			{
				++OutLayout.UnmappedTriangles;
				continue;
			}

			const FVector2f Center = (Triangle.UVs[0] + Triangle.UVs[1] + Triangle.UVs[2]) / 3.f;
			const FColor Sample = Sampler.SampleUV(Center);

			int32 MaxDelta = 0;
			const int32 BinIndex = FindNearestBin(BinColors, Sample, MaxDelta);
			if (BinIndex == INDEX_NONE)
			{
				++OutLayout.UnmappedTriangles;
				continue;
			}
			if (MaxDelta > Tolerance)
			{
				++FuzzyFaces;
				FuzzyMaxDelta = FMath::Max(FuzzyMaxDelta, MaxDelta);
			}

			const FString Semantic = SlotSemantics.IsValidIndex(Triangle.MaterialSlot)
				? SlotSemantics[Triangle.MaterialSlot]
				: FString(TEXT("Unknown"));

			const FString Key = FString::Printf(TEXT("%d|%s"), BinIndex, *Semantic);
			int32* Existing = IndexByKey.Find(Key);
			int32 AccumIndex = INDEX_NONE;
			if (Existing)
			{
				AccumIndex = *Existing;
			}
			else
			{
				FGroupAccum NewAccum;
				NewAccum.BinIndex = BinIndex;
				NewAccum.Semantic = Semantic;
				AccumIndex = Accums.Add(NewAccum);
				IndexByKey.Add(Key, AccumIndex);
			}

			FGroupAccum& Accum = Accums[AccumIndex];
			++Accum.FaceCount;
			Accum.SourceFaces.FindOrAdd(Triangle.MaterialSlot) += 1;
			++OutLayout.AssignedTriangles;
		}

		TArray<int32> Order;
		Order.Reserve(Accums.Num());
		for (int32 Index = 0; Index < Accums.Num(); ++Index)
		{
			Order.Add(Index);
		}
		Order.Sort([&Accums](int32 Left, int32 Right)
		{
			const FGroupAccum& A = Accums[Left];
			const FGroupAccum& B = Accums[Right];
			if (A.BinIndex != B.BinIndex)
			{
				return A.BinIndex < B.BinIndex;
			}
			return A.Semantic < B.Semantic;
		});

		int32 ActiveSlotIndex = 0;
		for (const int32 AccumIndex : Order)
		{
			const FGroupAccum& Accum = Accums[AccumIndex];
			if (!ColorTable.Colors.IsValidIndex(Accum.BinIndex))
			{
				continue;
			}

			const FNibsT08ColorBin& Bin = ColorTable.Colors[Accum.BinIndex];
			const bool bExcluded = BinExcluded.IsValidIndex(Accum.BinIndex) && BinExcluded[Accum.BinIndex];

			FNibsT08SlotGroup Group;
			Group.ColorHex = Bin.Hex;
			Group.LinearColor = Bin.LinearColor;
			Group.Semantic = Accum.Semantic;
			Group.FaceCount = Accum.FaceCount;
			Group.bExcludedColor = bExcluded;
			Group.bSemanticPreserved = true;

			const FString BaseSlotName = Bin.SlotName.IsEmpty()
				? FString::Printf(TEXT("T08_C%02d_%s"), Accum.BinIndex + 1, *Bin.Hex.RightChop(1))
				: Bin.SlotName;
			Group.SlotName = SanitizeSlotName(BaseSlotName + TEXT("_") + Accum.Semantic);

			if (bExcluded)
			{
				Group.NewSlotIndex = 0;
				OutLayout.ExcludedFaces += Accum.FaceCount;
			}
			else
			{
				Group.NewSlotIndex = ++ActiveSlotIndex;
			}

			Group.FaceRatio = OutLayout.AssignedTriangles > 0
				? static_cast<float>(Accum.FaceCount) / static_cast<float>(OutLayout.AssignedTriangles)
				: 0.f;

			TArray<TPair<int32, int32>> SourceList;
			SourceList.Reserve(Accum.SourceFaces.Num());
			for (const TPair<int32, int32>& Entry : Accum.SourceFaces)
			{
				SourceList.Emplace(Entry.Key, Entry.Value);
			}
			SourceList.Sort([](const TPair<int32, int32>& Left, const TPair<int32, int32>& Right)
			{
				if (Left.Value != Right.Value)
				{
					return Left.Value > Right.Value;
				}
				return Left.Key < Right.Key;
			});

			for (const TPair<int32, int32>& Entry : SourceList)
			{
				FNibsT08SlotSource Source;
				Source.MaterialSlotIndex = Entry.Key;
				Source.SlotName = SlotNames.IsValidIndex(Entry.Key) ? SlotNames[Entry.Key] : FString(TEXT("Unknown"));
				Source.Semantic = SlotSemantics.IsValidIndex(Entry.Key) ? SlotSemantics[Entry.Key] : FString(TEXT("Unknown"));
				Source.FaceCount = Entry.Value;
				Group.Sources.Add(Source);
			}
			Group.SourceSlotCount = Group.Sources.Num();

			TArray<FString> SourceNames;
			for (const FNibsT08SlotSource& Source : Group.Sources)
			{
				SourceNames.Add(Source.SlotName);
			}
			Group.SourceSlots = JoinNames(SourceNames);

			OutLayout.Groups.Add(Group);
		}

		OutLayout.SectionCountAfter = ActiveSlotIndex;

		TArray<FString> Warnings;
		if (OutLayout.UnmappedTriangles > 0)
		{
			Warnings.Add(FString::Printf(TEXT("%d 个三角形缺 UV，未归类"), OutLayout.UnmappedTriangles));
		}
		if (FuzzyFaces > 0)
		{
			Warnings.Add(FString::Printf(TEXT("%d 个三角形颜色超出量化容差 %d（最大通道差 %d），已按最近色归类"), FuzzyFaces, Tolerance, FuzzyMaxDelta));
		}
		if (OutLayout.ExcludedFaces > 0)
		{
			Warnings.Add(FString::Printf(TEXT("%d 个面属于被排除颜色，保留原槽不重建"), OutLayout.ExcludedFaces));
		}
		OutLayout.Warnings = FString::Join(Warnings, TEXT("; "));
	}

	/** 按资产名推导槽位布局 JSON 基路径；同名不同资产追加 8 位哈希 */
	FString ResolveLayoutBasePath(const FNibsT08SlotLayout& Layout)
	{
		const FString AssetName = Layout.AssetName.IsEmpty() ? FPaths::GetBaseFilename(Layout.AssetPath) : Layout.AssetName;
		const FString BaseDir = GetSlotLayoutDirInternal();
		FString BasePath = FPaths::Combine(BaseDir, FPaths::GetBaseFilename(AssetName) + SlotLayoutFileSuffix);

		const FString CandidateJson = BasePath + TEXT(".json");
		if (IFileManager::Get().FileExists(*CandidateJson))
		{
			FNibsT08SlotLayout Existing;
			FString JsonText;
			if (FFileHelper::LoadFileToString(JsonText, *CandidateJson)
				&& FJsonObjectConverter::JsonObjectStringToUStruct<FNibsT08SlotLayout>(JsonText, &Existing, 0, 0)
				&& !Existing.AssetPath.IsEmpty()
				&& Existing.AssetPath != Layout.AssetPath)
			{
				BasePath = FString::Printf(TEXT("%s_%08X"), *BasePath, FCrc::StrCrc32(*Layout.AssetPath));
			}
		}
		return BasePath;
	}

	bool SaveLayoutJson(const FNibsT08SlotLayout& Layout, const FString& JsonPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(JsonPath), true);

		TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		if (!FJsonObjectConverter::UStructToJsonObject(FNibsT08SlotLayout::StaticStruct(), &Layout, JsonObject))
		{
			UE_LOG(LogNibsT08Slot, Error, TEXT("[NibsT08] 序列化槽位布局失败：%s"), *Layout.AssetPath);
			return false;
		}
		JsonObject->RemoveField(TEXT("jsonPath"));
		JsonObject->RemoveField(TEXT("csvPath"));
		JsonObject->RemoveField(TEXT("message"));

		FString JsonText;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&JsonText);
		if (!FJsonSerializer::Serialize(JsonObject, Writer))
		{
			return false;
		}
		if (!FFileHelper::SaveStringToFile(JsonText, *JsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogNibsT08Slot, Error, TEXT("[NibsT08] 保存槽位布局失败：%s"), *JsonPath);
			return false;
		}
		return true;
	}

	bool SaveLayoutCsv(const FNibsT08SlotLayout& Layout, const FString& CsvPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(CsvPath), true);

		TArray<FString> Lines;
		Lines.Add(TEXT("AssetPath,LOD,NewSlotIndex,SlotName,Hex,Semantic,FaceCount,FaceRatio,Excluded,SourceSlots,SectionBefore,SectionAfter"));
		for (const FNibsT08LODSlotLayout& LOD : Layout.Lods)
		{
			for (const FNibsT08SlotGroup& Group : LOD.Groups)
			{
				Lines.Add(FString::Printf(
					TEXT("%s,%d,%d,%s,%s,%s,%d,%.4f,%d,%s,%d,%d"),
					*CsvQuote(Layout.AssetPath),
					LOD.LodIndex,
					Group.NewSlotIndex,
					*CsvQuote(Group.SlotName),
					*Group.ColorHex,
					*CsvQuote(Group.Semantic),
					Group.FaceCount,
					Group.FaceRatio,
					Group.bExcludedColor ? 1 : 0,
					*CsvQuote(Group.SourceSlots),
					LOD.SectionCountBefore,
					LOD.SectionCountAfter));
			}
		}

		return FFileHelper::SaveStringArrayToFile(Lines, *CsvPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	/** 在材质引用的贴图里按颜色表记录的调色板名找贴图 */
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

	/** 单个资产的槽位布局预演 */
	bool BuildLayoutForAsset(const FString& AssetPath, const FNibsT08SlotLayoutOptions& Options, FNibsT08SlotLayout& OutLayout, FString& OutFailReason)
	{
		UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath);
		if (!Asset)
		{
			OutFailReason = TEXT("无法加载资产");
			return false;
		}

		USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Asset);
		UStaticMesh* StaticMesh = Cast<UStaticMesh>(Asset);
		if (!SkeletalMesh && !StaticMesh)
		{
			OutFailReason = TEXT("不是 SkeletalMesh / StaticMesh");
			return false;
		}

		// 颜色表：优先读 T-08.2 落盘的结果；没有就按默认参数生成一次
		FNibsT08ColorTable ColorTable;
		const bool bLoaded = UNibsT08ColorTableLibrary::LoadColorTableForAsset(AssetPath, ColorTable);
		if (bLoaded)
		{
			FNibsT08ColorTable Applied;
			UNibsT08ColorTableLibrary::ApplyColorTableOverrides(ColorTable, Applied);
			ColorTable = Applied;
		}
		if (!bLoaded)
		{
			FNibsT08AuditOptions AuditOptions;
			FNibsT08ColorTableResult BuildResult;
			UNibsT08ColorTableLibrary::BuildColorTables({ AssetPath }, AuditOptions, BuildResult);
			bool bFound = false;
			for (const FNibsT08ColorTable& Table : BuildResult.Tables)
			{
				if (Table.AssetPath == AssetPath)
				{
					ColorTable = Table;
					bFound = true;
					break;
				}
			}
			if (!bFound)
			{
				OutFailReason = FString::Printf(TEXT("没有颜色表且自动生成失败（%s）"), *BuildResult.Message);
				return false;
			}
		}

		if (ColorTable.Colors.Num() == 0)
		{
			OutFailReason = TEXT("颜色表为空");
			return false;
		}

		// 原材质槽：名字 / 材质 / 语义
		TArray<UMaterialInterface*> SlotMaterials;
		TArray<FName> SlotNameList;
		if (SkeletalMesh)
		{
			for (const FSkeletalMaterial& Material : SkeletalMesh->GetMaterials())
			{
				SlotMaterials.Add(Material.MaterialInterface.Get());
				SlotNameList.Add(Material.MaterialSlotName);
			}
		}
		else
		{
			for (const FStaticMaterial& Material : StaticMesh->GetStaticMaterials())
			{
				SlotMaterials.Add(Material.MaterialInterface.Get());
				SlotNameList.Add(Material.MaterialSlotName);
			}
		}

		FSlotInfo SlotInfo;
		CollectSlotInfo(SlotMaterials, SlotNameList, SlotInfo);

		TArray<FString> SlotSemantics;
		SlotSemantics.Reserve(SlotInfo.Materials.Num());
		for (const UMaterialInterface* Material : SlotInfo.Materials)
		{
			SlotSemantics.Add(BuildSemanticLabel(Material));
		}

		// 槽名 → 序号（网格描述路径用）
		TMap<FName, int32> SlotIndexByName;
		for (int32 Index = 0; Index < SlotNameList.Num(); ++Index)
		{
			SlotIndexByName.Add(SlotNameList[Index], Index);
		}

		// 调色板：优先用颜色表记录的那张，找不到再按打分挑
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
			OutFailReason = TEXT("没有可读的调色板贴图");
			return false;
		}

		// 颜色表 → 采样匹配用的颜色数组
		TArray<FColor> BinColors;
		TArray<bool> BinExcluded;
		BinColors.Reserve(ColorTable.Colors.Num());
		BinExcluded.Reserve(ColorTable.Colors.Num());
		for (const FNibsT08ColorBin& Bin : ColorTable.Colors)
		{
			const FString Normalized = NormalizeHex(Bin.Hex);
			BinColors.Add(HexToColor(Normalized));
			BinExcluded.Add(Bin.bExcluded);
		}

		FNibsT08SlotLayout Layout;
		Layout.AssetPath = AssetPath;
		Layout.AssetName = FPaths::GetBaseFilename(AssetPath);
		Layout.AssetType = ColorTable.AssetType.IsEmpty()
			? FString(SkeletalMesh ? TEXT("SkeletalMesh") : TEXT("StaticMesh"))
			: ColorTable.AssetType;
		Layout.PaletteTexture = PaletteName;
		Layout.ColorCount = ColorTable.ColorCount;

		const int32 LODCount = SkeletalMesh ? SkeletalMesh->GetLODNum() : StaticMesh->GetNumLODs();
		TArray<FString> LayoutWarnings;

		for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
		{
			TArray<FTriangleSample> Triangles;
			int32 SectionCountBefore = 0;
			FString Source;
			FString GatherWarning;
			bool bGathered = false;

			if (SkeletalMesh)
			{
				FMeshDescription MeshDescription;
				if (SkeletalMesh->HasMeshDescription(LODIndex)
					&& SkeletalMesh->CloneMeshDescription(LODIndex, MeshDescription)
					&& MeshDescription.GetNumUVElementChannels() > 0)
				{
					const TFunctionRef<int32(const FName&)> Resolve = [&SlotIndexByName](const FName& Name) -> int32
					{
						const int32* Found = SlotIndexByName.Find(Name);
						return Found ? *Found : INDEX_NONE;
					};
					bGathered = GatherFromMeshDescription(MeshDescription, Resolve, Triangles, SectionCountBefore, GatherWarning);
					if (bGathered)
					{
						Source = TEXT("MeshDescription");
					}
				}

				if (!bGathered)
				{
					// 网格描述无三角形 UV：回退渲染数据（与 T-08.1 审计口径一致）
					bGathered = GatherFromSkeletalRenderData(SkeletalMesh, LODIndex, Triangles, SectionCountBefore, GatherWarning);
					if (bGathered)
					{
						Source = TEXT("RenderData");
					}
				}
			}
			else
			{
				const FMeshDescription* MeshDescription = StaticMesh->GetMeshDescription(LODIndex);
				if (!MeshDescription)
				{
					GatherWarning = FString::Printf(TEXT("LOD%d 无网格描述"), LODIndex);
				}
				else
				{
					const TFunctionRef<int32(const FName&)> Resolve = [&SlotIndexByName](const FName& Name) -> int32
					{
						const int32* Found = SlotIndexByName.Find(Name);
						return Found ? *Found : INDEX_NONE;
					};
					bGathered = GatherFromMeshDescription(*MeshDescription, Resolve, Triangles, SectionCountBefore, GatherWarning);
					if (bGathered)
					{
						Source = TEXT("MeshDescription");
					}
				}
			}

			FNibsT08LODSlotLayout LODLayout;
			if (!bGathered)
			{
				LODLayout.LodIndex = LODIndex;
				LODLayout.TriangleCount = 0;
				LODLayout.Warnings = GatherWarning;
				Layout.Lods.Add(LODLayout);
				LayoutWarnings.Add(FString::Printf(TEXT("LOD%d：%s"), LODIndex, *GatherWarning));
				continue;
			}

			BuildLODLayout(
				Triangles,
				LODIndex,
				SectionCountBefore,
				Source,
				ColorTable,
				BinColors,
				BinExcluded,
				SlotInfo.SlotNames,
				SlotSemantics,
				Sampler,
				LODLayout);
			Layout.Lods.Add(LODLayout);
		}

		Sampler.Shutdown();

		// 统计：最大段数、阈值告警、语义保持
		Layout.MaxSlotCount = 0;
		for (const FNibsT08LODSlotLayout& LOD : Layout.Lods)
		{
			Layout.MaxSlotCount = FMath::Max(Layout.MaxSlotCount, LOD.SectionCountAfter);
			for (const FNibsT08SlotGroup& Group : LOD.Groups)
			{
				if (!Group.bSemanticPreserved)
				{
					Layout.bSemanticsPreserved = false;
				}
			}
			if (!LOD.Warnings.IsEmpty())
			{
				LayoutWarnings.Add(FString::Printf(TEXT("LOD%d：%s"), LOD.LodIndex, *LOD.Warnings));
			}
		}

		Layout.bExceedsRecommended = Layout.MaxSlotCount > FMath::Max(Options.MaxRecommendedSlots, 0);
		Layout.bExceedsFeasible = Layout.MaxSlotCount > FMath::Max(Options.MaxFeasibleSlots, 0);

		FString Summary = FString::Printf(
			TEXT("T-08.3 槽位布局 %s：颜色表 %d 色，最大重组段数 %d%s%s"),
			*Layout.AssetName,
			Layout.ColorCount,
			Layout.MaxSlotCount,
			Layout.bExceedsRecommended ? TEXT("（超过推荐段数）") : TEXT(""),
			Layout.bExceedsFeasible ? TEXT("（超过可行段数，建议先合并颜色）") : TEXT(""));
		if (!LayoutWarnings.IsEmpty())
		{
			Summary += TEXT("\n提示：") + FString::Join(LayoutWarnings, TEXT("\n"));
		}
		Layout.Message = Summary;

		// 落盘
		const FString BasePath = ResolveLayoutBasePath(Layout);
		const FString JsonPath = BasePath + TEXT(".json");
		Layout.JsonPath = JsonPath;
		Layout.CsvPath = BasePath + TEXT(".csv");
		if (!SaveLayoutJson(Layout, JsonPath))
		{
			OutFailReason = TEXT("写入槽位布局 JSON 失败");
			return false;
		}
		if (Options.bWriteCsv)
		{
			SaveLayoutCsv(Layout, Layout.CsvPath);
		}

		OutLayout = Layout;
		UE_LOG(LogNibsT08Slot, Log, TEXT("[NibsT08] %s\nJSON：%s"), *Layout.Message, *JsonPath);
		return true;
	}

	void BuildLayoutsFromPaths(const TArray<FString>& AssetPaths, const FNibsT08SlotLayoutOptions& Options, FNibsT08SlotLayoutResult& OutResult)
	{
		OutResult = FNibsT08SlotLayoutResult();
		OutResult.OutputDir = ResolveOutputDir(Options);

		TArray<FString> FailReasons;
		for (const FString& AssetPath : AssetPaths)
		{
			if (AssetPath.IsEmpty())
			{
				continue;
			}

			FNibsT08SlotLayout Layout;
			FString FailReason;
			if (BuildLayoutForAsset(AssetPath, Options, Layout, FailReason))
			{
				OutResult.Layouts.Add(Layout);
				OutResult.MaxSlotCount = FMath::Max(OutResult.MaxSlotCount, Layout.MaxSlotCount);
				if (Layout.bExceedsRecommended)
				{
					++OutResult.OverRecommendedCount;
				}
			}
			else
			{
				++OutResult.SkippedCount;
				FailReasons.Add(FString::Printf(TEXT("%s：%s"), *AssetPath, *FailReason));
			}
		}

		OutResult.LayoutCount = OutResult.Layouts.Num();
		OutResult.Message = FString::Printf(
			TEXT("T-08.3 槽位布局预演：生成 %d 个，跳过 %d 个，最大重组段数 %d，超过推荐 %d 个。\n目录：%s"),
			OutResult.LayoutCount,
			OutResult.SkippedCount,
			OutResult.MaxSlotCount,
			OutResult.OverRecommendedCount,
			*OutResult.OutputDir);
		if (FailReasons.Num() > 0)
		{
			OutResult.Message += TEXT("\n跳过明细：\n") + FString::Join(FailReasons, TEXT("\n"));
		}
		UE_LOG(LogNibsT08Slot, Log, TEXT("[NibsT08] %s"), *OutResult.Message);
	}

	/** 目录下全部 SkeletalMesh / StaticMesh 资产路径 */
	TArray<FString> CollectMeshPaths(const FString& RootPath)
	{
		TArray<FString> AssetPaths;
		if (RootPath.IsEmpty())
		{
			return AssetPaths;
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
		AssetPaths.Reserve(AssetDataList.Num());
		for (const FAssetData& AssetData : AssetDataList)
		{
			AssetPaths.Add(AssetData.GetSoftObjectPath().ToString());
		}
		return AssetPaths;
	}
}

// ----------------------------------------------------------------------
// 对外入口
// ----------------------------------------------------------------------

bool UNibsT08SlotLayoutLibrary::BuildSlotLayouts(const TArray<FString>& AssetPaths, const FNibsT08SlotLayoutOptions& Options, FNibsT08SlotLayoutResult& OutResult)
{
	TArray<FString> SortedPaths = AssetPaths;
	SortedPaths.Sort();
	BuildLayoutsFromPaths(SortedPaths, Options, OutResult);
	return OutResult.LayoutCount > 0;
}

bool UNibsT08SlotLayoutLibrary::BuildSlotLayoutsForSelected(const FNibsT08SlotLayoutOptions& Options, FNibsT08SlotLayoutResult& OutResult)
{
	OutResult = FNibsT08SlotLayoutResult();
	OutResult.OutputDir = ResolveOutputDir(Options);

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

	if (AssetPaths.Num() == 0)
	{
		OutResult.Message = TEXT("内容浏览器没有选中 SkeletalMesh / StaticMesh");
		UE_LOG(LogNibsT08Slot, Warning, TEXT("[NibsT08] %s"), *OutResult.Message);
		return false;
	}

	AssetPaths.Sort();
	BuildLayoutsFromPaths(AssetPaths, Options, OutResult);
	return OutResult.LayoutCount > 0;
}

bool UNibsT08SlotLayoutLibrary::BuildSlotLayoutsForContentPath(const FString& RootPath, const FNibsT08SlotLayoutOptions& Options, FNibsT08SlotLayoutResult& OutResult)
{
	TArray<FString> AssetPaths = CollectMeshPaths(RootPath);
	AssetPaths.Sort();

	if (AssetPaths.Num() == 0)
	{
		OutResult = FNibsT08SlotLayoutResult();
		OutResult.OutputDir = ResolveOutputDir(Options);
		OutResult.Message = FString::Printf(TEXT("目录下没有 SkeletalMesh / StaticMesh：%s"), *RootPath);
		UE_LOG(LogNibsT08Slot, Warning, TEXT("[NibsT08] %s"), *OutResult.Message);
		return false;
	}

	BuildLayoutsFromPaths(AssetPaths, Options, OutResult);
	return OutResult.LayoutCount > 0;
}

bool UNibsT08SlotLayoutLibrary::LoadSlotLayout(const FString& JsonPath, FNibsT08SlotLayout& OutLayout)
{
	OutLayout = FNibsT08SlotLayout();
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *JsonPath))
	{
		return false;
	}
	if (!FJsonObjectConverter::JsonObjectStringToUStruct<FNibsT08SlotLayout>(JsonText, &OutLayout, 0, 0))
	{
		return false;
	}
	OutLayout.JsonPath = JsonPath;
	return true;
}

FString UNibsT08SlotLayoutLibrary::GetSlotLayoutDir()
{
	return GetSlotLayoutDirInternal();
}

void UNibsT08SlotLayoutLibrary::OpenSlotLayoutDir()
{
	const FString Dir = GetSlotLayoutDirInternal();
	IFileManager::Get().MakeDirectory(*Dir, true);
	FPlatformProcess::ExploreFolder(*Dir);
}
