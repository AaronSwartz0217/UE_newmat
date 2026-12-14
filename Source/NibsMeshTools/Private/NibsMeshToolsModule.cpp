#include "NibsMeshToolsModule.h"

#if WITH_EDITOR
#include "NibsT08Menu.h"
#endif

#include "Modules/ModuleManager.h"

void FNibsMeshToolsModule::StartupModule()
{
#if WITH_EDITOR
	NibsT08::RegisterMenus();
#endif
}

void FNibsMeshToolsModule::ShutdownModule()
{
#if WITH_EDITOR
	NibsT08::UnregisterMenus();
#endif
}

IMPLEMENT_MODULE(FNibsMeshToolsModule, NibsMeshTools)
