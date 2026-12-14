#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "NibsT08Types.h"
#include "NibsT08SlotLayout.generated.h"

/**
 * T-08.3 材质槽重组（预演）。
 *
 * 输入：T-08.2 落盘的颜色表（缺失时按默认参数自动生成一次）+ 资产原材质槽语义。
 * 分组键 =（量化颜色，原材质槽语义），同色同语义的多个原槽合并为一个新槽；
 * 输出：每个 LOD 的新槽位布局（槽名、面数、占比、来源槽、重组前后 Section 数），
 * 落盘 Saved/NibsT08/SlotLayouts/<资产名>_slot_layout.json（同名 .csv 便于查看）。
 *
 * 预演只读：不写任何资产、不创建材质，T-08.4 才建父材质与 MI。
 */
UCLASS()
class NIBSMESHTOOLS_API UNibsT08SlotLayoutLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 为资产路径列表预演槽位布局 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.3 槽位布局：资产路径列表"))
	static bool BuildSlotLayouts(const TArray<FString>& AssetPaths, const FNibsT08SlotLayoutOptions& Options, FNibsT08SlotLayoutResult& OutResult);

	/** 预演内容浏览器选中网格的槽位布局 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.3 槽位布局：选中资产"))
	static bool BuildSlotLayoutsForSelected(const FNibsT08SlotLayoutOptions& Options, FNibsT08SlotLayoutResult& OutResult);

	/** 预演内容目录下全部网格的槽位布局 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.3 槽位布局：内容目录"))
	static bool BuildSlotLayoutsForContentPath(const FString& RootPath, const FNibsT08SlotLayoutOptions& Options, FNibsT08SlotLayoutResult& OutResult);

	/** 读取已落盘的槽位布局 JSON */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.3 槽位布局：读取 JSON"))
	static bool LoadSlotLayout(const FString& JsonPath, FNibsT08SlotLayout& OutLayout);

	/** 槽位布局输出目录（默认 Saved/NibsT08/SlotLayouts） */
	UFUNCTION(BlueprintPure, Category = "NIBS|T08", meta = (DisplayName = "T-08.3 槽位布局目录"))
	static FString GetSlotLayoutDir();

	/** 打开槽位布局目录 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.3 打开槽位布局目录"))
	static void OpenSlotLayoutDir();
};
