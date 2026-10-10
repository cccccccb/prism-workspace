#include "prism/runtime/dsl_source.hpp"

namespace prism::runtime {
bool ValidSourceMetadata(const SourceMetadata &value)
{
    if (!value.kind) {
        return value.container == ContentDigest{} && value.media_type.empty();
    }
    if (value.container == ContentDigest{}) {
        return false;
    }
    switch (*value.kind) {
    case SourceEntryKind::Text:
        return value.media_type == "text/x-prism" || value.media_type == "application/json";
    case SourceEntryKind::Binary:
        return value.media_type == "application/octet-stream";
    case SourceEntryKind::Image:
        return value.media_type == "image/png";
    }
    return false;
}

SourceMetadata SourceProvider::Metadata(const std::string &) const
{
    return {};
}

std::optional<std::string> SourceProvider::DirectoryEntry(std::string_view path) const
{
    NormalizeSourcePath(path, true);
    return {};
}
} // namespace prism::runtime
