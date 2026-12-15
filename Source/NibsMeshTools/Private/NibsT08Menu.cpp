#include "NibsT08Menu.h"

#if WITH_EDITOR

#include "ContentBrowserModule.h"
#include "Delegates/Delegate.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Commands/UIAction.h"
#include "IContentBrowserSingleton.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "MeshDescription.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "NibsT08Audit.h"
#include "NibsT08Apply.h"
#include "NibsT08ColorTable.h"
#include "NibsT08Material.h"
#include "NibsT08Panel.h"
#include "NibsT08SlotLayout.h"
#include "NibsT08Unwrap.h"
#include "ToolMenus.h"

DEFINE_LOG_CATEGORY_STATIC(LogNibsT08Menu, Log, All);

namespace
{
	const FName NibsT08MenuOwner(TEXT("NibsT08"));
	FDelegateHandle MenuStartupHandle;

	void ShowMessage(const FString& Text)
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Text));
	}

	/** 审计内容浏览器选中的网格 */
	void RunAuditSelection()
	{
		FNibsT08AuditOptions Options;
		FNibsT08AuditResult Result;
		UNibsT08AuditLibrary::AuditSelectedAssets(Options, Result);
		ShowMessage(Result.Message);
	}

	/** 审计内容浏览器当前目录（递归） */
	void RunAuditCurrentPath()
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FString> CurrentPaths;
		ContentBrowserModule.Get().GetSelectedPathViewFolders(CurrentPaths);
		if (CurrentPaths.Num() == 0)
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		FNibsT08AuditOptions Options;
		FNibsT08AuditResult Result;
		UNibsT08AuditLibrary::AuditContentPath(CurrentPaths[0], Options, Result);
		ShowMessage(Result.Message);
	}

	void RunOpenOutputDir()
	{
		UNibsT08AuditLibrary::OpenAuditOutputDir();
	}

	/** T-08.2：为选中的网格生成颜色表 JSON */
	void RunBuildColorTableSelection()
	{
		FNibsT08AuditOptions Options;
		FNibsT08ColorTableResult Result;
		UNibsT08ColorTableLibrary::BuildColorTablesForSelected(Options, Result);
		ShowMessage(Result.Message);
	}

	/** T-08.2：为当前目录下全部网格生成颜色表 JSON */
	void RunBuildColorTableCurrentPath()
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FString> CurrentPaths;
		ContentBrowserModule.Get().GetSelectedPathViewFolders(CurrentPaths);
		if (CurrentPaths.Num() == 0)
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		FNibsT08AuditOptions Options;
		FNibsT08ColorTableResult Result;
		UNibsT08ColorTableLibrary::BuildColorTablesForContentPath(CurrentPaths[0], Options, Result);
		ShowMessage(Result.Message);
	}

	/** T-08.2：对颜色表目录下全部 JSON 应用人工校正 */
	void RunApplyColorTableOverrides()
	{
		FNibsT08ColorTableResult Result;
		UNibsT08ColorTableLibrary::ApplyColorTableOverridesInDir(UNibsT08ColorTableLibrary::GetColorTableDir(), true, Result);
		ShowMessage(Result.Message);
	}

	void RunOpenColorTableDir()
	{
		UNibsT08ColorTableLibrary::OpenColorTableDir();
	}

	/** T-08.3：预演选中网格的槽位布局（只读） */
	void RunBuildSlotLayoutSelection()
	{
		FNibsT08SlotLayoutOptions Options;
		FNibsT08SlotLayoutResult Result;
		UNibsT08SlotLayoutLibrary::BuildSlotLayoutsForSelected(Options, Result);
		ShowMessage(Result.Message);
	}

	/** T-08.3：预演当前目录下全部网格的槽位布局（只读） */
	void RunBuildSlotLayoutCurrentPath()
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FString> CurrentPaths;
		ContentBrowserModule.Get().GetSelectedPathViewFolders(CurrentPaths);
		if (CurrentPaths.Num() == 0)
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		FNibsT08SlotLayoutOptions Options;
		FNibsT08SlotLayoutResult Result;
		UNibsT08SlotLayoutLibrary::BuildSlotLayoutsForContentPath(CurrentPaths[0], Options, Result);
		ShowMessage(Result.Message);
	}

	void RunOpenSlotLayoutDir()
	{
		UNibsT08SlotLayoutLibrary::OpenSlotLayoutDir();
	}

	/** 取内容浏览器左侧当前目录 */
	bool GetCurrentContentFolder(FString& OutPath)
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FString> CurrentPaths;
		ContentBrowserModule.Get().GetSelectedPathViewFolders(CurrentPaths);
		if (CurrentPaths.Num() == 0)
		{
			return false;
		}
		OutPath = CurrentPaths[0];
		return true;
	}

	/** T-08.4：预演当前目录的材质方案（不建资产） */
	void RunMaterialPlanCurrentPath()
	{
		FString Folder;
		if (!GetCurrentContentFolder(Folder))
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		FNibsT08MaterialOptions Options;
		FNibsT08MaterialPlan Plan;
		UNibsT08MaterialLibrary::BuildMaterialPlanForContentPath(Folder, Options, Plan);
		ShowMessage(Plan.Message);
	}

	/** T-08.4：预演选中资产的材质方案（不建资产） */
	void RunMaterialPlanSelection()
	{
		FNibsT08MaterialOptions Options;
		FNibsT08MaterialPlan Plan;
		UNibsT08MaterialLibrary::BuildMaterialPlanForSelected(Options, Plan);
		ShowMessage(Plan.Message);
	}

	/** T-08.4：按方案创建父材质与纯色 MI（需确认，只新增资产） */
	void RunCreateMaterialsCurrentPath()
	{
		FString Folder;
		if (!GetCurrentContentFolder(Folder))
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		FNibsT08MaterialOptions Options;
		FNibsT08MaterialPlan Plan;
		if (!UNibsT08MaterialLibrary::BuildMaterialPlanForContentPath(Folder, Options, Plan))
		{
			ShowMessage(Plan.Message);
			return;
		}

		const FText Question = FText::FromString(FString::Printf(
			TEXT("将在 %s 下新增 %d 个父材质变体与 %d 个纯色 MI。\n只新增材质资产，不改动现有网格/材质/特效。\n\n继续？"),
			*Plan.GeneratedRoot,
			Plan.VariantCount,
			Plan.ColorCount));
		if (FMessageDialog::Open(EAppMsgType::YesNo, Question) != EAppReturnType::Yes)
		{
			return;
		}

		Options.bCreateAssets = true;
		FNibsT08MaterialPlan CreatedPlan;
		UNibsT08MaterialLibrary::CreateMaterials(Options, Plan, CreatedPlan);
		ShowMessage(CreatedPlan.Message);
	}

	/** T-08：复制测试副本，实验只在副本上做 */
	void RunSandboxCopyCurrentPath()
	{
		FString Folder;
		if (!GetCurrentContentFolder(Folder))
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		const FText Question = FText::FromString(FString::Printf(
			TEXT("把 %s 的全部资产复制到 /Game/NibsT08Sandbox/%s 供实验使用，源目录不改动。\n\n继续？"),
			*Folder,
			*FPaths::GetCleanFilename(Folder)));
		if (FMessageDialog::Open(EAppMsgType::YesNo, Question) != EAppReturnType::Yes)
		{
			return;
		}

		FNibsT08SandboxResult Result;
		UNibsT08MaterialLibrary::CreateSandboxCopy(Folder, FString(), Result);
		ShowMessage(Result.Message);
	}

	void RunOpenMaterialPlanDir()
	{
		UNibsT08MaterialLibrary::OpenMaterialPlanDir();
	}

	/** T-08.5：探测当前目录的槽位重建（只读） */
	void RunProbeSlotRebuildCurrentPath()
	{
		FString Folder;
		if (!GetCurrentContentFolder(Folder))
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		FNibsT08ApplyOptions Options;
		FNibsT08ApplyResult Result;
		UNibsT08ApplyLibrary::ProbeSlotRebuildForContentPath(Folder, Options, Result);
		ShowMessage(Result.Message);
	}

	/** T-08.5：在测试副本上真正重建材质槽并挂纯色 MI */
	void RunApplySlotRebuildCurrentPath()
	{
		FString Folder;
		if (!GetCurrentContentFolder(Folder))
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		FNibsT08ApplyOptions Options;
		if (!Folder.StartsWith(Options.SandboxRoot + TEXT("/"), ESearchCase::IgnoreCase))
		{
			ShowMessage(FString::Printf(
				TEXT("只允许在测试副本 %s 下重建槽位（当前 %s）。\n先用\"NIBS T-08 复制测试副本\"生成副本，避免改动源资产。"),
				*Options.SandboxRoot,
				*Folder));
			return;
		}

		FNibsT08ApplyResult Probe;
		if (!UNibsT08ApplyLibrary::ProbeSlotRebuildForContentPath(Folder, Options, Probe) || Probe.MeshCount == 0)
		{
			ShowMessage(Probe.Message);
			return;
		}

		const FText Question = FText::FromString(FString::Printf(
			TEXT("将重排 %d 个网格的材质槽（共 %d 个槽），并挂上纯色 MI，然后保存资产。\n只改动 %s 下的网格，不动源目录、骨骼、动画与特效。\n\n继续？"),
			Probe.MeshCount,
			Probe.TotalSlotCount,
			*Folder));
		if (FMessageDialog::Open(EAppMsgType::YesNo, Question) != EAppReturnType::Yes)
		{
			return;
		}

		FNibsT08ApplyResult Result;
		UNibsT08ApplyLibrary::ApplySlotRebuildForContentPath(Folder, Options, Result);
		ShowMessage(Result.Message);
	}

	void RunOpenApplyReportDir()
	{
		UNibsT08ApplyLibrary::OpenApplyReportDir();
	}

	/** T-08：编辑允许写入根（用户自行维护，默认仅 RPGMonsterWave2PBR） */
	void RunEditAllowedRoots()
	{
		const FString Path = UNibsT08MaterialLibrary::OpenAllowedRootsConfig();
		ShowMessage(FString::Printf(
			TEXT("允许写入根配置文件：\n%s\n\n一行一个 /Game/ 路径（支持逗号分隔，# 开头为注释），保存后立即生效。"),
			*Path));
	}

	// ------------------------------------------------------------------
	// 功能 B：自动展开 UV + 烘焙
	// ------------------------------------------------------------------

	/** 按面数选贴图尺寸与 gutter（守则：<=3000 面 1024 + gutter>=4px；更大用 2048 + 8px） */
	void ConfigureBakeQuality(USkeletalMesh* Mesh, FNibsT08BakeOptions& Options)
	{
		int32 Triangles = 0;
		if (Mesh)
		{
			if (const FMeshDescription* MeshDescription = Mesh->GetMeshDescription(0))
			{
				Triangles = MeshDescription->Triangles().Num();
			}
		}

		if (Triangles <= 3000)
		{
			Options.TextureSize = 1024;
			Options.Padding = FMath::Max(Options.Padding, 6);
		}
		else
		{
			Options.TextureSize = 2048;
			Options.Padding = FMath::Max(Options.Padding, 8);
		}

		// 减少缝合边：图表迭代 + 跨曲率合并 + 暴力打包 + 4x4 对齐
		Options.ChartMaxIterations = FMath::Max(Options.ChartMaxIterations, 4);
		Options.ChartMaxCost = FMath::Max(Options.ChartMaxCost, 4.0f);
		Options.bBruteForcePack = true;
		Options.bBlockAlignPack = true;
		Options.bApply = true;
		Options.bSaveAssets = true;
	}

	/** T-08-B：对选中网格做「展开 + 烘焙」 */
	void RunBakeSelection()
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FAssetData> SelectedAssets;
		ContentBrowserModule.Get().GetSelectedAssets(SelectedAssets);

		TArray<FString> Lines;
		for (const FAssetData& AssetData : SelectedAssets)
		{
			USkeletalMesh* Mesh = Cast<USkeletalMesh>(AssetData.GetAsset());
			if (!Mesh)
			{
				continue;
			}

			FNibsT08BakeOptions Options;
			ConfigureBakeQuality(Mesh, Options);

			FNibsT08BakeResult Result;
			const bool bDone = UNibsT08UnwrapLibrary::BakeUVAndColors(AssetData.GetObjectPathString(), Options, Result);
			Lines.Add(Result.Message.IsEmpty()
				? FString::Printf(TEXT("%s：%s"), *AssetData.AssetName.ToString(), bDone ? TEXT("完成") : TEXT("失败"))
				: Result.Message);
		}

		ShowMessage(Lines.Num() > 0
			? FString::Join(Lines, TEXT("\n\n"))
			: TEXT("内容浏览器没有选中 SkeletalMesh"));
	}

	/** T-08-B：对内容浏览器当前目录（递归）做「展开 + 烘焙」 */
	void RunBakeCurrentPath()
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FString> CurrentPaths;
		ContentBrowserModule.Get().GetSelectedPathViewFolders(CurrentPaths);
		if (CurrentPaths.Num() == 0)
		{
			ShowMessage(TEXT("内容浏览器左侧目录树没有选中目录"));
			return;
		}

		FNibsT08BakeOptions Options;
		Options.TextureSize = 1024;
		Options.Padding = 6;
		Options.ChartMaxIterations = 4;
		Options.ChartMaxCost = 4.0f;
		Options.bBruteForcePack = true;
		Options.bBlockAlignPack = true;
		Options.bApply = true;
		Options.bSaveAssets = true;

		FNibsT08BakeResult Result;
		UNibsT08UnwrapLibrary::BakeUVAndColorsForContentPath(CurrentPaths[0], Options, Result);
		ShowMessage(Result.Message);
	}

	void RunOpenBakeReportDir()
	{
		UNibsT08UnwrapLibrary::OpenBakeReportDir();
	}

	// ------------------------------------------------------------------
	// 菜单结构：T-08-A 按颜色分材质槽 / T-08-B 自动展开 UV + 烘焙
	// ------------------------------------------------------------------

	void BuildColorSlotMenu(UToolMenu* Menu)
	{
		if (!Menu)
		{
			return;
		}

		FToolMenuSection& Section = Menu->AddSection(TEXT("NibsT08ColorSlots"), FText::FromString(TEXT("T-08-A 按颜色分材质槽")));

		Section.AddMenuEntry(
			TEXT("NibsT08AuditSelection"),
			FText::FromString(TEXT("审计：选中资产")),
			FText::FromString(TEXT("只读扫描选中的 SkeletalMesh / StaticMesh：像素点 UV 占比、颜色数、材质槽语义，输出 Saved/NibsT08 CSV")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunAuditSelection)));

		Section.AddMenuEntry(
			TEXT("NibsT08AuditCurrentPath"),
			FText::FromString(TEXT("审计：当前目录")),
			FText::FromString(TEXT("递归审计内容浏览器当前目录下的全部 SkeletalMesh / StaticMesh，不修改资产")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunAuditCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT08OpenOutputDir"),
			FText::FromString(TEXT("打开输出目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08，查看审计 CSV 与颜色表")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenOutputDir)));

		Section.AddSeparator(TEXT("NibsT08ColorSlotsSep1"));

		Section.AddMenuEntry(
			TEXT("NibsT082BuildColorTableSelection"),
			FText::FromString(TEXT("T-08.2 颜色表：选中资产")),
			FText::FromString(TEXT("把选中网格的颜色落盘为 Saved/NibsT08/ColorTables/<资产名>_color_table.json（同名 CSV），保留已有 JSON 中的人工校正")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBuildColorTableSelection)));

		Section.AddMenuEntry(
			TEXT("NibsT082BuildColorTableCurrentPath"),
			FText::FromString(TEXT("T-08.2 颜色表：当前目录")),
			FText::FromString(TEXT("递归为内容浏览器当前目录下全部网格生成颜色表，取不到颜色的资产会跳过")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBuildColorTableCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT082ApplyColorTableOverrides"),
			FText::FromString(TEXT("T-08.2 应用颜色表校正")),
			FText::FromString(TEXT("读取颜色表目录下全部 JSON，按 Overrides 应用 merge / replace / exclude 并重算颜色数、占比与槽名，然后回写 JSON 与 CSV")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunApplyColorTableOverrides)));

		Section.AddMenuEntry(
			TEXT("NibsT082OpenColorTableDir"),
			FText::FromString(TEXT("T-08.2 打开颜色表目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08/ColorTables，手改 JSON 后回到编辑器执行\"应用颜色表校正\"")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenColorTableDir)));

		Section.AddSeparator(TEXT("NibsT08ColorSlotsSep2"));

		Section.AddMenuEntry(
			TEXT("NibsT083SlotLayoutSelection"),
			FText::FromString(TEXT("T-08.3 槽位布局预演：选中资产")),
			FText::FromString(TEXT("按（颜色，原槽语义）预演材质槽重组：只读，输出每 LOD 的新槽位、面数、来源槽与重组前后 Section 数到 Saved/NibsT08/SlotLayouts")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBuildSlotLayoutSelection)));

		Section.AddMenuEntry(
			TEXT("NibsT083SlotLayoutCurrentPath"),
			FText::FromString(TEXT("T-08.3 槽位布局预演：当前目录")),
			FText::FromString(TEXT("递归预演内容浏览器当前目录下全部网格的槽位布局，颜色表缺失时按默认参数自动生成")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBuildSlotLayoutCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT083OpenSlotLayoutDir"),
			FText::FromString(TEXT("T-08.3 打开槽位布局目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08/SlotLayouts，查看预演 JSON / CSV")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenSlotLayoutDir)));

		Section.AddSeparator(TEXT("NibsT08ColorSlotsSep3"));

		Section.AddMenuEntry(
			TEXT("NibsT084MaterialPlanCurrentPath"),
			FText::FromString(TEXT("T-08.4 材质方案预演：当前目录")),
			FText::FromString(TEXT("按槽位布局统计唯一颜色与父材质变体（预演，不建资产）；只处理允许根 /Game/RPGMonsterWave2PBR")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunMaterialPlanCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT084MaterialPlanSelection"),
			FText::FromString(TEXT("T-08.4 材质方案预演：选中资产")),
			FText::FromString(TEXT("按选中网格统计唯一颜色与父材质变体（预演，不建资产）")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunMaterialPlanSelection)));

		Section.AddMenuEntry(
			TEXT("NibsT084CreateMaterials"),
			FText::FromString(TEXT("T-08.4 生成纯色材质：当前目录")),
			FText::FromString(TEXT("在当前目录的方案下新增父材质与纯色 MI（先弹确认；只新增资产，不改现有网格/材质）")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunCreateMaterialsCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT084OpenMaterialPlanDir"),
			FText::FromString(TEXT("T-08.4 打开材质方案目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08/MaterialPlans，查看方案 JSON / CSV")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenMaterialPlanDir)));

		Section.AddSeparator(TEXT("NibsT08ColorSlotsSep4"));

		Section.AddMenuEntry(
			TEXT("NibsT085ProbeSlotRebuild"),
			FText::FromString(TEXT("T-08.5 槽位重建探测：当前目录")),
			FText::FromString(TEXT("只读探测当前目录网格能否按颜色重建材质槽：颜色来源、面归属、Section 数、目标材质，输出 Saved/NibsT08/ApplyReports")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunProbeSlotRebuildCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT085ApplySlotRebuild"),
			FText::FromString(TEXT("T-08.5 应用纯色槽位：当前目录")),
			FText::FromString(TEXT("仅在 /Game/NibsT08Sandbox 下的测试副本上执行：按（颜色，原槽语义）重建 PolygonGroup 与材质槽并挂纯色 MI，提交保存")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunApplySlotRebuildCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT085OpenApplyReportDir"),
			FText::FromString(TEXT("T-08.5 打开报告目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08/ApplyReports，查看槽位重建前后对比")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenApplyReportDir)));
	}

	void BuildBakeMenu(UToolMenu* Menu)
	{
		if (!Menu)
		{
			return;
		}

		FToolMenuSection& Section = Menu->AddSection(TEXT("NibsT08Bake"), FText::FromString(TEXT("T-08-B 自动展开 UV + 烘焙")));

		Section.AddMenuEntry(
			TEXT("NibsT08BSandboxCopy"),
			FText::FromString(TEXT("复制测试副本：当前目录")),
			FText::FromString(TEXT("把当前目录资产复制到 /Game/NibsT08Sandbox/<目录名>，烘焙只在副本上做，源目录不改动")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunSandboxCopyCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT08BBakeSelection"),
			FText::FromString(TEXT("展开 + 烘焙：选中网格")),
			FText::FromString(TEXT("重展 UV0 并烘焙底色贴图，按面数自动选 1024/2048 与 gutter；只处理允许写入根下的副本")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBakeSelection)));

		Section.AddMenuEntry(
			TEXT("NibsT08BBakeCurrentPath"),
			FText::FromString(TEXT("展开 + 烘焙：当前目录")),
			FText::FromString(TEXT("递归对当前目录下全部骨骼网格执行展开 + 烘焙（1024 + 6px gutter + 4 次图表迭代）")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBakeCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT08BOpenBakeReportDir"),
			FText::FromString(TEXT("打开烘焙报告目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08/BakeReports，查看岛数、覆盖率、颜色自检与告警")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenBakeReportDir)));
	}

	void RegisterMenusInternal()
	{
		UToolMenus* Menus = UToolMenus::Get();
		if (!Menus)
		{
			return;
		}

		FToolMenuOwnerScoped OwnerScoped(NibsT08MenuOwner);

		UToolMenu* ToolsMenu = Menus->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
		if (!ToolsMenu)
		{
			return;
		}

		FToolMenuSection& Section = ToolsMenu->FindOrAddSection(TEXT("NibsTools"), FText::FromString(TEXT("NIBS")));

		Section.AddMenuEntry(
			TEXT("NibsT08OpenPanel"),
			FText::FromString(TEXT("打开 T-08 便捷面板")),
			FText::FromString(TEXT("打开可点击的参数面板：展开+烘焙、颜色边界预设、分材质阶段与报告入口")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&NibsT08Panel::OpenPanel)));

		Section.AddSubMenu(
			TEXT("NibsT08ColorSlotsMenu"),
			FText::FromString(TEXT("NIBS T-08-A 按颜色分材质槽")),
			FText::FromString(TEXT("旧链路：审计 / 颜色表 / 槽位预演 / 纯色材质 / 按颜色重建材质槽")),
			FNewToolMenuDelegate::CreateStatic(&BuildColorSlotMenu));

		Section.AddSubMenu(
			TEXT("NibsT08BakeMenu"),
			FText::FromString(TEXT("NIBS T-08-B 自动展开 UV + 烘焙")),
			FText::FromString(TEXT("新链路：重展 UV0 + 烘焙底色贴图 + 双区槽（缝少、拉伸均匀、gutter 足够）")),
			FNewToolMenuDelegate::CreateStatic(&BuildBakeMenu));

		Section.AddMenuEntry(
			TEXT("NibsT08EditAllowedRoots"),
			FText::FromString(TEXT("NIBS T-08 编辑允许写入根")),
			FText::FromString(TEXT("打开 Saved/NibsT08/allowed_roots.txt，自行增删允许写入的资产根目录（默认 /Game/RPGMonsterWave2PBR）")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunEditAllowedRoots)));

		UE_LOG(LogNibsT08Menu, Log, TEXT("[NibsT08] 已注册菜单：Tools > NIBS > T-08-A 按颜色分材质槽 / T-08-B 自动展开 UV + 烘焙"));
	}
}

