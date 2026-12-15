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
			// 静态网格网格描述的 PolygonGroup 材质槽名（T-08.3）
			"StaticMeshDescription",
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
			"JsonUtilities",
			// T-08.4 创建父材质 / MI 与测试副本复制
			"AssetTools",
			"MaterialEditor",
			// T-08.7 全量重展开 UV0（xatlas）与烘焙
			"GeometryAlgorithms",
			// 只读几何审计：骨骼网格描述里的法线 / 顶点色属性
			"SkeletalMeshDescription"
		});
	}
}
