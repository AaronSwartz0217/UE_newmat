#pragma once

#include "CoreMinimal.h"
#include "NibsT08Types.h"

#if WITH_EDITOR

#include "Widgets/SCompoundWidget.h"

class STextBlock;
class SWrapBox;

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
	TSharedPtr<STextBlock> EffectSummaryBlock;
	TSharedPtr<SWrapBox> PaletteBox;
	TArray<FString> PaletteHexes;
	TArray<int32> PaletteFaceCounts;

	void SetStatus(const FString& Message);
	void ApplyPreset(int32 PresetIndex);
	void RunBake(bool bSelection);
	void RunQuickStep(int32 StepIndex);
	bool GetCurrentContentFolder(FString& OutFolder) const;

	/** 读取内容浏览器选中的骨骼网格自带材质的底色贴图色块，供点选换皮色 */
	void ReadPaletteFromSelection();
	void RebuildPaletteUI();
	void ToggleEffectColor(const FString& Hex);
	void ClearEffectColors();
	/** 对当前选中的骨骼网格做只读划槽预览，更新统计文本 */
	void PreviewCurrentSelection(bool bQuietIfNothingSelected);
	FText GetEffectColorsText() const;
	TSharedRef<SWidget> MakeSwatchButton(const FString& Hex, int32 FaceCount);

	bool GetFirstSelectedSkeletalMeshPath(FString& OutPath) const;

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
