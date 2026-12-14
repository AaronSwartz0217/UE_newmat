#pragma once

#if WITH_EDITOR
namespace NibsT08
{
	/** 注册 Tools > NIBS 下的 T-08 审计入口 */
	void RegisterMenus();

	/** 注销 T-08 菜单 */
	void UnregisterMenus();
}
#endif
