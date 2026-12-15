#include "NibsT08Panel.h"

#if WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "ContentBrowserModule.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "IContentBrowserSingleton.h"
#include "Modules/ModuleManager.h"
#include "NibsT08Apply.h"
#include "NibsT08Audit.h"
#include "NibsT08ColorTable.h"
#include "NibsT08Internal.h"
#include "NibsT08Material.h"
#include "NibsT08Unwrap.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NibsT08Panel"

namespace
{
	const FName GNibsT08PanelTabId(TEXT("NibsT08Panel"));

	TSharedRef<SWidget> MakeSectionTitle(const FString& Title)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Title))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11));
	}
}

FName NibsT08Panel::GetTabId()
{
	return GNibsT08PanelTabId;
}

void NibsT08Panel::OpenPanel()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(GNibsT08PanelTabId));
}

void SNibsT08Panel::SetStatus(const FString& Message)
{
	if (StatusBlock.IsValid())
	{
		StatusBlock->SetText(FText::FromString(Message));
	}
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().PumpMessages();
	}
}

bool SNibsT08Panel::GetCurrentContentFolder(FString& OutFolder) const
{
	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	TArray<FString> CurrentPaths;
	ContentBrowserModule.Get().GetSelectedPathViewFolders(CurrentPaths);
	if (CurrentPaths.Num() == 0)
	{
		return false;
	}
	OutFolder = CurrentPaths[0];
	return true;
}

void SNibsT08Panel::ApplyPreset(int32 PresetIndex)
{
	switch (PresetIndex)
	{
	case 0: // 现版 d8r3
		Options.bBakeCoverageSampling = false;
		Options.BakeSmoothEdgeDelta = 8;
		Options.BakeSmoothRadius = 3;
		SetStatus(TEXT("已应用预设：现版（原采样 + 众数门，边界 delta 8 / radius 3，与 xxxxbaked 一致）"));
		break;
	case 1: // 均衡 d3r3
		Options.bBakeCoverageSampling = false;
		Options.BakeSmoothEdgeDelta = 3;
		Options.BakeSmoothRadius = 3;
		SetStatus(TEXT("已应用预设：均衡（原采样，边界 delta 3 / radius 3，相近色硬线可化开）"));
		break;
	case 2: // 柔化 d3r5
		Options.bBakeCoverageSampling = false;
		Options.BakeSmoothEdgeDelta = 3;
		Options.BakeSmoothRadius = 5;
		SetStatus(TEXT("已应用预设：柔化（原采样，边界 delta 3 / radius 5，过渡更宽）"));
		break;
	case 3: // 覆盖率采样 s1
		Options.bBakeCoverageSampling = true;
		Options.BakeCoverageSubsamples = 4;
		Options.BakeSmoothEdgeDelta = 3;
		Options.BakeSmoothRadius = 1;
		SetStatus(TEXT("已应用预设：覆盖率采样 s1（4×4 双线性 + delta 3 / radius 1，过渡来自真实覆盖比例）"));
		break;
	case 4: // 覆盖率采样 s2
		Options.bBakeCoverageSampling = true;
		Options.BakeCoverageSubsamples = 4;
		Options.BakeSmoothEdgeDelta = 3;
		Options.BakeSmoothRadius = 2;
		SetStatus(TEXT("已应用预设：覆盖率采样 s2（4×4 双线性 + delta 3 / radius 2，略柔）"));
		break;
	case 5: // 最终（换皮）
		Options.bBakeCoverageSampling = true;
		Options.BakeCoverageSubsamples = 4;
		Options.BakeSmoothEdgeDelta = 3;
		Options.BakeSmoothRadius = 2;
		Options.bDualZone = true;
		Options.SpecialSlotIndex = 1;
		Options.ColorTolerance = 8;
		SetStatus(TEXT("已应用预设：最终（覆盖率采样 4×4 + delta 3 / radius 2、容差 8；槽 0 本体 / 槽 1 换皮）"));
		break;
	default:
		break;
	}
}

bool SNibsT08Panel::GetFirstSelectedSkeletalMeshPath(FString& OutPath) const
{
	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	TArray<FAssetData> SelectedAssets;
	ContentBrowserModule.Get().GetSelectedAssets(SelectedAssets);
	for (const FAssetData& AssetData : SelectedAssets)
	{
		if (Cast<USkeletalMesh>(AssetData.GetAsset()))
		{
			OutPath = AssetData.GetObjectPathString();
			return true;
		}
	}
	return false;
}

