// Bounded image decoding for previews: a file is decoded straight to the
// size it is shown at (Qt Image `sourceSize` + PreserveAspectFit), using the
// decoders' own downscaling (libjpeg DCT scaling, libwebp scaled output) so a
// full-size bitmap is never held. JPEG, PNG and WebP.
#pragma once

#include <cairo/cairo.h>

#include <string>
#include <vector>

namespace codenamemeep {

// Largest encoded file decodeImageFile() will read.
inline constexpr size_t kMaxImageFileBytes = 32 * 1024 * 1024;

// Size that `width x height` takes when fitted into `maxW x maxH`, aspect kept.
void fitImageSize(int width, int height, int maxW, int maxH, int& outW, int& outH);

// Decodes `path` to an ARGB32 surface that fits `maxW x maxH`. nullptr when
// the file is missing, too large, or not a supported format. Caller destroys.
cairo_surface_t* decodeImageFile(const std::string& path, int maxW, int maxH);
// The same for an encoded image already in memory.
cairo_surface_t* decodeImageBytes(const std::vector<unsigned char>& data, int maxW, int maxH);

}  // namespace codenamemeep
