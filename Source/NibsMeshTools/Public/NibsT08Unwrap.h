#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "NibsT08Types.h"
#include "NibsT08Unwrap.generated.h"

/**
 * T-08.7 全部展开 + 烘焙。
 *
 * 针对「UV0 全是像素点」的怪物网格：用 xatlas 把 UV0 整体重展开成连续 UV 岛，
 * 同时把原来的外观（原材质底色贴图按旧 UV 采到的颜色）烘进一张新贴图，
 * 让网格换成「新 UV + 烘焙贴图」后外观接近原样，而 UV 变成可正常绘制/可复用的布局。
 *
 * 流程（每个网格）：
 *   1) 先按（位置, 旧 UV0）把原始 LOD 的切线回填到网格描述，避免重建时顶点被过度合并；
 *   2) UV0 全部重展开：每三角形角点独立送去 xatlas（VertexRemap 映射回角点），写回顶点实例 UV0；
 *   3) 用旧 UV 逐面采底色贴图，按新的 UV 三角形栅格化进贴图并做 padding；
 *   4) 生成 T_Baked_<名> 与父材质 M_T08_Baked_<名>（TextureSampleParameter2D -> BaseColor）；
 *   5) 按「效果区 / 其余」拆 2 个槽（材质都指向烘焙材质，效果区槽可随时换成元素材质）；
 *   6) CommitMeshDescription + 重建渲染数据 + 保存，并写 JSON 报告。
 *
 * 安全边界：只改 AllowedWriteRoot（默认 /Game/T08_Baked）下的资产，
 * 源目录 /Game/RPGMonsterWave2PBR/Mesh 不动；bApply=false 时只计算不写入。
 */
UCLASS()
class NIBSMESHTOOLS_API UNibsT08UnwrapLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 对单个网格做「全部展开 + 烘焙」 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.7 全部展开 + 烘焙：单个网格"))
	static bool BakeUVAndColors(const FString& AssetPath, const FNibsT08BakeOptions& Options, FNibsT08BakeResult& OutResult);

	/** 对内容目录（递归）下的全部骨骼网格做「全部展开 + 烘焙」 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.7 全部展开 + 烘焙：内容目录"))
	static bool BakeUVAndColorsForContentPath(const FString& RootPath, const FNibsT08BakeOptions& Options, FNibsT08BakeResult& OutResult);

	/**
	 * 划槽预览（只读）：按当前 EffectZoneColors / ColorTolerance 统计每个面的归属，
	 * 返回换皮槽 / 本体槽面数、各请求色命中数与未命中颜色。不改任何资产。
	 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.7 划槽预览（只读）"))
	static bool PreviewSpecialZone(const FString& AssetPath, const FNibsT08BakeOptions& Options, FNibsT08EffectPreview& OutPreview);

	/**
	 * 读取网格自带材质引用的底色贴图，提取主要色块（#RRGGBB）及各自在旧 UV 上占的面数，
	 * 供面板取色器点选。只读。
	 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.7 读取网格色板"))
	static bool CollectPaletteSwatches(const FString& AssetPath, int32 MaxSwatches, TArray<FString>& OutHexes, TArray<int32>& OutFaceCounts);

	/** 报告目录（Saved/NibsT08/BakeReports） */
	UFUNCTION(BlueprintPure, Category = "NIBS|T08", meta = (DisplayName = "T-08.7 报告目录"))
	static FString GetBakeReportDir();

	/** 打开报告目录 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08.7 打开报告目录"))
	static void OpenBakeReportDir();
};