TSharedRef<SWidget> SNibsT08Panel::MakeSwatchButton(const FString& Hex, int32 FaceCount)
{
	const FLinearColor Color = NibsT08::HexToLinearColor(Hex);
	const float Luma = 0.2126f * Color.R + 0.7152f * Color.G + 0.0722f * Color.B;
	const FLinearColor TextColor = Luma > 0.32f ? FLinearColor(0.02f, 0.02f, 0.02f, 1.f) : FLinearColor(0.95f, 0.95f, 0.95f, 1.f);
	const bool bSelected = Options.EffectZoneColors.Contains(Hex);
	const FString Label = FString::Printf(TEXT("%s%s · %d"), bSelected ? TEXT("[已选] ") : TEXT(""), *Hex, FaceCount);
	return SNew(SButton)
		.ButtonStyle(FCoreStyle::Get(), "NoBorder")
		.ToolTipText(FText::FromString(FString::Printf(TEXT("%s：旧 UV 上占 %d 面；点击加入 / 移出换皮色"), *Hex, FaceCount)))
		.OnClicked_Lambda([this, Hex]()
		{
			ToggleEffectColor(Hex);
			return FReply::Handled();
		})
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FSlateColor(Color))
			.Padding(FMargin(8.f, 4.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.ColorAndOpacity(FSlateColor(TextColor))
			]
		];
}

void SNibsT08Panel::RebuildPaletteUI()
{
	if (!PaletteBox.IsValid())
	{
		return;
	}
	PaletteBox->ClearChildren();
	for (int32 Index = 0; Index < PaletteHexes.Num(); ++Index)
	{
		PaletteBox->AddSlot()
		.Padding(0, 0, 4, 4)
		[
			MakeSwatchButton(PaletteHexes[Index], PaletteFaceCounts.IsValidIndex(Index) ? PaletteFaceCounts[Index] : 0)
		];
	}
}

FText SNibsT08Panel::GetEffectColorsText() const
{
	if (Options.EffectZoneColors.Num() == 0)
	{
		return FText::FromString(TEXT("（空 → 自动取面数最多的颜色）"));
	}
	return FText::FromString(FString::Join(Options.EffectZoneColors, TEXT(", ")));
}

void SNibsT08Panel::PreviewCurrentSelection(bool bQuietIfNothingSelected)
{
	FString Path;
	if (!GetFirstSelectedSkeletalMeshPath(Path))
	{
		if (EffectSummaryBlock.IsValid())
		{
			EffectSummaryBlock->SetText(FText::FromString(TEXT("换皮色：") + GetEffectColorsText().ToString() + TEXT("\n（内容浏览器没有选中骨骼网格，无法预览）")));
		}
		if (!bQuietIfNothingSelected)
		{
			SetStatus(TEXT("先在内容浏览器选中一个骨骼网格"));
		}
		return;
	}

	FNibsT08EffectPreview Preview;
	FString Summary = TEXT("换皮色：") + GetEffectColorsText().ToString();
	if (UNibsT08UnwrapLibrary::PreviewSpecialZone(Path, Options, Preview))
	{
		Summary += TEXT("\n") + Preview.Message;
	}
	else
	{
		Summary += TEXT("\n预览失败：") + Preview.Message;
	}
	if (EffectSummaryBlock.IsValid())
	{
		EffectSummaryBlock->SetText(FText::FromString(Summary));
	}
}

void SNibsT08Panel::ToggleEffectColor(const FString& Hex)
{
	FString Normalized = NibsT08::NormalizeHex(Hex);
	if (Normalized.IsEmpty())
	{
		return;
	}
	Normalized.ToUpperInline();
	if (Options.EffectZoneColors.Contains(Normalized))
	{
		Options.EffectZoneColors.Remove(Normalized);
	}
	else
	{
		Options.EffectZoneColors.Add(Normalized);
	}
	RebuildPaletteUI();
	PreviewCurrentSelection(true);
	SetStatus(FString::Printf(TEXT("换皮色：%s"), *GetEffectColorsText().ToString()));
}

void SNibsT08Panel::ClearEffectColors()
{
	Options.EffectZoneColors.Reset();
	RebuildPaletteUI();
	PreviewCurrentSelection(true);
	SetStatus(TEXT("已清空换皮色：将自动取面数最多的颜色作为换皮色（换主色）"));
}

