#pragma once

#include "icon_theme_loader.hpp"

#include <memory>
#include <string_view>

namespace prism::render_skia::detail {

bool EndsWithInsensitive(std::string_view text, std::string_view suffix) noexcept;
std::unique_ptr<IIconCodec> CreateSvgIconCodec();

} // namespace prism::render_skia::detail
