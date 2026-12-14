using UnrealBuildTool;

public class NibsMeshTools : ModuleRules
{
	public NibsMeshTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			// 网格描述读写（UV 按 triangle -> FUVID 存放）
			"MeshDescription",
			"AssetRegistry",
			"ContentBrowser",
			"Slate",
			"SlateCore",
			"ToolMenus",
			"InputCore",
			"ApplicationCore",
			"RHI",
			"RenderCore",
			// T-08.2 颜色表落盘（可手改 JSON）与读回
			"Json",
			"JsonUtilities"
		});
	}
}
