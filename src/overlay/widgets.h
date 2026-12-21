// OverlayWidgetDelegateChooser: the widget for each identifier.
#pragma once

#include <memory>
#include <string>

#include "overlay/overlay.h"

namespace codenamemeep {

// nullptr for identifiers the port does not have (fpsLimiter, unknown).
std::unique_ptr<OverlayWidget> createOverlayWidget(const std::string& identifier, OverlayEnv& env, OverlayHost& host);

}  // namespace codenamemeep
