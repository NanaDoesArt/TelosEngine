#pragma once
#include "Application/Window.h"
#include "Math/Math.h"
#include "Templates/SmartPointer.h"
#include "Widget/SurfaceCompoundWidget.h"

class SurfaceWindow : public SurfaceCompoundWidget
{
public:
    const FString& GetTitle() const;

    FVector2D GetClientSize() const;

    void Show();
    void Hide();
    void RequestClose();

private:
    TSharedPtr<FWindow> NativeWindow;
};
