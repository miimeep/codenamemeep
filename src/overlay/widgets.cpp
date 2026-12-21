#include "overlay/widgets.h"

#include "overlay/crosshair.h"
#include "overlay/floatingimage.h"
#include "overlay/notes.h"
#include "overlay/recorder.h"
#include "overlay/resources.h"
#include "overlay/volumemixer.h"

namespace codenamemeep {

std::unique_ptr<OverlayWidget> createOverlayWidget(const std::string& identifier, OverlayEnv& env, OverlayHost& host) {
    if (identifier == "crosshair") return std::make_unique<CrosshairWidget>(env, host);
    if (identifier == "floatingImage") return std::make_unique<FloatingImageWidget>(env, host);
    if (identifier == "recorder") return std::make_unique<RecorderWidget>(env, host, env.shellDir.string());
    if (identifier == "resources") return std::make_unique<ResourcesWidget>(env, host);
    if (identifier == "notes") return std::make_unique<NotesWidget>(env, host);
    if (identifier == "volumeMixer") return std::make_unique<VolumeMixerWidget>(env, host);
    return nullptr;
}

}  // namespace codenamemeep
