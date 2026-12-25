// The modules that a host refuses, or plays only offline. VKM_FIXTURE_VERSION is the engine version that the module says, or none. VKM_FIXTURE_REGISTERS gives it the entry that registers its behaviors.

#include "system/script/module/module_entry.h"

#if defined(VKM_FIXTURE_VERSION)
VKM_MODULE_ENTRY const char* vkmModuleEngineVersion() { return VKM_FIXTURE_VERSION; }
#endif

#if defined(VKM_FIXTURE_REGISTERS)
VKM_MODULE_ENTRY bool vkmRegisterBehaviors() { return true; }
#endif