void SNibsT08Panel::ReadPaletteFromSelection()
{
	FString Path;
	if (!GetFirstSelectedSkeletalMeshPath(Path))
	{
		SetStatus(TEXT("先在内容浏览器选中一个骨骼网格（网格自带材质需引用了底色贴图）"));
		return;
	}
	PaletteHexes.Reset();
	PaletteFaceCounts.Reset();
	if (!UNibsT08UnwrapLibrary::CollectPaletteSwatches(Path, 32, PaletteHexes, PaletteFaceCounts))
	{
		RebuildPaletteUI();
		SetStatus(FString::Printf(TEXT("%s：读取色板失败（网格自带材质里没有可读的底色贴图）"), *FPaths::GetBaseFilename(Path)));
		return;
	}
	RebuildPaletteUI();
	PreviewCurrentSelection(true);
	SetStatus(FString::Printf(TEXT("已读取 %s 的色板：%d 个色块；点击色块加入/移出换皮色，再点「预览划槽」或直接烘焙"),
		*FPaths::GetBaseFilename(Path), PaletteHexes.Num()));
}

void SNibsT08Panel::RunBake(bool bSelection)
{
	Options.bApply = true;
	Options.bSaveAssets = true;

	if (Options.AllowedWriteRoot.IsEmpty() || !Options.AllowedWriteRoot.StartsWith(TEXT("/Game/")))
	{
		SetStatus(TEXT("允许写入根必须是 /Game/ 下的目录（例如 /Game/NibsFFFFFFFFFFFFFFFFFFF）"));
		return;
	}

	if (bSelection)
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FAssetData> SelectedAssets;
		ContentBrowserModule.Get().GetSelectedAssets(SelectedAssets);

		TArray<FString> Lines;
		for (const FAssetData& AssetData : SelectedAssets)
		{
			if (!Cast<USkeletalMesh>(AssetData.GetAsset()))
			{
				continue;
			}
			SetStatus(FString::Printf(TEXT("正在烘焙 %s …"), *AssetData.AssetName.ToString()));
			FNibsT08BakeResult Result;
			const bool bDone = UNibsT08UnwrapLibrary::BakeUVAndColors(AssetData.GetObjectPathString(), Options, Result);
			Lines.Add(Result.Message.IsEmpty()
				? FString::Printf(TEXT("%s：%s"), *AssetData.AssetName.ToString(), bDone ? TEXT("完成") : TEXT("失败"))
				: Result.Message);
		}
		SetStatus(Lines.Num() > 0 ? FString::Join(Lines, TEXT("\n")) : TEXT("内容浏览器没有选中 SkeletalMesh"));
	}
	else
	{
		FString Folder;
		if (!GetCurrentContentFolder(Folder))
		{
			SetStatus(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}
		SetStatus(FString::Printf(TEXT("正在烘焙当前目录 %s …"), *Folder));
		FNibsT08BakeResult Result;
		UNibsT08UnwrapLibrary::BakeUVAndColorsForContentPath(Folder, Options, Result);
		SetStatus(Result.Message.IsEmpty() ? TEXT("烘焙结束（无消息）") : Result.Message);
	}
}

void SNibsT08Panel::RunQuickStep(int32 StepIndex)
{
	FString Folder;
	if (!GetCurrentContentFolder(Folder))
	{
		SetStatus(TEXT("内容浏览器左侧目录树没有选中目录"));
		return;
	}

	switch (StepIndex)
	{
	case 0: // 审计当前目录
	{
		FNibsT08AuditOptions AuditOptions;
		FNibsT08AuditResult Result;
		UNibsT08AuditLibrary::AuditContentPath(Folder, AuditOptions, Result);
		SetStatus(Result.Message);
		break;
	}
	case 1: // T-08.2 颜色表
	{
		FNibsT08AuditOptions AuditOptions;
		FNibsT08ColorTableResult Result;
		UNibsT08ColorTableLibrary::BuildColorTablesForContentPath(Folder, AuditOptions, Result);
		SetStatus(Result.Message);
		break;
	}
	case 2: // T-08.4 生成纯色材质
	{
		FNibsT08MaterialOptions MatOptions;
		MatOptions.bCreateAssets = true;
		FNibsT08MaterialPlan Plan;
		UNibsT08MaterialLibrary::CreateMaterialsForContentPath(Folder, MatOptions, Plan);
		SetStatus(Plan.Message);
		break;
	}
	case 3: // T-08.5 探测槽位
	{
		FNibsT08ApplyOptions ApplyOptions;
		FNibsT08ApplyResult Result;
		UNibsT08ApplyLibrary::ProbeSlotRebuildForContentPath(Folder, ApplyOptions, Result);
		SetStatus(Result.Message);
		break;
	}
	case 4: // T-08.5 应用槽位
	{
		FNibsT08ApplyOptions ApplyOptions;
		ApplyOptions.bApply = true;
		ApplyOptions.bSaveAssets = true;
		FNibsT08ApplyResult Result;
		UNibsT08ApplyLibrary::ApplySlotRebuildForContentPath(Folder, ApplyOptions, Result);
		SetStatus(Result.Message);
		break;
	}
	case 5:
		UNibsT08UnwrapLibrary::OpenBakeReportDir();
		SetStatus(TEXT("已打开烘焙报告目录"));
		break;
	case 6:
		UNibsT08AuditLibrary::OpenAuditOutputDir();
		SetStatus(TEXT("已打开审计输出目录 Saved/NibsT08"));
		break;
	default:
		break;
	}
}

