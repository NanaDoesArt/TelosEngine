#pragma once

// The reflection suite lives in its own translation unit so the object-lifecycle tests in
// Tests.cpp stay readable. The check function is passed in rather than duplicated: this
// suite does not own the module's logging/abort policy, and the same code can run from the
// Tests module or from a standalone harness.
using FReflectionVerifyCheck = void (*)(bool bCondition, const char* TestName, const char* Detail);

void RunReflectionTests(FReflectionVerifyCheck Verify);