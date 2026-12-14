#include "NibsT08Menu.h"

#if WITH_EDITOR

#include "ContentBrowserModule.h"
#include "Delegates/Delegate.h"
#include "Framework/Commands/UIAction.h"
#include "IContentBrowserSingleton.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "NibsT08Audit.h"
#include "NibsT08ColorTable.h"
#include "NibsT08SlotLayout.h"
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
			TEXT("NibsT08AuditSelection"),
			FText::FromString(TEXT("NIBS T-08 审计：选中资产")),
			FText::FromString(TEXT("只读扫描选中的 SkeletalMesh / StaticMesh：像素点 UV 占比、颜色数、材质槽语义，输出 Saved/NibsT08 CSV")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunAuditSelection)));

		Section.AddMenuEntry(
			TEXT("NibsT08AuditCurrentPath"),
			FText::FromString(TEXT("NIBS T-08 审计：当前目录")),
			FText::FromString(TEXT("递归审计内容浏览器当前目录下的全部 SkeletalMesh / StaticMesh，不修改资产")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunAuditCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT08OpenOutputDir"),
			FText::FromString(TEXT("NIBS T-08 打开输出目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08，查看审计 CSV 与颜色表")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenOutputDir)));

		Section.AddMenuEntry(
			TEXT("NibsT082BuildColorTableSelection"),
			FText::FromString(TEXT("NIBS T-08.2 颜色表：选中资产")),
			FText::FromString(TEXT("把选中网格的颜色落盘为 Saved/NibsT08/ColorTables/<资产名>_color_table.json（同名 CSV），保留已有 JSON 中的人工校正")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBuildColorTableSelection)));

		Section.AddMenuEntry(
			TEXT("NibsT082BuildColorTableCurrentPath"),
			FText::FromString(TEXT("NIBS T-08.2 颜色表：当前目录")),
			FText::FromString(TEXT("递归为内容浏览器当前目录下全部网格生成颜色表，取不到颜色的资产会跳过")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBuildColorTableCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT082ApplyColorTableOverrides"),
			FText::FromString(TEXT("NIBS T-08.2 应用颜色表校正")),
			FText::FromString(TEXT("读取颜色表目录下全部 JSON，按 Overrides 应用 merge / replace / exclude 并重算颜色数、占比与槽名，然后回写 JSON 与 CSV")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunApplyColorTableOverrides)));

		Section.AddMenuEntry(
			TEXT("NibsT082OpenColorTableDir"),
			FText::FromString(TEXT("NIBS T-08.2 打开颜色表目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08/ColorTables，手改 JSON 后回到编辑器执行\"应用颜色表校正\"")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenColorTableDir)));

		Section.AddMenuEntry(
			TEXT("NibsT083SlotLayoutSelection"),
			FText::FromString(TEXT("NIBS T-08.3 槽位布局预演：选中资产")),
			FText::FromString(TEXT("按（颜色，原槽语义）预演材质槽重组：只读，输出每 LOD 的新槽位、面数、来源槽与重组前后 Section 数到 Saved/NibsT08/SlotLayouts")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBuildSlotLayoutSelection)));

		Section.AddMenuEntry(
			TEXT("NibsT083SlotLayoutCurrentPath"),
			FText::FromString(TEXT("NIBS T-08.3 槽位布局预演：当前目录")),
			FText::FromString(TEXT("递归预演内容浏览器当前目录下全部网格的槽位布局，颜色表缺失时按默认参数自动生成")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunBuildSlotLayoutCurrentPath)));

		Section.AddMenuEntry(
			TEXT("NibsT083OpenSlotLayoutDir"),
			FText::FromString(TEXT("NIBS T-08.3 打开槽位布局目录")),
			FText::FromString(TEXT("打开 Saved/NibsT08/SlotLayouts，查看预演 JSON / CSV")),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&RunOpenSlotLayoutDir)));

		UE_LOG(LogNibsT08Menu, Log, TEXT("[NibsT08] 已注册菜单：Tools > NIBS > T-08 审计入口"));
	}
}

void NibsT08::RegisterMenus()
{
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
}

#endif // WITH_EDITOR
