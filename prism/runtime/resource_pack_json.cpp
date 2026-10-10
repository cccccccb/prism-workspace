#include "dsl_module_json_p.hpp"
#include "resource_pack_p.hpp"

namespace prism::runtime {
using namespace module_detail;

namespace {
std::uint64_t Unsigned(const Json &json)
{
    Require(json.is_number_unsigned(), "Expected resource pack unsigned integer");
    return json.get<std::uint64_t>();
}

std::string KindName(SourceEntryKind kind)
{
    switch (kind) {
    case SourceEntryKind::Text:
        return "text";
    case SourceEntryKind::Binary:
        return "binary";
    case SourceEntryKind::Image:
        return "image";
    }
    pack_detail::Invalid("Unknown resource pack kind");
}

SourceEntryKind DecodeKind(const Json &json)
{
    const auto text = String(json);
    if (text == "text") {
        return SourceEntryKind::Text;
    }
    if (text == "binary") {
        return SourceEntryKind::Binary;
    }
    if (text == "image") {
        return SourceEntryKind::Image;
    }
    pack_detail::Invalid("Unknown resource pack kind");
}

template <typename T> std::vector<T> Array(const Json &json, std::size_t limit)
{
    Require(json.is_array() && json.size() <= limit, "Resource pack array budget exceeded");
    return json.get<std::vector<T>>();
}
} // namespace

void to_json(Json &json, const ResourcePackEntry &value)
{
    json = Json{{"path", value.path},
                {"kind", KindName(value.kind)},
                {"media_type", value.media_type},
                {"offset", value.offset},
                {"size", value.size},
                {"sha256", DigestHex(value.content)}};
}

void from_json(const Json &json, ResourcePackEntry &value)
{
    Fields(json, {"path", "kind", "media_type", "offset", "size", "sha256"});
    value.path = String(json.at("path"));
    value.kind = DecodeKind(json.at("kind"));
    value.media_type = String(json.at("media_type"));
    value.offset = Unsigned(json.at("offset"));
    value.size = Unsigned(json.at("size"));
    value.content = ParseDigestHex(String(json.at("sha256")));
}

void to_json(Json &json, const ResourcePackDirectory &value)
{
    json = Json{{"path", value.path}, {"entry", value.entry}};
}

void from_json(const Json &json, ResourcePackDirectory &value)
{
    Fields(json, {"path", "entry"});
    value.path = String(json.at("path"));
    value.entry = String(json.at("entry"));
}

void to_json(Json &json, const ResourcePackIndex &value)
{
    json = Json{{"entries", value.entries}, {"directories", value.directories}};
}

void from_json(const Json &json, ResourcePackIndex &value)
{
    Fields(json, {"entries", "directories"});
    value.entries = Array<ResourcePackEntry>(json.at("entries"), 8192);
    value.directories = Array<ResourcePackDirectory>(json.at("directories"), 1024);
}

void to_json(Json &json, const ResourcePackFile &value)
{
    json = Json{{"path", value.path},
                {"source", value.source},
                {"kind", KindName(value.kind)},
                {"media_type", value.media_type}};
}

void from_json(const Json &json, ResourcePackFile &value)
{
    Fields(json, {"path", "source", "kind", "media_type"});
    value.path = String(json.at("path"));
    value.source = String(json.at("source"));
    value.kind = DecodeKind(json.at("kind"));
    value.media_type = String(json.at("media_type"));
}

void to_json(Json &json, const ResourcePackSpec &value)
{
    json = Json{{"files", value.files}, {"directories", value.directories}};
}

void from_json(const Json &json, ResourcePackSpec &value)
{
    Fields(json, {"files", "directories"});
    value.files = Array<ResourcePackFile>(json.at("files"), 8192);
    value.directories = Array<ResourcePackDirectory>(json.at("directories"), 1024);
}

namespace pack_detail {
ResourcePackIndex DecodeIndex(std::string_view bytes)
{
    try {
        return StrictJson(bytes).get<ResourcePackIndex>();
    } catch (const ModuleError &error) {
        Invalid(error.what());
    } catch (const Json::exception &error) {
        Invalid(error.what());
    }
}

std::string EncodeIndex(const ResourcePackIndex &index)
{
    return Json(index).dump();
}
} // namespace pack_detail

ResourcePackSpec DecodeResourcePackSpec(std::string_view text)
{
    try {
        auto spec = StrictJson(text).get<ResourcePackSpec>();
        pack_detail::ValidateSpec(spec, {});
        return spec;
    } catch (const ModuleError &error) {
        pack_detail::Invalid(error.what());
    } catch (const Json::exception &error) {
        pack_detail::Invalid(error.what());
    }
}

std::string EncodeResourcePackSpec(const ResourcePackSpec &spec)
{
    pack_detail::ValidateSpec(spec, {});
    auto result = Json(spec).dump();
    if (result.size() > SourceProvider::max_bytes) {
        throw SourceError(SourceErrorCode::Budget, "Resource pack spec exceeds byte limit");
    }
    return result;
}
} // namespace prism::runtime
