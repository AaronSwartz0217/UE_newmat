#include "NibsT08Material.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "ContentBrowserModule.h"
#include "Factories/MaterialFactoryNew.h"
#include "Factories/MaterialInstanceConstantFactoryNew.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IAssetTools.h"
#include "IContentBrowserSingleton.h"
#include "JsonObjectConverter.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NibsT08Internal.h"
#include "NibsT08SlotLayout.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogNibsT08Material, Log, All);

using namespace NibsT08;

namespace
{
	/** 用户指定的唯一允许改动目录 */
	const TCHAR* DefaultAllowedRoot = TEXT("/Game/RPGMonsterWave2PBR");
	const TCHAR* SandboxRootPrefix = TEXT("/Game/NibsT08Sandbox");
	const TCHAR* FlatMaterialPrefix = TEXT("M_NibsFlat_");
	const TCHAR* FlatInstancePrefix = TEXT("MI_Flat_");

	FString GetMaterialPlanDirInternal()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NibsT08"), TEXT("MaterialPlans"));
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
		return Path.Equals(Root, ESearchCase::IgnoreCase)
			|| Path.StartsWith(Root + TEXT("/"), ESearchCase::IgnoreCase);
	}

	bool IsAllowed(const FString& Path, const TArray<FString>& AllowedRoots)
	{
		for (const FString& Root : AllowedRoots)
		{
			if (IsUnderRoot(Path, Root))
			{
				return true;
			}
		}
		return false;
	}

	FString SanitizeName(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (const TCHAR Ch : In)
		{
			Out.AppendChar((FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-')) ? Ch : TEXT('_'));
		}
		return Out.IsEmpty() ? FString(TEXT("Batch")) : Out;
	}

	/** 语义 ->（混合模式, 双面） */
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

	EBlendMode ToBlendMode(const FString& Blend)
	{
		if (Blend.Equals(TEXT("Masked"), ESearchCase::IgnoreCase))
		{
			return BLEND_Masked;
		}
		if (Blend.Equals(TEXT("Translucent"), ESearchCase::IgnoreCase))
		{
			return BLEND_Translucent;
		}
		if (Blend.Equals(TEXT("Additive"), ESearchCase::IgnoreCase))
		{
			return BLEND_Additive;
		}
		if (Blend.Equals(TEXT("Modulate"), ESearchCase::IgnoreCase))
		{
			return BLEND_Modulate;
		}
		if (Blend.Equals(TEXT("AlphaComposite"), ESearchCase::IgnoreCase))
		{
			return BLEND_AlphaComposite;
		}
		if (Blend.Equals(TEXT("AlphaHoldout"), ESearchCase::IgnoreCase))
		{
			return BLEND_AlphaHoldout;
		}
		return BLEND_Opaque;
	}

	FString GetObjectPath(const FString& PackagePath, const FString& AssetName)
	{
		return FString::Printf(TEXT("%s/%s.%s"), *PackagePath, *AssetName, *AssetName);
	}

	bool AssetExists(const FString& PackagePath, const FString& AssetName)
	{
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		return AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(GetObjectPath(PackagePath, AssetName))).IsValid();
	}

	FString MakeInstanceName(const FString& Hex, const FString& VariantKey)
	{
		const FString HexNoHash = Hex.Replace(TEXT("#"), TEXT("")).ToUpper();
		return VariantKey.Equals(TEXT("Opaque"), ESearchCase::IgnoreCase)
			? FString::Printf(TEXT("%s%s"), FlatInstancePrefix, *HexNoHash)
			: FString::Printf(TEXT("%s%s_%s"), FlatInstancePrefix, *HexNoHash, *VariantKey);
	}

	void ConfigureParentMaterial(UMaterial* Material, const FNibsT08MaterialVariant& Variant)
	{
		Material->Modify();
		Material->BlendMode = ToBlendMode(Variant.BlendMode);
		Material->TwoSided = Variant.bTwoSided;

		UMaterialExpressionVectorParameter* ColorParam = Cast<UMaterialExpressionVectorParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass(), -400, 0));
		if (ColorParam)
		{
			ColorParam->ParameterName = TEXT("BaseColor");
			ColorParam->DefaultValue = FLinearColor::White;
			UMaterialEditingLibrary::ConnectMaterialProperty(ColorParam, TEXT(""), MP_BaseColor);
		}

		if (Material->BlendMode != BLEND_Opaque)
		{
			UMaterialExpressionScalarParameter* OpacityParam = Cast<UMaterialExpressionScalarParameter>(
				UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionScalarParameter::StaticClass(), -400, 200));
			if (OpacityParam)
			{
				OpacityParam->ParameterName = TEXT("Opacity");
				OpacityParam->DefaultValue = 1.f;
				UMaterialEditingLibrary::ConnectMaterialProperty(
					OpacityParam,
					TEXT(""),
					Material->BlendMode == BLEND_Masked ? MP_OpacityMask : MP_Opacity);
			}
		}

		if (Material->BlendMode == BLEND_Masked)
		{
			Material->OpacityMaskClipValue = 0.333f;
		}

		UMaterialEditingLibrary::RecompileMaterial(Material);
		Material->PostEditChange();
		Material->GetOutermost()->MarkPackageDirty();
	}

	bool SavePlanJson(const FNibsT08MaterialPlan& Plan, const FString& JsonPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(JsonPath), true);

		TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		if (!FJsonObjectConverter::UStructToJsonObject(FNibsT08MaterialPlan::StaticStruct(), &Plan, JsonObject))
		{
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
		return FFileHelper::SaveStringToFile(JsonText, *JsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	void SavePlanCsv(const FNibsT08MaterialPlan& Plan, const FString& CsvPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(CsvPath), true);

		TArray<FString> Lines;
		Lines.Add(TEXT("ColorHex,VariantKey,MaterialName,MaterialPath,AssetCount,FaceCount,Assets"));
		for (const FNibsT08MaterialEntry& Entry : Plan.Entries)
		{
			Lines.Add(FString::Printf(
				TEXT("%s,%s,%s,%s,%d,%d,%s"),
				*Entry.ColorHex,
				*CsvQuote(Entry.VariantKey),
				*CsvQuote(Entry.MaterialName),
				*CsvQuote(Entry.MaterialPath),
				Entry.AssetCount,
				Entry.FaceCount,
				*CsvQuote(Entry.Assets)));
		}
		FFileHelper::SaveStringArrayToFile(Lines, *CsvPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	void FinalizePlanFile(FNibsT08MaterialPlan& Plan, const FNibsT08MaterialOptions& Options)
	{
		const FString BaseName = SanitizeName(Plan.ScopeName.IsEmpty() ? FString(TEXT("Batch")) : Plan.ScopeName);
		const FString BasePath = FPaths::Combine(GetMaterialPlanDirInternal(), BaseName + TEXT("_material_plan"));
		Plan.JsonPath = BasePath + TEXT(".json");
		Plan.CsvPath = BasePath + TEXT(".csv");
		SavePlanJson(Plan, Plan.JsonPath);
		if (Options.bWriteCsv)
		{
			SavePlanCsv(Plan, Plan.CsvPath);
		}
	}

	void BuildPlanMessage(FNibsT08MaterialPlan& Plan, const TArray<FString>& SkippedReasons)
	{
		Plan.Message = FString::Printf(
			TEXT("T-08.4 材质方案 %s：资产 %d，父材质变体 %d 个（上限见参数），纯色 MI %d 个，输出 %s%s"),
			*Plan.ScopeName,
			Plan.AssetCount,
			Plan.VariantCount,
			Plan.ColorCount,
			*Plan.GeneratedRoot,
			Plan.bAssetsCreated ? TEXT("（已创建）") : TEXT("（预演，未创建资产）"));
		if (Plan.bExceedsVariantLimit)
		{
			Plan.Message += TEXT("\n警告：父材质变体超过上限，禁止创建，请先合并语义或提高上限");
		}
		if (SkippedReasons.Num() > 0)
		{
			Plan.Message += FString::Printf(TEXT("\n跳过 %d 个：\n%s"), SkippedReasons.Num(), *FString::Join(SkippedReasons, TEXT("\n")));
		}
		Plan.Message += FString::Printf(TEXT("\n允许写入根：%s"), *FString::Join(Plan.SourceRoots, TEXT(", ")));
	}
}

TArray<FString> UNibsT08MaterialLibrary::GetAllowedRoots(const FNibsT08MaterialOptions& Options)
{
	if (Options.AllowedRoots.Num() > 0)
	{
		TArray<FString> Roots;
		for (const FString& Root : Options.AllowedRoots)
		{
			if (!Root.TrimStartAndEnd().IsEmpty())
			{
				Roots.AddUnique(NormalizeRoot(Root));
			}
		}
		if (Roots.Num() > 0)
		{
			return Roots;
		}
	}

	// 用户可以自己维护：Saved/NibsT08/allowed_roots.txt（一行一个，或逗号分隔，# 开头是注释）
	TArray<FString> ConfigRoots;
	FString ConfigText;
	if (FFileHelper::LoadFileToString(ConfigText, *GetAllowedRootsConfigPath()))
	{
		TArray<FString> Lines;
		ConfigText.ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
		for (FString Line : Lines)
		{
			Line.TrimStartAndEndInline();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
			{
				continue;
			}

			TArray<FString> Parts;
			Line.ParseIntoArray(Parts, TEXT(","), true);
			for (FString Part : Parts)
			{
				Part.TrimStartAndEndInline();
				if (!Part.IsEmpty())
				{
					ConfigRoots.AddUnique(NormalizeRoot(Part));
				}
			}
		}
	}
	if (ConfigRoots.Num() > 0)
	{
		return ConfigRoots;
	}

	return { FString(DefaultAllowedRoot) };
}

FString UNibsT08MaterialLibrary::GetAllowedRootsConfigPath()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NibsT08"), TEXT("allowed_roots.txt"));
}

FString UNibsT08MaterialLibrary::OpenAllowedRootsConfig()
{
	const FString Path = GetAllowedRootsConfigPath();
	if (!IFileManager::Get().FileExists(*Path))
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		const FString DefaultContent = FString::Printf(
			TEXT("# T-08 允许写入的资产根目录（一行一个，支持逗号分隔，越界操作会被拒绝）\n")
			TEXT("# 默认仅 %s；用户可自行增删，保存后下次菜单操作生效\n")
			TEXT("%s\n"),
			DefaultAllowedRoot,
			DefaultAllowedRoot);
		FFileHelper::SaveStringToFile(DefaultContent, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	FPlatformProcess::LaunchFileInDefaultExternalApplication(*Path);
	return Path;
}

FString UNibsT08MaterialLibrary::GetMaterialPlanDir()
{
	return GetMaterialPlanDirInternal();
}

void UNibsT08MaterialLibrary::OpenMaterialPlanDir()
{
	const FString Dir = GetMaterialPlanDirInternal();
	IFileManager::Get().MakeDirectory(*Dir, true);
	FPlatformProcess::ExploreFolder(*Dir);
}

bool UNibsT08MaterialLibrary::BuildMaterialPlan(const TArray<FString>& AssetPaths, const FNibsT08MaterialOptions& Options, FNibsT08MaterialPlan& OutPlan)
{
	const TArray<FString> AllowedRoots = GetAllowedRoots(Options);
	const FString GeneratedRoot = Options.GeneratedRoot.IsEmpty()
		? NormalizeRoot(AllowedRoots[0]) + TEXT("/NibsT08/Generated")
		: NormalizeRoot(Options.GeneratedRoot);

	FNibsT08MaterialPlan Plan;
	Plan.ScopeName = OutPlan.ScopeName.IsEmpty() ? FString(TEXT("Batch")) : OutPlan.ScopeName;
	Plan.SourceRoots = AllowedRoots;
	Plan.GeneratedRoot = GeneratedRoot;

	struct FEntryAccum
	{
		FString Hex;
		FLinearColor Color = FLinearColor::Black;
		FString VariantKey;
		int32 FaceCount = 0;
		TSet<FString> Assets;
	};

	TMap<FString, FEntryAccum> EntryMap;
	TMap<FString, FString> VariantBlend;
	TMap<FString, bool> VariantTwoSided;
	TArray<FString> SkippedReasons;
	int32 AssetCount = 0;

	FNibsT08SlotLayoutOptions SlotOptions;
	SlotOptions.bWriteCsv = false;

	for (const FString& AssetPath : AssetPaths)
	{
		if (!IsAllowed(AssetPath, AllowedRoots))
		{
			SkippedReasons.Add(FString::Printf(TEXT("%s：不在允许写入根内"), *AssetPath));
			continue;
		}

		FNibsT08SlotLayoutResult SlotResult;
		if (!UNibsT08SlotLayoutLibrary::BuildSlotLayouts({ AssetPath }, SlotOptions, SlotResult) || SlotResult.Layouts.Num() == 0)
		{
			SkippedReasons.Add(FString::Printf(TEXT("%s：没有可用槽位布局"), *AssetPath));
			continue;
		}

		++AssetCount;
		const FNibsT08SlotLayout& Layout = SlotResult.Layouts[0];
		for (const FNibsT08LODSlotLayout& LOD : Layout.Lods)
		{
			for (const FNibsT08SlotGroup& Group : LOD.Groups)
			{
				if (Group.bExcludedColor || Group.FaceCount <= 0)
				{
					continue;
				}

				FString Blend;
				bool bTwoSided = false;
				ParseSemantic(Group.Semantic, Blend, bTwoSided);
				const FString VariantKey = bTwoSided ? Blend + TEXT("_TwoSided") : Blend;
				const FString Key = VariantKey + TEXT("|") + Group.ColorHex.ToUpper();

				FEntryAccum& Accum = EntryMap.FindOrAdd(Key);
				if (Accum.Hex.IsEmpty())
				{
					Accum.Hex = Group.ColorHex.ToUpper();
					Accum.Color = Group.LinearColor;
					Accum.VariantKey = VariantKey;
				}
				Accum.FaceCount += Group.FaceCount;
				Accum.Assets.Add(Layout.AssetName);

				VariantBlend.Add(VariantKey, Blend);
				VariantTwoSided.Add(VariantKey, bTwoSided);
			}
		}
	}

	// 变体
	for (const TPair<FString, FString>& Pair : VariantBlend)
	{
		FNibsT08MaterialVariant Variant;
		Variant.VariantKey = Pair.Key;
		Variant.BlendMode = Pair.Value;
		Variant.bTwoSided = VariantTwoSided.FindRef(Pair.Key);
		const FString ParentName = FString::Printf(TEXT("%s%s"), FlatMaterialPrefix, *Pair.Key);
		Variant.ParentMaterialPath = GeneratedRoot + TEXT("/") + ParentName;
		Variant.bExisted = AssetExists(GeneratedRoot, ParentName);
		Plan.Variants.Add(Variant);
	}
	Plan.Variants.Sort([](const FNibsT08MaterialVariant& Left, const FNibsT08MaterialVariant& Right)
	{
		return Left.VariantKey < Right.VariantKey;
	});

	// 纯色 MI（按变体 + 颜色去重）
	TArray<FEntryAccum> Accums;
	Accums.Reserve(EntryMap.Num());
	for (const TPair<FString, FEntryAccum>& Pair : EntryMap)
	{
		Accums.Add(Pair.Value);
	}
	Accums.Sort([](const FEntryAccum& Left, const FEntryAccum& Right)
	{
		if (Left.VariantKey != Right.VariantKey)
		{
			return Left.VariantKey < Right.VariantKey;
		}
		return Left.Hex < Right.Hex;
	});

	for (const FEntryAccum& Accum : Accums)
	{
		FNibsT08MaterialEntry Entry;
		Entry.ColorHex = Accum.Hex;
		Entry.LinearColor = Accum.Color;
		Entry.VariantKey = Accum.VariantKey;
		Entry.MaterialName = MakeInstanceName(Accum.Hex, Accum.VariantKey);
		Entry.MaterialPath = GeneratedRoot + TEXT("/") + Entry.MaterialName;
		Entry.AssetCount = Accum.Assets.Num();
		Entry.FaceCount = Accum.FaceCount;
		Entry.bExisted = AssetExists(GeneratedRoot, Entry.MaterialName);

		TArray<FString> AssetNames = Accum.Assets.Array();
		AssetNames.Sort();
		const int32 MaxListed = 8;
		if (AssetNames.Num() > MaxListed)
		{
			const int32 RestCount = AssetNames.Num() - MaxListed;
			AssetNames.SetNum(MaxListed);
			AssetNames.Add(FString::Printf(TEXT("+%d"), RestCount));
		}
		Entry.Assets = FString::Join(AssetNames, TEXT("|"));

		for (FNibsT08MaterialVariant& Variant : Plan.Variants)
		{
			if (Variant.VariantKey == Entry.VariantKey)
			{
				++Variant.ColorCount;
				break;
			}
		}
		Plan.Entries.Add(Entry);
	}

	Plan.AssetCount = AssetCount;
	Plan.ColorCount = Plan.Entries.Num();
	Plan.VariantCount = Plan.Variants.Num();
	Plan.bExceedsVariantLimit = Plan.VariantCount > FMath::Max(Options.MaxParentVariants, 0);

	BuildPlanMessage(Plan, SkippedReasons);
	FinalizePlanFile(Plan, Options);
	UE_LOG(LogNibsT08Material, Log, TEXT("[NibsT08] %s\nJSON：%s"), *Plan.Message, *Plan.JsonPath);

	OutPlan = Plan;
	return Plan.AssetCount > 0;
}

bool UNibsT08MaterialLibrary::BuildMaterialPlanForSelected(const FNibsT08MaterialOptions& Options, FNibsT08MaterialPlan& OutPlan)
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

	OutPlan = FNibsT08MaterialPlan();
	OutPlan.ScopeName = TEXT("Selected");
	const bool bBuilt = BuildMaterialPlan(AssetPaths, Options, OutPlan);
	if (AssetPaths.Num() == 0)
	{
		OutPlan.Message = TEXT("内容浏览器没有选中 SkeletalMesh / StaticMesh");
	}
	return bBuilt;
}

bool UNibsT08MaterialLibrary::BuildMaterialPlanForContentPath(const FString& RootPath, const FNibsT08MaterialOptions& Options, FNibsT08MaterialPlan& OutPlan)
{
	const TArray<FString> AllowedRoots = GetAllowedRoots(Options);

	// 目录都不在允许根内：直接拒绝，避免误扫/误处理其它目录
	if (!RootPath.IsEmpty() && !IsAllowed(NormalizeRoot(RootPath), AllowedRoots))
	{
		OutPlan = FNibsT08MaterialPlan();
		OutPlan.ScopeName = SanitizeName(FPaths::GetCleanFilename(RootPath));
		OutPlan.SourceRoots = AllowedRoots;
		OutPlan.GeneratedRoot = Options.GeneratedRoot.IsEmpty()
			? NormalizeRoot(AllowedRoots[0]) + TEXT("/NibsT08/Generated")
			: NormalizeRoot(Options.GeneratedRoot);
		OutPlan.Message = FString::Printf(
			TEXT("目录 %s 不在允许写入根（%s）内，未做任何处理"),
			*RootPath,
			*FString::Join(AllowedRoots, TEXT(", ")));
		UE_LOG(LogNibsT08Material, Warning, TEXT("[NibsT08] %s"), *OutPlan.Message);
		return false;
	}

	TArray<FString> AssetPaths;
	if (!RootPath.IsEmpty())
	{
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FAssetData> AssetDataList;
		AssetRegistry.GetAssetsByPath(FName(*RootPath), AssetDataList, true);
		for (const FAssetData& AssetData : AssetDataList)
		{
			const UObject* Asset = AssetData.GetAsset();
			if (Cast<USkeletalMesh>(Asset) || Cast<UStaticMesh>(Asset))
			{
				AssetPaths.Add(AssetData.GetObjectPathString());
			}
		}
	}
	AssetPaths.Sort();

	OutPlan = FNibsT08MaterialPlan();
	OutPlan.ScopeName = SanitizeName(FPaths::GetCleanFilename(RootPath));
	const bool bBuilt = BuildMaterialPlan(AssetPaths, Options, OutPlan);
	if (AssetPaths.Num() == 0)
	{
		OutPlan.Message = FString::Printf(TEXT("目录下没有可处理的网格：%s（允许根：%s）"),
			*RootPath, *FString::Join(GetAllowedRoots(Options), TEXT(", ")));
	}
	return bBuilt;
}

bool UNibsT08MaterialLibrary::CreateMaterials(const FNibsT08MaterialOptions& Options, const FNibsT08MaterialPlan& Plan, FNibsT08MaterialPlan& OutPlan)
{
	OutPlan = Plan;
	const TArray<FString> AllowedRoots = GetAllowedRoots(Options);
	const FString GeneratedRoot = OutPlan.GeneratedRoot.IsEmpty()
		? NormalizeRoot(AllowedRoots[0]) + TEXT("/NibsT08/Generated")
		: NormalizeRoot(OutPlan.GeneratedRoot);

	if (!IsAllowed(GeneratedRoot, AllowedRoots))
	{
		OutPlan.Message = FString::Printf(
			TEXT("拒绝创建：输出目录 %s 不在允许写入根（%s）内"),
			*GeneratedRoot,
			*FString::Join(AllowedRoots, TEXT(", ")));
		UE_LOG(LogNibsT08Material, Warning, TEXT("[NibsT08] %s"), *OutPlan.Message);
		return false;
	}

	if (OutPlan.bExceedsVariantLimit)
	{
		OutPlan.Message = FString::Printf(
			TEXT("拒绝创建：父材质变体 %d 个，超过上限 %d，请先合并语义"),
			OutPlan.VariantCount,
			FMath::Max(Options.MaxParentVariants, 0));
		UE_LOG(LogNibsT08Material, Warning, TEXT("[NibsT08] %s"), *OutPlan.Message);
		return false;
	}

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	TArray<UPackage*> PackagesToSave;

	int32 CreatedParents = 0;
	int32 CreatedInstances = 0;

	for (FNibsT08MaterialVariant& Variant : OutPlan.Variants)
	{
		const FString ParentName = FString::Printf(TEXT("%s%s"), FlatMaterialPrefix, *Variant.VariantKey);
		Variant.ParentMaterialPath = GeneratedRoot + TEXT("/") + ParentName;

		if (AssetExists(GeneratedRoot, ParentName))
		{
			Variant.bExisted = true;
			continue;
		}

		UMaterialFactoryNew* Factory = NewObject<UMaterialFactoryNew>();
		UMaterial* Material = Cast<UMaterial>(AssetTools.CreateAsset(ParentName, GeneratedRoot, UMaterial::StaticClass(), Factory));
		if (!Material)
		{
			UE_LOG(LogNibsT08Material, Error, TEXT("[NibsT08] 创建父材质失败：%s"), *ParentName);
			continue;
		}

		ConfigureParentMaterial(Material, Variant);
		Variant.bCreated = true;
		++CreatedParents;
		PackagesToSave.AddUnique(Material->GetOutermost());
	}

	for (FNibsT08MaterialEntry& Entry : OutPlan.Entries)
	{
		Entry.MaterialPath = GeneratedRoot + TEXT("/") + Entry.MaterialName;
		if (AssetExists(GeneratedRoot, Entry.MaterialName))
		{
			Entry.bExisted = true;
			continue;
		}

		const FNibsT08MaterialVariant* Variant = OutPlan.Variants.FindByPredicate([&Entry](const FNibsT08MaterialVariant& Candidate)
		{
			return Candidate.VariantKey == Entry.VariantKey;
		});
		if (!Variant)
		{
			continue;
		}

		const FString ParentName = FString::Printf(TEXT("%s%s"), FlatMaterialPrefix, *Variant->VariantKey);
		UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *GetObjectPath(GeneratedRoot, ParentName));
		if (!Parent)
		{
			continue;
		}

		UMaterialInstanceConstantFactoryNew* Factory = NewObject<UMaterialInstanceConstantFactoryNew>();
		Factory->InitialParent = Parent;
		UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(
			AssetTools.CreateAsset(Entry.MaterialName, GeneratedRoot, UMaterialInstanceConstant::StaticClass(), Factory));
		if (!Instance)
		{
			UE_LOG(LogNibsT08Material, Error, TEXT("[NibsT08] 创建 MI 失败：%s"), *Entry.MaterialName);
			continue;
		}

		UMaterialEditingLibrary::SetMaterialInstanceVectorParameterValue(Instance, TEXT("BaseColor"), Entry.LinearColor);
		Instance->PostEditChange();
		Instance->GetOutermost()->MarkPackageDirty();
		Entry.bCreated = true;
		++CreatedInstances;
		PackagesToSave.AddUnique(Instance->GetOutermost());
	}

	if (PackagesToSave.Num() > 0)
	{
		FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave, /*bCheckDirty*/ false, /*bPromptToSave*/ false);
	}

	OutPlan.bAssetsCreated = true;
	OutPlan.Message = FString::Printf(
		TEXT("T-08.4 已生成：父材质新建 %d / 已存在 %d，纯色 MI 新建 %d / 已存在 %d。\n输出：%s"),
		CreatedParents,
		OutPlan.VariantCount - CreatedParents,
		CreatedInstances,
		OutPlan.ColorCount - CreatedInstances,
		*GeneratedRoot);
	FinalizePlanFile(OutPlan, Options);
	UE_LOG(LogNibsT08Material, Log, TEXT("[NibsT08] %s"), *OutPlan.Message);
	return true;
}

