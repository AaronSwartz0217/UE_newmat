#include "NibsT08ColorTable.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "JsonObjectConverter.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NibsT08Audit.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogNibsT08Table, Log, All);

namespace
{
	const TCHAR* ColorTableFileSuffix = TEXT("_color_table");

	FString GetColorTableDirInternal()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NibsT08"), TEXT("ColorTables"));
	}

	FString CsvQuote(const FString& In)
	{
		return FString::Printf(TEXT("\"%s\""), *In.Replace(TEXT("\""), TEXT("\"\"")));
	}

	/** 统一成 #RRGGBB；非法返回空串（支持 #RGB 简写与不带 # 的写法） */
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

	FLinearColor HexToLinearColor(const FString& NormalizedHex)
	{
		if (NormalizedHex.Len() != 7)
		{
			return FLinearColor::Black;
		}
		const int32 R = static_cast<int32>(FParse::HexNumber(*NormalizedHex.Mid(1, 2)));
		const int32 G = static_cast<int32>(FParse::HexNumber(*NormalizedHex.Mid(3, 2)));
		const int32 B = static_cast<int32>(FParse::HexNumber(*NormalizedHex.Mid(5, 2)));
		return FLinearColor::FromSRGBColor(FColor(static_cast<uint8>(R), static_cast<uint8>(G), static_cast<uint8>(B)));
	}

	/** 自动槽名形如 T08_C01_FFAA00；用户手改的名字不会被覆盖 */
	bool IsAutoSlotName(const FString& SlotName)
	{
		if (SlotName.Len() != 14 || !SlotName.StartsWith(TEXT("T08_C")))
		{
			return false;
		}
		if (!FChar::IsDigit(SlotName[5]) || !FChar::IsDigit(SlotName[6]) || SlotName[7] != TEXT('_'))
		{
			return false;
		}
		for (int32 Index = 8; Index < 14; ++Index)
		{
			if (!FChar::IsHexDigit(SlotName[Index]))
			{
				return false;
			}
		}
		return true;
	}

	FString SanitizeFileName(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (const TCHAR Ch : In)
		{
			if (FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-'))
			{
				Out.AppendChar(Ch);
			}
			else
			{
				Out.AppendChar(TEXT('_'));
			}
		}
		return Out.IsEmpty() ? FString(TEXT("ColorTable")) : Out;
	}

	int32 IndexOfHex(const TArray<FNibsT08ColorBin>& Colors, const FString& Hex)
	{
		for (int32 Index = 0; Index < Colors.Num(); ++Index)
		{
			if (Colors[Index].Hex == Hex)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	bool LoadTableFile(const FString& JsonPath, FNibsT08ColorTable& OutTable)
	{
		FString JsonText;
		if (!FFileHelper::LoadFileToString(JsonText, *JsonPath))
		{
			UE_LOG(LogNibsT08Table, Warning, TEXT("[NibsT08] 读取颜色表失败：%s"), *JsonPath);
			return false;
		}

		OutTable = FNibsT08ColorTable();
		if (!FJsonObjectConverter::JsonObjectStringToUStruct<FNibsT08ColorTable>(JsonText, &OutTable, 0, 0))
		{
			UE_LOG(LogNibsT08Table, Warning, TEXT("[NibsT08] 颜色表 JSON 解析失败：%s"), *JsonPath);
			return false;
		}

		OutTable.JsonPath = JsonPath;
		return true;
	}

	bool SaveTableFile(const FNibsT08ColorTable& Table, const FString& JsonPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(JsonPath), true);

		TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		if (!FJsonObjectConverter::UStructToJsonObject(FNibsT08ColorTable::StaticStruct(), &Table, JsonObject))
		{
			UE_LOG(LogNibsT08Table, Error, TEXT("[NibsT08] 序列化颜色表失败：%s"), *Table.AssetPath);
			return false;
		}

		// 运行期字段不落盘，保持 JSON 干净可手改
		JsonObject->RemoveField(TEXT("JsonPath"));
		JsonObject->RemoveField(TEXT("CsvPath"));
		JsonObject->RemoveField(TEXT("Message"));

		FString JsonText;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&JsonText);
		if (!FJsonSerializer::Serialize(JsonObject, Writer))
		{
			UE_LOG(LogNibsT08Table, Error, TEXT("[NibsT08] 写出颜色表 JSON 失败：%s"), *JsonPath);
			return false;
		}

		if (!FFileHelper::SaveStringToFile(JsonText, *JsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogNibsT08Table, Error, TEXT("[NibsT08] 保存颜色表失败：%s"), *JsonPath);
			return false;
		}
		return true;
	}

	/** 按资产名推导 JSON 基路径；同名不同资产追加 8 位哈希避免互相覆盖 */
	FString ResolveTableBasePath(const FNibsT08ColorTable& Table)
	{
		const FString AssetName = Table.AssetName.IsEmpty() ? FPaths::GetBaseFilename(Table.AssetPath) : Table.AssetName;
		const FString BaseDir = GetColorTableDirInternal();
		FString BasePath = FPaths::Combine(BaseDir, SanitizeFileName(AssetName) + ColorTableFileSuffix);

		const FString CandidateJson = BasePath + TEXT(".json");
		if (IFileManager::Get().FileExists(*CandidateJson))
		{
			FNibsT08ColorTable Existing;
			if (LoadTableFile(CandidateJson, Existing) && !Existing.AssetPath.IsEmpty() && Existing.AssetPath != Table.AssetPath)
			{
				BasePath = FString::Printf(TEXT("%s_%08X"), *BasePath, FCrc::StrCrc32(*Table.AssetPath));
			}
		}
		return BasePath;
	}

	bool WriteColorTableCsv(const FNibsT08ColorTable& Table, const FString& CsvPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(CsvPath), true);

		TArray<FString> Lines;
		Lines.Add(TEXT("AssetPath,LOD,SlotName,Hex,LinearR,LinearG,LinearB,FaceCount,FaceRatio,Excluded"));
		for (const FNibsT08ColorBin& Bin : Table.Colors)
		{
			Lines.Add(FString::Printf(
				TEXT("%s,%d,%s,%s,%.5f,%.5f,%.5f,%d,%.4f,%d"),
				*CsvQuote(Table.AssetPath),
				Table.LodIndex,
				*CsvQuote(Bin.SlotName),
				*Bin.Hex,
				Bin.LinearColor.R,
				Bin.LinearColor.G,
				Bin.LinearColor.B,
				Bin.FaceCount,
				Bin.FaceRatio,
				Bin.bExcluded ? 1 : 0));
		}

		if (!FFileHelper::SaveStringArrayToFile(Lines, *CsvPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogNibsT08Table, Error, TEXT("[NibsT08] 写出颜色表 CSV 失败：%s"), *CsvPath);
			return false;
		}
		return true;
	}

	void SortColors(TArray<FNibsT08ColorBin>& Colors)
	{
		Colors.Sort([](const FNibsT08ColorBin& Left, const FNibsT08ColorBin& Right)
		{
			if (Left.FaceCount != Right.FaceCount)
			{
				return Left.FaceCount > Right.FaceCount;
			}
			return Left.Hex < Right.Hex;
		});
	}

	/**
	 * 应用人工校正并重算派生字段。
	 * 顺序：规整 Hex -> 逐条应用 Overrides -> 去空桶 -> 排序 -> 重算占比 / 槽名 / 计数。
	 */
	void ApplyOverridesInternal(FNibsT08ColorTable& Table, TArray<FString>& OutWarnings)
	{
		int32 MergedCount = 0;
		int32 ReplacedCount = 0;
		int32 ExcludedCount = 0;

		// 1. Hex 是唯一权威值，LinearColor 每次重算；自动槽名清空等重排
		for (FNibsT08ColorBin& Bin : Table.Colors)
		{
			const FString Normalized = NormalizeHex(Bin.Hex);
			if (Normalized.IsEmpty())
			{
				OutWarnings.Add(FString::Printf(TEXT("颜色 \"%s\" 的 Hex 非法（面数 %d），已忽略"), *Bin.Hex, Bin.FaceCount));
				continue;
			}
			Bin.Hex = Normalized;
			Bin.LinearColor = HexToLinearColor(Normalized);
			if (IsAutoSlotName(Bin.SlotName))
			{
				Bin.SlotName.Empty();
			}
		}
		Table.Colors.RemoveAll([](const FNibsT08ColorBin& Bin)
		{
			return NormalizeHex(Bin.Hex).IsEmpty();
		});

		// 2. 逐条应用覆盖规则
		for (const FNibsT08ColorOverride& Override : Table.Overrides)
		{
			const FString Action = Override.Action.TrimStartAndEnd().ToLower();
			if (Override.From.TrimStartAndEnd().IsEmpty() && Action.IsEmpty())
			{
				// 空行占位，直接跳过
				continue;
			}

			if (Action.IsEmpty())
			{
				OutWarnings.Add(FString::Printf(TEXT("规则 From=%s 缺少 Action"), *Override.From));
				continue;
			}

			const FString FromHex = NormalizeHex(Override.From);
			if (FromHex.IsEmpty())
			{
				OutWarnings.Add(FString::Printf(TEXT("规则 From \"%s\" 不是合法颜色"), *Override.From));
				continue;
			}

			if (Action == TEXT("exclude"))
			{
				bool bFound = false;
				for (FNibsT08ColorBin& Bin : Table.Colors)
				{
					if (Bin.Hex == FromHex && !Bin.bExcluded)
					{
						Bin.bExcluded = true;
						bFound = true;
						++ExcludedCount;
					}
				}
				if (!bFound)
				{
					OutWarnings.Add(FString::Printf(TEXT("exclude %s 没有匹配到颜色"), *FromHex));
				}
				continue;
			}

			if (Action != TEXT("merge") && Action != TEXT("replace"))
			{
				OutWarnings.Add(FString::Printf(TEXT("规则动作 \"%s\" 不支持（merge / replace / exclude）"), *Override.Action));
				continue;
			}

			const FString ToHex = NormalizeHex(Override.To);
			if (ToHex.IsEmpty())
			{
				OutWarnings.Add(FString::Printf(TEXT("%s %s 的目标色 \"%s\" 非法"), *Action, *FromHex, *Override.To));
				continue;
			}
			if (ToHex == FromHex)
			{
				continue;
			}

			if (Action == TEXT("merge"))
			{
				int32 MovedFaces = 0;
				bool bFound = false;
				TArray<FNibsT08ColorBin> Remaining;
				Remaining.Reserve(Table.Colors.Num());
				for (const FNibsT08ColorBin& Bin : Table.Colors)
				{
					if (Bin.Hex == FromHex)
					{
						MovedFaces += Bin.FaceCount;
						bFound = true;
					}
					else
					{
						Remaining.Add(Bin);
					}
				}
				if (!bFound)
				{
					OutWarnings.Add(FString::Printf(TEXT("merge %s 没有匹配到颜色"), *FromHex));
					continue;
				}
				Table.Colors = MoveTemp(Remaining);

				int32 TargetIndex = IndexOfHex(Table.Colors, ToHex);
				if (TargetIndex == INDEX_NONE)
				{
					FNibsT08ColorBin NewBin;
					NewBin.Hex = ToHex;
					NewBin.LinearColor = HexToLinearColor(ToHex);
					Table.Colors.Add(NewBin);
					TargetIndex = Table.Colors.Num() - 1;
				}
				Table.Colors[TargetIndex].FaceCount += MovedFaces;
				++MergedCount;
				continue;
			}

			// replace：From 改色成 To，撞到已有 To 时合并
			TArray<int32> FromIndices;
			for (int32 Index = 0; Index < Table.Colors.Num(); ++Index)
			{
				if (Table.Colors[Index].Hex == FromHex)
				{
					FromIndices.Add(Index);
				}
			}
			if (FromIndices.Num() == 0)
			{
				OutWarnings.Add(FString::Printf(TEXT("replace %s 没有匹配到颜色"), *FromHex));
				continue;
			}

			const int32 FirstIndex = FromIndices[0];
			int32 ExtraFaces = 0;
			for (int32 Index = 1; Index < FromIndices.Num(); ++Index)
			{
				ExtraFaces += Table.Colors[FromIndices[Index]].FaceCount;
			}
			for (int32 Index = FromIndices.Num() - 1; Index >= 1; --Index)
			{
				Table.Colors.RemoveAt(FromIndices[Index]);
			}

			FNibsT08ColorBin& Bin = Table.Colors[FirstIndex];
			Bin.Hex = ToHex;
			Bin.LinearColor = HexToLinearColor(ToHex);
			Bin.FaceCount += ExtraFaces;
			Bin.SlotName.Empty();

			int32 Duplicate = INDEX_NONE;
			for (int32 Index = 0; Index < Table.Colors.Num(); ++Index)
			{
				if (Index != FirstIndex && Table.Colors[Index].Hex == ToHex)
				{
					Duplicate = Index;
					break;
				}
			}
			if (Duplicate != INDEX_NONE)
			{
				Table.Colors[FirstIndex].FaceCount += Table.Colors[Duplicate].FaceCount;
				Table.Colors.RemoveAt(Duplicate);
			}
			++ReplacedCount;
		}

		// 3. 清掉面数为 0 的空桶（合并/替换后可能出现）
		Table.Colors.RemoveAll([](const FNibsT08ColorBin& Bin)
		{
			return Bin.FaceCount <= 0;
		});
		SortColors(Table.Colors);

		// 4. 重算占比：排除色不计入分母
		int32 ActiveFaces = 0;
		int32 ActiveColors = 0;
		int32 ExcludedBins = 0;
		for (const FNibsT08ColorBin& Bin : Table.Colors)
		{
			if (Bin.bExcluded)
			{
				++ExcludedBins;
				continue;
			}
			ActiveFaces += Bin.FaceCount;
			++ActiveColors;
		}
		for (FNibsT08ColorBin& Bin : Table.Colors)
		{
			const bool bActive = !Bin.bExcluded && ActiveFaces > 0;
			Bin.FaceRatio = bActive ? static_cast<float>(Bin.FaceCount) / static_cast<float>(ActiveFaces) : 0.f;
		}

		// 5. 稳定槽名：按面数顺序编号，用户手改过的名字保留（仍占号）
		int32 SlotIndex = 0;
		for (FNibsT08ColorBin& Bin : Table.Colors)
		{
			if (Bin.bExcluded)
			{
				Bin.SlotName.Empty();
				continue;
			}
			++SlotIndex;
			if (Bin.SlotName.IsEmpty())
			{
				Bin.SlotName = FString::Printf(TEXT("T08_C%02d_%s"), SlotIndex, *Bin.Hex.RightChop(1));
			}
		}

		Table.ColorCount = ActiveColors;
		Table.ActiveFaceCount = ActiveFaces;
		if (Table.Overrides.Num() > 0)
		{
			Table.bManualAdjusted = true;
		}

		Table.Message = FString::Printf(
			TEXT("颜色表 %s：有效颜色 %d 个（排除 %d 个），有效面 %d；规则 %d 条（合并 %d / 替换 %d / 排除 %d）"),
			*Table.AssetName,
			Table.ColorCount,
			ExcludedBins,
			Table.ActiveFaceCount,
			Table.Overrides.Num(),
			MergedCount,
			ReplacedCount,
			ExcludedCount);
		if (OutWarnings.Num() > 0)
		{
			Table.Message += FString::Printf(TEXT("；警告 %d 条：%s"), OutWarnings.Num(), *FString::Join(OutWarnings, TEXT(" | ")));
		}
	}

	/** 用一行审计结果构建颜色表（保留已有 JSON 的 Overrides / 手改名 / 排除标记） */
	bool BuildTableFromRow(const FNibsT08AuditRow& Row, const FNibsT08AuditOptions& Options, FNibsT08ColorTable& OutTable, FString& OutSkipReason)
	{
		if (Row.Colors.Num() == 0)
		{
			OutSkipReason = FString::Printf(TEXT("%s：未取到颜色（调色板 %s）"), *Row.AssetPath, *Row.PaletteUsed);
			return false;
		}

		FNibsT08ColorTable Table;
		Table.AssetPath = Row.AssetPath;
		Table.AssetName = FPaths::GetBaseFilename(Row.AssetPath);
		Table.AssetType = Row.AssetType;
		Table.PaletteTexture = Row.PaletteUsed;
		Table.ColorQuantizeTolerance = Options.ColorQuantizeTolerance;
		Table.LodIndex = 0;
		Table.TotalFaces = Row.LODs.Num() > 0 ? Row.LODs[0].TriangleCount : 0;
		Table.PixelFaceRatio = Row.PixelFaceRatio;
		Table.Verdict = Row.Verdict;
		Table.Colors = Row.Colors;

		const FString BasePath = ResolveTableBasePath(Table);
		const FString JsonPath = BasePath + TEXT(".json");
		const FString CsvPath = BasePath + TEXT(".csv");

		FNibsT08ColorTable Existing;
		if (IFileManager::Get().FileExists(*JsonPath) && LoadTableFile(JsonPath, Existing) && Existing.AssetPath == Table.AssetPath)
		{
			Table.Overrides = Existing.Overrides;
			Table.bManualAdjusted = Existing.bManualAdjusted;
			for (FNibsT08ColorBin& Bin : Table.Colors)
			{
				for (const FNibsT08ColorBin& OldBin : Existing.Colors)
				{
					if (NormalizeHex(OldBin.Hex) == Bin.Hex)
					{
						if (!IsAutoSlotName(OldBin.SlotName))
						{
							Bin.SlotName = OldBin.SlotName;
						}
						Bin.bExcluded = OldBin.bExcluded;
						break;
					}
				}
			}
		}

		TArray<FString> Warnings;
		ApplyOverridesInternal(Table, Warnings);

		Table.JsonPath = JsonPath;
		Table.CsvPath = CsvPath;
		if (!SaveTableFile(Table, JsonPath))
		{
			OutSkipReason = FString::Printf(TEXT("%s：写 JSON 失败（%s）"), *Table.AssetPath, *JsonPath);
			return false;
		}
		WriteColorTableCsv(Table, CsvPath);

		Table.Message += FString::Printf(TEXT("\nJSON：%s"), *JsonPath);
		OutTable = Table;
		return true;
	}

	void BuildTablesFromAudit(const FNibsT08AuditResult& AuditResult, const FNibsT08AuditOptions& Options, FNibsT08ColorTableResult& OutResult)
	{
		OutResult = FNibsT08ColorTableResult();
		OutResult.OutputDir = GetColorTableDirInternal();

		if (AuditResult.Rows.Num() == 0)
		{
			OutResult.Message = FString::Printf(TEXT("T-08.2 颜色表：没有审计到可用网格。%s"), *AuditResult.Message);
			UE_LOG(LogNibsT08Table, Warning, TEXT("[NibsT08] %s"), *OutResult.Message);
			return;
		}

		TArray<FString> SkipReasons;
		for (const FNibsT08AuditRow& Row : AuditResult.Rows)
		{
			FNibsT08ColorTable Table;
			FString SkipReason;
			if (BuildTableFromRow(Row, Options, Table, SkipReason))
			{
				OutResult.Tables.Add(Table);
				OutResult.TotalColorCount += Table.ColorCount;
			}
			else
			{
				++OutResult.SkippedCount;
				SkipReasons.Add(SkipReason);
			}
		}
		OutResult.TableCount = OutResult.Tables.Num();

		OutResult.Message = FString::Printf(
			TEXT("T-08.2 颜色表：生成 %d 个，跳过 %d 个，有效颜色合计 %d 个。\n目录：%s"),
			OutResult.TableCount,
			OutResult.SkippedCount,
			OutResult.TotalColorCount,
			*OutResult.OutputDir);
		if (SkipReasons.Num() > 0)
		{
			OutResult.Message += TEXT("\n跳过明细：\n") + FString::Join(SkipReasons, TEXT("\n"));
		}

		UE_LOG(LogNibsT08Table, Log, TEXT("[NibsT08] %s"), *OutResult.Message);
	}
}