TSharedRef<SWidget> SNibsT08Panel::MakeIntRow(const FString& Label, int32 FNibsT08BakeOptions::* Member, int32 Min, int32 Max)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(170.f)
			[
				SNew(STextBlock).Text(FText::FromString(Label))
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(110.f)
			[
				SNew(SNumericEntryBox<int32>)
				.MinValue(Min)
				.MaxValue(Max)
				.Value_Lambda([this, Member]() { return TOptional<int32>(Options.*Member); })
				.OnValueChanged_Lambda([this, Member](int32 NewValue) { Options.*Member = NewValue; })
			]
		];
}

TSharedRef<SWidget> SNibsT08Panel::MakeFloatRow(const FString& Label, float FNibsT08BakeOptions::* Member, float Min, float Max)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(170.f)
			[
				SNew(STextBlock).Text(FText::FromString(Label))
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(110.f)
			[
				SNew(SNumericEntryBox<float>)
				.MinValue(Min)
				.MaxValue(Max)
				.Value_Lambda([this, Member]() { return TOptional<float>(Options.*Member); })
				.OnValueChanged_Lambda([this, Member](float NewValue) { Options.*Member = NewValue; })
			]
		];
}

TSharedRef<SWidget> SNibsT08Panel::MakeBoolRow(const FString& Label, bool FNibsT08BakeOptions::* Member, const FString& Tip)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(170.f)
			[
				SNew(STextBlock).Text(FText::FromString(Label))
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SCheckBox)
			.ToolTipText(FText::FromString(Tip))
			.IsChecked_Lambda([this, Member]()
			{
				return Options.*Member ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this, Member](ECheckBoxState NewState)
			{
				Options.*Member = (NewState == ECheckBoxState::Checked);
			})
		];
}

TSharedRef<SWidget> SNibsT08Panel::MakeTextRow(const FString& Label, FString FNibsT08BakeOptions::* Member, const FString& Tip)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(170.f)
			[
				SNew(STextBlock).Text(FText::FromString(Label))
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SNew(SBox).MaxDesiredWidth(360.f)
			[
				SNew(SEditableTextBox)
				.ToolTipText(FText::FromString(Tip))
				.Text_Lambda([this, Member]() { return FText::FromString(Options.*Member); })
				.OnTextChanged_Lambda([this, Member](const FText& NewText) { Options.*Member = NewText.ToString(); })
			]
		];
}

TSharedRef<SWidget> SNibsT08Panel::MakeActionButton(const FString& Label, const FString& Tip, TFunction<void()> OnClick)
{
	return SNew(SButton)
		.ToolTipText(FText::FromString(Tip))
		.OnClicked_Lambda([this, OnClick]()
		{
			OnClick();
			return FReply::Handled();
		})
		[
			SNew(STextBlock).Text(FText::FromString(Label))
		];
}

