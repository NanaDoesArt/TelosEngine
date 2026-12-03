#include "Window/SurfaceWindow.h"

// SurfaceWindow is currently a declarative root widget plus a non-owning attachment to the
// Application module's FWindow. Window creation and destruction are coordinated by
// FSurfaceApplication so that native lifetime cannot outlive the backend.
