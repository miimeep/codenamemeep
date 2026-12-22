// preferTwemoji(): emoji come out in Twemoji even under a fontconfig setup
// that puts Noto Color Emoji first, and ordinary text stays in the UI font.
// Skipped (77) when Twemoji or Noto Color Emoji is not installed.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <fontconfig/fontconfig.h>
#include <pango/pangocairo.h>
#include <unistd.h>

#include "ui/paint.h"

namespace {

int failures = 0;
#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                             \
        }                                                                           \
    } while (0)

std::vector<std::string> families(PangoContext* ctx, const char* font, const char* text) {
    PangoLayout* layout = pango_layout_new(ctx);
    PangoFontDescription* desc = pango_font_description_from_string(font);
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, text, -1);
    std::vector<std::string> out;
    for (GSList* r = pango_layout_get_line_readonly(layout, 0)->runs; r; r = r->next) {
        auto* run = static_cast<PangoGlyphItem*>(r->data);
        PangoFontDescription* used = pango_font_describe(run->item->analysis.font);
        out.emplace_back(pango_font_description_get_family(used));
        pango_font_description_free(used);
    }
    pango_font_description_free(desc);
    g_object_unref(layout);
    return out;
}

bool installed(const char* family) {
    FcPattern* p = FcPatternBuild(nullptr, FC_FAMILY, FcTypeString, family, nullptr);
    FcObjectSet* os = FcObjectSetBuild(FC_FAMILY, nullptr);
    FcFontSet* set = FcFontList(nullptr, p, os);
    const bool found = set && set->nfont > 0;
    if (set) FcFontSetDestroy(set);
    FcObjectSetDestroy(os);
    FcPatternDestroy(p);
    return found;
}

}  // namespace

int main() {
    // A user config that prefers Noto: wherever Twemoji is listed, Noto goes
    // first, and every list ends with Noto.
    const auto dir = std::filesystem::temp_directory_path() / ("cnm-emoji-test-" + std::to_string(getpid()));
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "fonts.conf")
        << "<?xml version=\"1.0\"?><!DOCTYPE fontconfig SYSTEM \"fonts.dtd\"><fontconfig>"
           "<include ignore_missing=\"yes\">/etc/fonts/fonts.conf</include>"
           "<match target=\"pattern\"><test name=\"family\" compare=\"eq\"><string>Twemoji</string></test>"
           "<edit name=\"family\" mode=\"prepend\" binding=\"strong\"><string>Noto Color Emoji</string></edit></match>"
           "<match target=\"pattern\"><edit name=\"family\" mode=\"append\" binding=\"strong\">"
           "<string>Noto Color Emoji</string></edit></match></fontconfig>";
    setenv("FONTCONFIG_FILE", (dir / "fonts.conf").c_str(), 1);
    const bool twemoji = installed("Twemoji");
    const bool noto = installed("Noto Color Emoji");
    if (!twemoji || !noto) {
        std::printf("emoji-font: skipped (Twemoji %s, Noto Color Emoji %s)\n", twemoji ? "yes" : "no", noto ? "yes" : "no");
        std::filesystem::remove_all(dir);
        return 77;
    }
    codenamemeep::preferTwemoji();
    PangoContext* ctx = pango_font_map_create_context(pango_cairo_font_map_get_default());
    for (const char* font : {"Google Sans Flex 11", "JetBrains Mono NF 11", "sans 11"}) {
        for (const std::string& f : families(ctx, font, "🔥😀🕯️")) CHECK(f == "Twemoji");
    }
    // The UI's own fonts keep their text: Twemoji also has digits, '#' and '*'.
    // (Generic "sans" is left out: the hostile config above already pushes
    // some of its text to Noto, with or without the rule.)
    for (const char* family : {"Google Sans Flex", "JetBrains Mono NF"}) {
        if (!installed(family)) continue;
        const std::string font = std::string(family) + " 11";
        for (const std::string& f : families(ctx, font.c_str(), "Hello 123 #*")) CHECK(f != "Twemoji" && f != "Noto Color Emoji");
    }
    g_object_unref(ctx);
    std::filesystem::remove_all(dir);
    if (failures) return 1;
    std::puts("emoji-font: all checks passed");
    return 0;
}
