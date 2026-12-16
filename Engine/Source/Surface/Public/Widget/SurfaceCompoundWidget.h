#pragma once

#include "SurfaceAPI.h"

// Base of a compound Surface widget. The widget-tree and layout contracts will live here;
// keeping this type platform-neutral is intentional.
class Surface_API SurfaceCompoundWidget
{
public:
    virtual ~SurfaceCompoundWidget() = default;

    SurfaceCompoundWidget(const SurfaceCompoundWidget&) = delete;
    SurfaceCompoundWidget& operator=(const SurfaceCompoundWidget&) = delete;

protected:
    SurfaceCompoundWidget() = default;
};
