#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "NibsT08Types.h"
#include "NibsT08Material.generated.h"

/**
 * T-08.4 父材质与纯色 MI。
 *
 * 方案：一个纯色父材质（按混合模式 + 双面最多 3 个变体）+ 每个唯一颜色一个 MI，
 * MI 在批次内全局去重；父材质暴露 BaseColor（非 Opaque 额外暴露 Opacity）参数。
 *
 * 输入是 T-08.3 的槽位布局（自动补齐缺失的颜色表/布局），输出是
 * Saved/NibsT08/MaterialPlans/<计划名>_material_plan.json 以及可选的资产：
 * <GeneratedRoot>/M_NibsFlat_<变体> 与 <GeneratedRoot>/MI_Flat_<HEX>[_<变体>]。
 *
 * 安全边界（用户要求）：只允许写 /Game/RPGMonsterWave2PBR（可被 Options.AllowedRoots 覆盖），
 * 输出目录不在允许根内时直接拒绝创建；预演（bCreateAssets=false）不写任何资产。
 * 创建只新增资产，不改动已有网格/材质/特效。
 */
UCLASS()
class NIBSMESHTOOLS_API UNibsT08MaterialLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 为资产路径列表生成材质方案（预演，不建资产） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.4 材质方案：资产路径列表"))
	static bool BuildMaterialPlan(const TArray<FString>& AssetPaths, const FNibsT08MaterialOptions& Options, FNibsT08MaterialPlan& OutPlan);

	/** 为内容浏览器选中网格生成材质方案（预演） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.4 材质方案：选中资产"))
	static bool BuildMaterialPlanForSelected(const FNibsT08MaterialOptions& Options, FNibsT08MaterialPlan& OutPlan);

	/** 为内容目录生成材质方案（预演） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.4 材质方案：内容目录"))
	static bool BuildMaterialPlanForContentPath(const FString& RootPath, const FNibsT08MaterialOptions& Options, FNibsT08MaterialPlan& OutPlan);

	/** 按方案创建父材质与 MI（只新增资产，输出目录必须在允许根内） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.4 生成纯色材质"))
	static bool CreateMaterials(const FNibsT08MaterialOptions& Options, const FNibsT08MaterialPlan& Plan, FNibsT08MaterialPlan& OutPlan);

	/** 生成方案并立即创建（菜单一键用） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.4 生成纯色材质：内容目录"))
	static bool CreateMaterialsForContentPath(const FString& RootPath, const FNibsT08MaterialOptions& Options, FNibsT08MaterialPlan& OutPlan);

	/** 复制测试副本：把源目录资产复制到沙盒目录，供实验使用（不动源目录） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 复制测试副本"))
	static bool CreateSandboxCopy(const FString& SourceRoot, const FString& SandboxRoot, FNibsT08SandboxResult& OutResult);

	/** 允许写入的根目录（Options 为空时读 Saved/NibsT08/allowed_roots.txt，再退回默认 /Game/RPGMonsterWave2PBR） */
	UFUNCTION(BlueprintPure, Category = "NIBS|T08", meta = (DisplayName = "T-08 允许写入的根目录"))
	static TArray<FString> GetAllowedRoots(const FNibsT08MaterialOptions& Options);

	/** 允许写入根配置文件路径（Saved/NibsT08/allowed_roots.txt） */
	UFUNCTION(BlueprintPure, Category = "NIBS|T08", meta = (DisplayName = "T-08 允许写入根配置文件"))
	static FString GetAllowedRootsConfigPath();

	/** 打开（不存在则按默认内容创建）允许写入根配置文件，返回文件路径 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 编辑允许写入根"))
	static FString OpenAllowedRootsConfig();

	/** 材质方案输出目录（Saved/NibsT08/MaterialPlans） */
	UFUNCTION(BlueprintPure, Category = "NIBS|T08", meta = (DisplayName = "T-08.4 材质方案目录"))
	static FString GetMaterialPlanDir();

	/** 打开材质方案目录 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.4 打开材质方案目录"))
	static void OpenMaterialPlanDir();
};
