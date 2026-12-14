#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "NibsT08Types.h"
#include "NibsT08Audit.generated.h"

/**
 * T-08.1 像素 UV 与颜色审计（只读）。
 * 只读取网格描述与调色板贴图，不修改任何资产；结果写 Saved/NibsT08 下的 CSV。
 */
UCLASS()
class NIBSMESHTOOLS_API UNibsT08AuditLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 按资产路径（/Game/...）审计，SkeletalMesh 与 StaticMesh 都支持 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 审计：资产路径列表"))
	static bool AuditAssetPaths(const TArray<FString>& AssetPaths, const FNibsT08AuditOptions& Options, FNibsT08AuditResult& OutResult);

	/** 按资产对象审计 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 审计：资产对象列表"))
	static bool AuditAssets(const TArray<UObject*>& Assets, const FNibsT08AuditOptions& Options, FNibsT08AuditResult& OutResult);

	/** 按内容目录递归审计（含子目录） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 审计：内容目录"))
	static bool AuditContentPath(const FString& RootPath, const FNibsT08AuditOptions& Options, FNibsT08AuditResult& OutResult);

	/** 审计内容浏览器当前选中的资产 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 审计：内容浏览器选中项"))
	static bool AuditSelectedAssets(const FNibsT08AuditOptions& Options, FNibsT08AuditResult& OutResult);

	/** 打开审计输出目录 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 打开输出目录"))
	static void OpenAuditOutputDir();

	/** 审计输出目录（默认 Saved/NibsT08） */
	UFUNCTION(BlueprintPure, Category = "NIBS|T08", meta = (DisplayName = "T-08 输出目录"))
	static FString GetAuditOutputDir();
};
