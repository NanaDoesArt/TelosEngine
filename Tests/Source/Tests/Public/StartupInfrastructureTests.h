#pragma once

#include "ReflectionTests.h"

// Startup infrastructure checks: the INI reader used by the engine loop, class identity
// resolution, typed construction from a class handle, and the RObject record envelope.
// The test classes are declared in the .cpp and registered when the Tests module loads, so
// call this from StartupModule().
void RunStartupInfrastructureTests(FReflectionVerifyCheck Verify);
