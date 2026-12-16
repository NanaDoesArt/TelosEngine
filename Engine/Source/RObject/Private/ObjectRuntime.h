#pragma once

// Internal bootstrap for the object runtime. Called by the RObject module's
// engine-managed startup callback; not part of the module's public API.
bool RegisterObjectRuntime(const char* OwnerModule);