// ----------------------------------------------------------------------
// 对外入口
// ----------------------------------------------------------------------

bool UNibsT08ColorTableLibrary::BuildColorTables(const TArray<FString>& AssetPaths, const FNibsT08AuditOptions& Options, FNibsT08ColorTableResult& OutResult)
{
	FNibsT08AuditOptions AuditOptions = Options;
	AuditOptions.bWriteCsv = false;

	FNibsT08AuditResult AuditResult;
	UNibsT08AuditLibrary::AuditAssetPaths(AssetPaths, AuditOptions, AuditResult);
	BuildTablesFromAudit(AuditResult, Options, OutResult);
	return OutResult.TableCount > 0;
}

bool UNibsT08ColorTableLibrary::BuildColorTablesForSelected(const FNibsT08AuditOptions& Options, FNibsT08ColorTableResult& OutResult)
{
	FNibsT08AuditOptions AuditOptions = Options;
	AuditOptions.bWriteCsv = false;

	FNibsT08AuditResult AuditResult;
	UNibsT08AuditLibrary::AuditSelectedAssets(AuditOptions, AuditResult);
	BuildTablesFromAudit(AuditResult, Options, OutResult);
	return OutResult.TableCount > 0;
}

bool UNibsT08ColorTableLibrary::BuildColorTablesForContentPath(const FString& RootPath, const FNibsT08AuditOptions& Options, FNibsT08ColorTableResult& OutResult)
{
	FNibsT08AuditOptions AuditOptions = Options;
	AuditOptions.bWriteCsv = false;

	FNibsT08AuditResult AuditResult;
	UNibsT08AuditLibrary::AuditContentPath(RootPath, AuditOptions, AuditResult);
	BuildTablesFromAudit(AuditResult, Options, OutResult);
	return OutResult.TableCount > 0;
}

