#pragma once

#include "prism/contracts/display_list.hpp"
#include "prism/contracts/font.hpp"
#include "prism/runtime/scene.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace prism::runtime {

// Owns FreeType/HarfBuzz faces and a Fontconfig-backed multi-font catalog with automatic
// per-codepoint fallback. All registered fonts receive monotonic contracts::ResourceIds
// synchronized to the Skia renderer via TakePendingFonts().
class TextShaper {
public:
    explicit TextShaper(std::string default_font_path = {});
    ~TextShaper();
    TextShaper(const TextShaper &) = delete;
    TextShaper &operator=(const TextShaper &) = delete;

    bool Ready() const;
    bool RegisterFont(contracts::ResourceId id, const std::string &path, int face_index = 0);
    contracts::ResourceId ResolveFont(const contracts::FontSpec &spec, std::uint32_t codepoint = 0);

    ShapedText Shape(std::string_view text, double size);
    ShapedText Shape(std::string_view text, const contracts::FontSpec &spec);
    ShapedText Shape(contracts::ResourceId font, std::string_view text, double size);

    std::vector<contracts::RegisteredFontDesc> TakePendingFonts();
    std::vector<contracts::RegisteredFontDesc> RegisteredFonts() const;

    contracts::ResourceId FontId() const noexcept
    {
        return default_font_;
    }

    const std::string &DefaultFontPath() const noexcept;
    int DefaultFontFaceIndex() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    contracts::ResourceId default_font_{1};
};

} // namespace prism::runtime
