#include "Content/SurfaceElementHandlePrivate.h"

FSurfaceElementHandle::FSurfaceElementHandle(
    const std::shared_ptr<FSurfaceElementHandleState>& InState)
    : State(InState)
{
}

bool FSurfaceElementHandle::IsValid() const
{
    const std::shared_ptr<FSurfaceElementHandleState> HandleState = State.lock();
    return HandleState && HandleState->Element && HandleState->Element->IsValid();
}

ISurfaceElement* FSurfaceElementHandle::Get() const
{
    const std::shared_ptr<FSurfaceElementHandleState> HandleState = State.lock();
    if (!HandleState || !HandleState->Element || !HandleState->Element->IsValid())
        return nullptr;
    return HandleState->Element;
}
