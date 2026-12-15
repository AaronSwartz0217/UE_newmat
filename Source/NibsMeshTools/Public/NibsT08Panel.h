#pragma once

#include "CoreMinimal.h"
#include "NibsT08Types.h"

#if WITH_EDITOR

#include "Widgets/SCompoundWidget.h"

class STextBlock;

/**
 * NIBS T-08 便捷面板（可停靠标签页）。
 * 把「展开 + 烘焙」「颜色边界」「分材质阶段」「报告入口」集中成一排可点击按钮，
 * 参数与预设立即生效，执行结果写到底部状态区。
 */
class SNibsT08Panel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNibsT08Panel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FNibsT08BakeOptions Options;
	TSharedPtr<STextBlock> StatusBlock;

	void SetStatus(const FString& Message);
	void ApplyPreset(int32 PresetIndex);
	void RunBake(bool bSelection);
	void RunQuickStep(int32 StepIndex);
	bool GetCurrentContentFolder(FString& OutFolder) const;

	TSharedRef<SWidget> MakeIntRow(const FString& Label, int32 FNibsT08BakeOptions::* Member, int32 Min, int32 Max);
	TSharedRef<SWidget> MakeFloatRow(const FString& Label, float FNibsT08BakeOptions::* Member, float Min, float Max);
	TSharedRef<SWidget> MakeBoolRow(const FString& Label, bool FNibsT08BakeOptions::* Member, const FString& Tip);
	TSharedRef<SWidget> MakeTextRow(const FString& Label, FString FNibsT08BakeOptions::* Member, const FString& Tip);
	TSharedRef<SWidget> MakeActionButton(const FString& Label, const FString& Tip, TFunction<void()> OnClick);
};

namespace NibsT08Panel
{
	/** 面板标签页 ID */
	FName GetTabId();
	/** 打开（或聚焦）便捷面板 */
	void OpenPanel();
}

#endif // WITH_EDITOR