bool UNibsT08ColorTableLibrary::LoadColorTable(const FString& JsonPath, FNibsT08ColorTable& OutTable)
{
	OutTable = FNibsT08ColorTable();
	return LoadTableFile(JsonPath, OutTable);
}

bool UNibsT08ColorTableLibrary::SaveColorTable(const FNibsT08ColorTable& Table, bool bExportCsv, FString& OutJsonPath)
{
	FString BasePath = Table.JsonPath;
	if (BasePath.IsEmpty())
	{
		BasePath = ResolveTableBasePath(Table);
	}
	else
	{
		BasePath.RemoveFromEnd(TEXT(".json"));
	}

	const FString JsonPath = BasePath + TEXT(".json");
	if (!SaveTableFile(Table, JsonPath))
	{
		OutJsonPath.Empty();
		return false;
	}

	if (bExportCsv)
	{
		WriteColorTableCsv(Table, BasePath + TEXT(".csv"));
	}

	OutJsonPath = JsonPath;
	return true;
}

bool UNibsT08ColorTableLibrary::ExportColorTableCsv(const FNibsT08ColorTable& Table, FString& OutCsvPath)
{
	const FString CsvPath = Table.CsvPath.IsEmpty()
		? ResolveTableBasePath(Table) + TEXT(".csv")
		: Table.CsvPath;
	if (!WriteColorTableCsv(Table, CsvPath))
	{
		OutCsvPath.Empty();
		return false;
	}
	OutCsvPath = CsvPath;
	return true;
}

