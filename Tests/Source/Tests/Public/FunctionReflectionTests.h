#pragma once

// Function reflection checks live in their own translation unit, next to ReflectionTests. The
// check function is passed in for the same reason: the suite does not own the module's logging
// or abort policy.
//
// RunFunctionReflectionTests() also relies on two RCLASS classes declared in its .cpp. They are
// registered when the Tests module loads, so call this from StartupModule().
#include "ReflectionTests.h"

void RunFunctionReflectionTests(FReflectionVerifyCheck Verify);
