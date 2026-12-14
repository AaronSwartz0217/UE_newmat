#include "NibsT08Menu.h"

#if WITH_EDITOR

#include "ContentBrowserModule.h"
#include "Delegates/Delegate.h"
#include "Framework/Commands/UIAction.h"
#include "IContentBrowserSingleton.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "NibsT08Audit.h"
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