void NibsT08::RegisterMenus()
{
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			NibsT08Panel::GetTabId(),
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
			{
				return SNew(SDockTab)
					.TabRole(ETabRole::NomadTab)
					[
						SNew(SNibsT08Panel)
					];
			}))
			.SetDisplayName(FText::FromString(TEXT("NIBS T-08 便捷面板")))
			.SetMenuType(ETabSpawnerMenuType::Hidden);
	}

	if (UToolMenus* Menus = UToolMenus::Get())
	{
		MenuStartupHandle = UToolMenus::RegisterStartupCallback(
			FSimpleMulticastDelegate::FDelegate::CreateStatic(&RegisterMenusInternal));
	}
	else
	{
		UE_LOG(LogNibsT08Menu, Warning, TEXT("[NibsT08] ToolMenus 不可用，T-08 菜单入口未注册"));
	}
}

void NibsT08::UnregisterMenus()
{
	if (MenuStartupHandle.IsValid())
	{
		UToolMenus::UnRegisterStartupCallback(MenuStartupHandle);
		MenuStartupHandle.Reset();
	}
	if (UToolMenus* Menus = UToolMenus::Get())
	{
		Menus->UnregisterOwnerByName(NibsT08MenuOwner);
	}
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(NibsT08Panel::GetTabId());
}

#endif // WITH_EDITOR

