#pragma once

#include "LaunchAPI.h"

// Launch owns the process entry point and engine loop. Game code usually enters through
// registered RObject classes and the lifecycle hooks provided by the engine framework;
// specialized hosts such as editors may select a custom REngine implementation through
// Engine.EngineClass. Projects do not provide or drive main().
