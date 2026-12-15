#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "NibsT08GeoAudit.generated.h"

/**
 * 只读几何审计：把骨骼网格的网格描述与渲染数据里的法线 / 顶点色统计成 JSON 字符串。
 * 用于核对烘焙前后「原始法线与顶点色渐变」是否保留。
 */
UCLASS()
class NIBSMESHTOOLS_API UNibsT08GeoAuditLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 审计单个骨骼网格（不修改任何资产），返回 JSON 文本 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 几何审计：单个网格"))
	static FString AuditMesh(const FString& AssetPath);

	/** 审计内容目录下的全部骨骼网格，返回 JSON 文本 */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 几何审计：内容目录"))
	static FString AuditContentPath(const FString& RootPath);

	/** 对比两个网格的渲染法线（按位置配对，返回角度差统计 JSON，只读） */
	UFUNCTION(BlueprintCallable, Category = "NIBS|T08", meta = (DisplayName = "T-08 法线对比：两个网格"))
	static FString CompareRenderNormals(const FString& AssetPathA, const FString& AssetPathB);
};
