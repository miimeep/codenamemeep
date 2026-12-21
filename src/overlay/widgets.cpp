#include "overlay/widgets.h"

#include "overlay/floatingimage.h"

namespace codenamemeep {

std::unique_ptr<OverlayWidget> createOverlayWidget(const std::string& identifier, OverlayEnv& env, OverlayHost& host) {
    if (identifier == "floatingImage") return std::make_unique<FloatingImageWidget>(env, host);
    return nullptr;
}

}  // namespace codenamemeep
