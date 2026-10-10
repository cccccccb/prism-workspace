#include "dsl_module_json_p.hpp"

namespace prism::runtime {
using namespace module_detail;

void to_json(Json &json, const SourceMetadata &value)
{
    json = Json{{"container", DigestHex(value.container)},
                {"kind", value.kind ? Json(*value.kind) : Json(nullptr)},
                {"media_type", value.media_type}};
}

void from_json(const Json &json, SourceMetadata &value)
{
    Fields(json, {"container", "kind", "media_type"});
    value.container = ParseDigestHex(String(json.at("container")));
    const auto &kind = json.at("kind");
    if (kind.is_null()) {
        value.kind.reset();
    } else {
        Require(kind.is_number_unsigned() &&
                    kind.get<std::uint64_t>() <= static_cast<unsigned>(SourceEntryKind::Image),
                "Invalid source declaration kind");
        value.kind = static_cast<SourceEntryKind>(kind.get<unsigned>());
    }
    value.media_type = String(json.at("media_type"));
    Require(ValidSourceMetadata(value), "Invalid source declaration metadata");
}
} // namespace prism::runtime