bool UNibsT08MaterialLibrary::CreateMaterialsForContentPath(const FString& RootPath, const FNibsT08MaterialOptions& Options, FNibsT08MaterialPlan& OutPlan)
{
	FNibsT08MaterialPlan Plan;
	if (!BuildMaterialPlanForContentPath(RootPath, Options, Plan))
	{
		OutPlan = Plan;
		return false;
	}
	return CreateMaterials(Options, Plan, OutPlan);
}

bool UNibsT08MaterialLibrary::CreateSandboxCopy(const FString& SourceRoot, const FString& SandboxRoot, FNibsT08SandboxResult& OutResult)
{
	OutResult = FNibsT08SandboxResult();

	const FString Source = NormalizeRoot(SourceRoot);
	FString Dest = SandboxRoot.IsEmpty()
		? FString(SandboxRootPrefix) + TEXT("/") + SanitizeName(FPaths::GetCleanFilename(Source))
		: NormalizeRoot(SandboxRoot);
	OutResult.SourceRoot = Source;
	OutResult.SandboxRoot = Dest;

	if (Source.IsEmpty() || !Source.StartsWith(TEXT("/Game/"), ESearchCase::IgnoreCase))
	{
		OutResult.Message = TEXT("源目录必须是 /Game/ 下的内容目录");
		return false;
	}
	if (IsUnderRoot(Dest, Source) || IsUnderRoot(Source, Dest))
	{
		OutResult.Message = TEXT("沙盒目录不能与源目录互相包含");
		return false;
	}

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FAssetData> AssetDataList;
	AssetRegistry.GetAssetsByPath(FName(*Source), AssetDataList, true);
	OutResult.AssetCount = AssetDataList.Num();

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	TArray<UPackage*> PackagesToSave;
	for (const FAssetData& AssetData : AssetDataList)
	{
		UObject* Asset = AssetData.GetAsset();
		if (!Asset)
		{
			++OutResult.SkippedCount;
			continue;
		}

		UObject* Copy = AssetTools.DuplicateAsset(AssetData.AssetName.ToString(), Dest, Asset);
		if (!Copy)
		{
			++OutResult.SkippedCount;
			continue;
		}
		++OutResult.CopiedCount;
		PackagesToSave.AddUnique(Copy->GetOutermost());
	}

	if (PackagesToSave.Num() > 0)
	{
		FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave, false, false);
	}

	OutResult.Message = FString::Printf(
		TEXT("T-08 测试副本：%s -> %s，共 %d 个资产，复制 %d 个，跳过 %d 个。\n源目录未改动。"),
		*Source,
		*Dest,
		OutResult.AssetCount,
		OutResult.CopiedCount,
		OutResult.SkippedCount);
	UE_LOG(LogNibsT08Material, Log, TEXT("[NibsT08] %s"), *OutResult.Message);
	return OutResult.CopiedCount > 0;
}