void UNibsT08ColorTableLibrary::ApplyColorTableOverrides(const FNibsT08ColorTable& Table, FNibsT08ColorTable& OutTable)
{
	OutTable = Table;
	TArray<FString> Warnings;
	ApplyOverridesInternal(OutTable, Warnings);
}

bool UNibsT08ColorTableLibrary::ApplyColorTableOverridesFromFile(const FString& JsonPath, bool bSaveAfterApply, FNibsT08ColorTable& OutTable)
{
	OutTable = FNibsT08ColorTable();
	if (!LoadTableFile(JsonPath, OutTable))
	{
		return false;
	}

	TArray<FString> Warnings;
	ApplyOverridesInternal(OutTable, Warnings);

	OutTable.JsonPath = JsonPath;
	FString CsvPath = JsonPath;
	CsvPath.RemoveFromEnd(TEXT(".json"));
	OutTable.CsvPath = CsvPath + TEXT(".csv");

	if (bSaveAfterApply && !SaveTableFile(OutTable, JsonPath))
	{
		return false;
	}
	WriteColorTableCsv(OutTable, OutTable.CsvPath);

	OutTable.Message += FString::Printf(TEXT("\nJSON：%s"), *JsonPath);
	return true;
}

bool UNibsT08ColorTableLibrary::ApplyColorTableOverridesInDir(const FString& DirPath, bool bSaveAfterApply, FNibsT08ColorTableResult& OutResult)
{
	OutResult = FNibsT08ColorTableResult();
	const FString Dir = DirPath.IsEmpty() ? GetColorTableDirInternal() : DirPath;
	OutResult.OutputDir = Dir;

	TArray<FString> JsonFiles;
	IFileManager::Get().FindFiles(JsonFiles, *FPaths::Combine(Dir, TEXT("*.json")), true, false);
	JsonFiles.Sort();

	TArray<FString> FailReasons;
	for (const FString& FileName : JsonFiles)
	{
		const FString JsonPath = FPaths::Combine(Dir, FileName);
		FNibsT08ColorTable Table;
		if (ApplyColorTableOverridesFromFile(JsonPath, bSaveAfterApply, Table))
		{
			OutResult.Tables.Add(Table);
			OutResult.TotalColorCount += Table.ColorCount;
		}
		else
		{
			++OutResult.SkippedCount;
			FailReasons.Add(JsonPath);
		}
	}
	OutResult.TableCount = OutResult.Tables.Num();

	OutResult.Message = FString::Printf(
		TEXT("T-08.2 颜色表校正：处理 %d 个，失败 %d 个，有效颜色合计 %d 个。\n目录：%s"),
		OutResult.TableCount,
		OutResult.SkippedCount,
		OutResult.TotalColorCount,
		*Dir);
	if (FailReasons.Num() > 0)
	{
		OutResult.Message += TEXT("\n失败明细：\n") + FString::Join(FailReasons, TEXT("\n"));
	}

	UE_LOG(LogNibsT08Table, Log, TEXT("[NibsT08] %s"), *OutResult.Message);
	return OutResult.TableCount > 0;
}

FString UNibsT08ColorTableLibrary::GetColorTableDir()
{
	return GetColorTableDirInternal();
}

void UNibsT08ColorTableLibrary::OpenColorTableDir()
{
	const FString Dir = GetColorTableDirInternal();
	IFileManager::Get().MakeDirectory(*Dir, true);
	FPlatformProcess::ExploreFolder(*Dir);
}
