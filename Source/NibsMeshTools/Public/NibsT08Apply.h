#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "NibsT08Types.h"
#include "NibsT08Apply.generated.h"

/**
 * T-08.5 材质槽重建（把颜色表真正落到网格上）。
 *
 * 做三件事：
 *   1) 逐面按旧 UV0 从调色板取色，归到颜色表里的最近色；
 *   2) 按（颜色，原材质槽语义）重建网格描述的 PolygonGroup 与材质槽，槽名与 T-08.3 预演一致；
 *   3) 每个槽挂对应的纯色 MI（T-08.4 生成），然后 CommitMeshDescription + 重建渲染数据 + 保存。
 *
 * 安全边界：
 *   - 默认 bApply=false，只探测不写；真正的写入还必须让资产落在 SandboxRoot（默认 /Game/NibsT08Sandbox）下，
 *     即只在测试副本上做实验，源目录 /Game/RPGMonsterWave2PBR 不动；
 *   - 同时要求资产在允许写入根内（Options.AllowedRoots / allowed_roots.txt）；
 *   - 只改几何槽位与材质引用，不动骨骼、动画、贴图与特效资产。
 */
UCLASS()
class NIBSMESHTOOLS_API UNibsT08ApplyLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 探测一组网格：报告能否重建槽位、颜色来源、匹配比例，不写任何资产 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.5 槽位重建探测：资产路径列表"))
	static bool ProbeSlotRebuild(const TArray<FString>& AssetPaths, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult);

	/** 探测内容目录下的网格（只读） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.5 槽位重建探测：内容目录"))
	static bool ProbeSlotRebuildForContentPath(const FString& RootPath, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult);

	/** 探测内容浏览器选中网格（只读） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.5 槽位重建探测：选中资产"))
	static bool ProbeSlotRebuildForSelected(const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult);

	/** 真正重建槽位并提交保存（必须在沙盒根内；Options.bApply 会被强制置 true） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.5 应用纯色槽位"))
	static bool ApplySlotRebuild(const TArray<FString>& AssetPaths, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult);

	/** 同上的内容目录版本 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.5 应用纯色槽位：内容目录"))
	static bool ApplySlotRebuildForContentPath(const FString& RootPath, const FNibsT08ApplyOptions& Options, FNibsT08ApplyResult& OutResult);

	/** 双区域：效果区一个槽、其余一个槽（材质默认沿用原材质）；bApply=false 只探测 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.6 双区域拆分：内容目录"))
	static bool ApplyDualZoneForContentPath(const FString& RootPath, const TArray<FString>& EffectZoneColors,
		const FString& EffectSlotName, const FString& BaseSlotName, bool bApply, FNibsT08ApplyResult& OutResult);

	/** 报告目录（Saved/NibsT08/ApplyReports） */
	UFUNCTION(BlueprintPure, Category = "NIBS|T08", meta = (DisplayName = "T-08.5 报告目录"))
	static FString GetApplyReportDir();

	/** 打开报告目录 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.5 打开报告目录"))
	static void OpenApplyReportDir();
};
