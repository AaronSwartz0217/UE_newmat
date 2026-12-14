#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "NibsT08Types.h"
#include "NibsT08ColorTable.generated.h"

/**
 * T-08.2 颜色表：把 T-08.1 审计出的颜色落盘成可手改 JSON，并支持人工校正。
 *
 * 落盘位置：Saved/NibsT08/ColorTables/<资产名>_color_table.json（同名 .csv 便于查看）
 * 同名不同路径的资产会追加 8 位哈希，避免互相覆盖。
 *
 * 工作流：
 *   1. 生成颜色表（选中资产 / 当前目录）
 *   2. 手工编辑 JSON 的 Colors（改名、排除）与 Overrides（merge / replace / exclude）
 *   3. 应用校正：按 Hex 重算颜色数、面占比、稳定槽名，并回写 JSON/CSV
 *
 * 本模块只读写 JSON/CSV，不修改任何资产。
 */
UCLASS()
class NIBSMESHTOOLS_API UNibsT08ColorTableLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 为资产路径列表生成颜色表，保留已有 JSON 中的人工校正 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：资产路径列表"))
	static bool BuildColorTables(const TArray<FString>& AssetPaths, const FNibsT08AuditOptions& Options, FNibsT08ColorTableResult& OutResult);

	/** 为内容浏览器选中的网格生成颜色表 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：选中资产"))
	static bool BuildColorTablesForSelected(const FNibsT08AuditOptions& Options, FNibsT08ColorTableResult& OutResult);

	/** 为内容目录（递归）下全部网格生成颜色表 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：内容目录"))
	static bool BuildColorTablesForContentPath(const FString& RootPath, const FNibsT08AuditOptions& Options, FNibsT08ColorTableResult& OutResult);

	/** 读取单个 JSON 颜色表（不做校正，原样返回） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：读取 JSON"))
	static bool LoadColorTable(const FString& JsonPath, FNibsT08ColorTable& OutTable);

	/** 保存颜色表 JSON；按资产名推导路径，可选同时导出 CSV */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：保存 JSON"))
	static bool SaveColorTable(const FNibsT08ColorTable& Table, bool bExportCsv, FString& OutJsonPath);

	/** 导出颜色表 CSV */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：导出 CSV"))
	static bool ExportColorTableCsv(const FNibsT08ColorTable& Table, FString& OutCsvPath);

	/** 应用 Overrides 并重算颜色数/占比/槽名（纯计算，不落盘） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：应用校正"))
	static void ApplyColorTableOverrides(const FNibsT08ColorTable& Table, FNibsT08ColorTable& OutTable);

	/** 读取 JSON、应用校正，可选回写 JSON 与 CSV */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：读取并应用校正"))
	static bool ApplyColorTableOverridesFromFile(const FString& JsonPath, bool bSaveAfterApply, FNibsT08ColorTable& OutTable);

	/** 对目录下全部 *_color_table.json 应用校正 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表：目录内全部校正"))
	static bool ApplyColorTableOverridesInDir(const FString& DirPath, bool bSaveAfterApply, FNibsT08ColorTableResult& OutResult);

	/** 颜色表目录（默认 Saved/NibsT08/ColorTables） */
	UFUNCTION(BlueprintPure, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 颜色表目录"))
	static FString GetColorTableDir();

	/** 打开颜色表目录 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.2 打开颜色表目录"))
	static void OpenColorTableDir();

	/** 按资产路径找已落盘的颜色表 JSON（不存在返回空串）；命名规则与生成时一致 */
	static FString FindColorTableJsonPath(const FString& AssetPath);

	/** 读取资产对应的颜色表 JSON（不做校正） */
	static bool LoadColorTableForAsset(const FString& AssetPath, FNibsT08ColorTable& OutTable);
};