void SNibsT08Panel::Construct(const FArguments& InArgs)
{
	// 默认参数：1518最终 投递参数（覆盖率采样 4×4 + delta 3 / radius 2，换皮色容差 8）
	Options.AllowedWriteRoot = TEXT("/Game/NibsFFFFFFFFFFFFFFFFFFF");
	Options.bApply = true;
	Options.bSaveAssets = true;
	Options.TextureSize = 1024;
	Options.Padding = 6;
	Options.ColorTolerance = 8;
	Options.ChartMaxIterations = 4;
	Options.ChartMaxCost = 4.0f;
	Options.ChartNormalDeviationWeight = 2.0f;
	Options.ChartMaxArea = 0.0f;
	Options.bBruteForcePack = true;
	Options.bBlockAlignPack = true;
	Options.bFlattenFaces = true;
	Options.FaceFlatAreaThreshold = 1.5f;
	Options.bSupersampleBake = true;
	Options.BakeSupersampleScale = 2;
	Options.bGenerateMips = true;
	Options.bDualZone = true;
	Options.SpecialSlotIndex = 1;
	Options.BakeSmoothRadius = 2;
	Options.BakeSmoothEdgeDelta = 3;
	Options.bBakeCoverageSampling = true;
	Options.BakeCoverageSubsamples = 4;

	ChildSlot
	[
		SNew(SBorder)
		.Padding(12.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(0, 0, 0, 10)
			[
				SNew(SVerticalBox)

				// 目标与执行
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					MakeSectionTitle(TEXT("① 展开 + 烘焙（T-08.7）"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					MakeTextRow(TEXT("允许写入根"), &FNibsT08BakeOptions::AllowedWriteRoot,
						TEXT("只允许改写该根目录下的资产；被烘焙的网格必须先复制到该根内（例：/Game/NibsFFFFFFFFFFFFFFFFFFF）"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
					[
						MakeActionButton(TEXT("烘焙：选中网格"), TEXT("对内容浏览器选中的 SkeletalMesh 重展 UV0 + 烘 BaseColor 贴图，结果直接保存"),
							[this]() { RunBake(true); })
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						MakeActionButton(TEXT("烘焙：当前目录"), TEXT("递归对内容浏览器当前目录全部骨骼网格执行展开 + 烘焙"),
							[this]() { RunBake(false); })
					]
				]

				// 换皮槽取色
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 6)
				[
					MakeSectionTitle(TEXT("② 换皮槽（默认槽 0 本体 / 槽 1 换皮，可改）· 点色块选换皮色"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeIntRow(TEXT("换皮槽位（0/1）"), &FNibsT08BakeOptions::SpecialSlotIndex, 0, 1)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeIntRow(TEXT("容差（0-64）"), &FNibsT08BakeOptions::ColorTolerance, 0, 64)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
					[
						MakeActionButton(TEXT("读取选中网格色板"), TEXT("读取选中骨骼网格自带材质引用的底色贴图，列出主要色块及各自占的面数；点击色块加入/移出换皮色"),
							[this]() { ReadPaletteFromSelection(); })
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
					[
						MakeActionButton(TEXT("预览划槽"), TEXT("按当前换皮色 / 容差只读统计：换皮槽与本体槽各多少面、每种颜色命中多少面；不改资产"),
							[this]() { PreviewCurrentSelection(false); })
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						MakeActionButton(TEXT("清空换皮色"), TEXT("清空后自动取面数最多的颜色当换皮色（换主色）"),
							[this]() { ClearEffectColors(); })
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SAssignNew(PaletteBox, SWrapBox).UseAllottedSize(true)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SAssignNew(EffectSummaryBlock, STextBlock)
					.Text(FText::FromString(TEXT("换皮色：（空 → 自动取面数最多的颜色）。先选网格 → 点「读取选中网格色板」→ 点色块。")))
					.AutoWrapText(true)
				]

				// 颜色边界预设
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 6)
				[
					MakeSectionTitle(TEXT("③ 颜色边界（一键预设）"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					SNew(SWrapBox).UseAllottedSize(true)
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("现版 d8/r3"), TEXT("原采样 + 众数门，边界 delta 8 / radius 3（xxxxbaked 当前线上）"),
							[this]() { ApplyPreset(0); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("均衡 d3/r3"), TEXT("原采样，边界 delta 3 / radius 3（化开棕↔棕等相近色硬线）"),
							[this]() { ApplyPreset(1); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("柔化 d3/r5"), TEXT("原采样，边界 delta 3 / radius 5（过渡更宽，细部位可能变糊）"),
							[this]() { ApplyPreset(2); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("覆盖采样 s1"), TEXT("4×4 子样本 + 源图双线性 + 线性平均（无众数门、不按面平铺），delta 3 / radius 1"),
							[this]() { ApplyPreset(3); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("覆盖采样 s2"), TEXT("同 s1，后处理 delta 3 / radius 2"),
							[this]() { ApplyPreset(4); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("最终（换皮）"), TEXT("覆盖率采样 4×4 + delta 3 / radius 2；槽 0 本体 / 槽 1 换皮（最终投递参数）"),
							[this]() { ApplyPreset(5); })
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeBoolRow(TEXT("覆盖率加权采样"), &FNibsT08BakeOptions::bBakeCoverageSampling,
						TEXT("每纹素 N×N 子样本回旧 UV 双线性取色、线性空间平均；关闭取众数门与按面平铺，边界过渡由真实覆盖比例产生"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeIntRow(TEXT("覆盖采样子采样 N"), &FNibsT08BakeOptions::BakeCoverageSubsamples, 2, 8)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeIntRow(TEXT("平滑半径（texel）"), &FNibsT08BakeOptions::BakeSmoothRadius, 0, 12)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					MakeIntRow(TEXT("边界判定阈值"), &FNibsT08BakeOptions::BakeSmoothEdgeDelta, 0, 64)
				]

				// 采样与 UV 参数
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 6)
				[
					MakeSectionTitle(TEXT("④ 采样 / UV / 打包参数"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeIntRow(TEXT("贴图边长"), &FNibsT08BakeOptions::TextureSize, 64, 4096)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeIntRow(TEXT("UV 岛间距（texel）"), &FNibsT08BakeOptions::Padding, 0, 32)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeIntRow(TEXT("超采样倍率"), &FNibsT08BakeOptions::BakeSupersampleScale, 1, 4)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeBoolRow(TEXT("2×2 超采样"), &FNibsT08BakeOptions::bSupersampleBake,
						TEXT("逐纹素 2×2 子样本；四样本接近线性平均，相差大取众数（覆盖率采样开启时不走此路径）"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeBoolRow(TEXT("小面整面平铺"), &FNibsT08BakeOptions::bFlattenFaces,
						TEXT("旧 UV 面积 ≤ 阈值的面按质心单色平铺（覆盖率采样开启时自动关闭）"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeFloatRow(TEXT("小面面积阈值"), &FNibsT08BakeOptions::FaceFlatAreaThreshold, 0.f, 8.f)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeBoolRow(TEXT("双区槽（本体/换皮）"), &FNibsT08BakeOptions::bDualZone,
						TEXT("拆 T08_Body + T08_Skin 两个槽，材质都指向烘焙材质；换皮槽位置见 ②"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					MakeIntRow(TEXT("图表生长迭代"), &FNibsT08BakeOptions::ChartMaxIterations, 1, 16)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					MakeFloatRow(TEXT("图表生长代价"), &FNibsT08BakeOptions::ChartMaxCost, 0.5f, 16.f)
				]

				// 其他阶段
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 6)
				[
					MakeSectionTitle(TEXT("⑤ 分材质阶段（T-08-A，针对当前目录）"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					SNew(SWrapBox).UseAllottedSize(true)
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("审计"), TEXT("只读扫描当前目录网格：像素点 UV 占比、颜色数、槽位语义"),
							[this]() { RunQuickStep(0); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("生成颜色表"), TEXT("T-08.2：为当前目录网格生成颜色表 JSON / CSV 到 Saved/NibsT08/ColorTables"),
							[this]() { RunQuickStep(1); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("生成纯色材质"), TEXT("T-08.4：按方案创建父材质与纯色 MI（只新增材质资产）"),
							[this]() { RunQuickStep(2); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("探测槽位重建"), TEXT("T-08.5 只读探测：能否按颜色重建材质槽、Section 数、目标材质"),
							[this]() { RunQuickStep(3); })
					]
					+ SWrapBox::Slot().Padding(0, 0, 6, 4)
					[
						MakeActionButton(TEXT("应用槽位重建"), TEXT("T-08.5 真正重排材质槽并挂纯色 MI（仅测试副本 / 已有沙盒保护时使用）"),
							[this]() { RunQuickStep(4); })
					]
				]

				// 报告
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 6)
				[
					MakeSectionTitle(TEXT("⑥ 报告目录"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
					[
						MakeActionButton(TEXT("打开烘焙报告目录"), TEXT("Saved/NibsT08/BakeReports"),
							[this]() { RunQuickStep(5); })
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						MakeActionButton(TEXT("打开审计输出目录"), TEXT("Saved/NibsT08"),
							[this]() { RunQuickStep(6); })
					]
				]

				// 状态
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
				[
					SAssignNew(StatusBlock, STextBlock)
					.Text(FText::FromString(TEXT("就绪。先选好 ① 的允许写入根 / ② 的预设，再点烘焙。")))
					.AutoWrapText(true)
				]
			]
		]
	];
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
