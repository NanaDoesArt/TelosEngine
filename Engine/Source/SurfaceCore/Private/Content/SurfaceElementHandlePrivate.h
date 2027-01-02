#pragma once

#include "Content/SurfaceElement.h"

// Private shared state for weak public element handles. The element wrapper owns
// this state; handles only retain weak references to it.
struct FSurfaceElementHandleState
{
    ISurfaceElement* Element = nullptr;
};
