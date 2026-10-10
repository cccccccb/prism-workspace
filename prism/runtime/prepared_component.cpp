#include "prism/runtime/prepared_component.hpp"
#include "prepared_component_p.hpp"
#include "prism/runtime/node_property_contract.hpp"
#include <initializer_list>
#include <set>
#include <utility>
#include <variant>

namespace prism::runtime {
CatalogLease PreparedComponent::Catalog() const
{
    return GetData().catalog;
}

namespace {
std::string DiagnosticText(const LoadDiagnostic &diagnostic)
{
    if (diagnostic.span) {
        const auto &begin = diagnostic.span->begin;
        const auto &path = diagnostic.source.source_path;
        return (path.empty() ? "<memory>" : path) + ":" + std::to_string(begin.line) + ":" +
               std::to_string(begin.column) + ": " + diagnostic.message;
    }
    if (diagnostic.line > 0) {
        return "DSL line " + std::to_string(diagnostic.line) + ": " + diagnostic.message;
    }
    return diagnostic.message;
}

[[noreturn]] void LinkError(const ComponentSource &source, int line, std::string message)
{
    throw LoadFailure({LoadStage::ResourceLink, source, line, std::move(message)});
}

[[noreturn]] void ImageLinkError(const PreparedComponent &prepared, const PreparedImage &image,
                                 std::string message)
{
    throw LoadFailure(ImageLinkDiagnostic(image, prepared.Source(), std::move(message)));
}

PropertyValue LinkValue(const PreparedPropertyValue &value,
                        const std::vector<contracts::ResourceId> &images)
{
    if (const auto *number = std::get_if<double>(&value)) {
        return *number;
    }
    if (const auto *boolean = std::get_if<bool>(&value)) {
        return *boolean;
    }
    if (const auto *text = std::get_if<std::string>(&value)) {
        return *text;
    }
    if (const auto *color = std::get_if<contracts::Color>(&value)) {
        return *color;
    }
    return images.at(std::get<ImageReference>(value).resource_key);
}

Blueprint LinkNode(const PreparedNode &node, const std::vector<contracts::ResourceId> &images)
{
    Blueprint result;
    result.kind = node.kind;
    result.region = node.region;
    result.region_mounted = node.region_mounted;
    result.allowed_properties = node.allowed_properties;
    result.property_contract = node.property_contract;
    result.model_contract = node.model_contract;
    result.component_trace = node.component_trace;
    result.origin = node.origin;
    result.bindings = node.bindings;
    result.theme_refs = node.theme_refs;
    result.transitions = node.transitions;
    result.state_rules = node.state_rules;
    result.gesture = node.gesture;
    result.contour = node.contour;
    result.contour_recipe = node.contour_recipe;
    result.properties.reserve(node.properties.size());
    result.children.reserve(node.children.size());

    for (const auto &property : node.properties) {
        result.properties.push_back({property.id, LinkValue(property.value, images)});
    }
    for (const auto &child : node.children) {
        result.children.push_back(LinkNode(child, images));
    }
    return result;
}

std::uint64_t MetadataBytes(const ComponentSource &source) noexcept
{
    return source.component_id.capacity() + source.source_path.capacity() +
           source.source_version.capacity();
}

std::uint64_t NodeBytes(const PreparedNode &node) noexcept
{
    std::uint64_t bytes = node.properties.capacity() * sizeof(PreparedPropertyAssignment) +
                          node.bindings.capacity() * sizeof(PropertyBinding) +
                          node.theme_refs.capacity() * sizeof(ThemeRef) +
                          node.transitions.capacity() * sizeof(TransitionSpec) +
                          node.state_rules.capacity() * sizeof(StateRule) +
                          node.children.capacity() * sizeof(PreparedNode) + node.region.capacity();
    if (node.contour) {
        bytes += node.contour->points.capacity() * sizeof(contracts::LogicalPoint);
    }
    if (node.contour_recipe) {
        const auto &recipe = *node.contour_recipe;
        for (const auto *number : {&recipe.radius, &recipe.neck_width, &recipe.neck_height}) {
            if (const auto *reference = std::get_if<ContourThemeNumber>(number)) {
                bytes += reference->name.capacity();
            }
        }
    }
    for (const auto &property : node.properties) {
        if (const auto *text = std::get_if<std::string>(&property.value)) {
            bytes += text->capacity();
        }
    }
    for (const auto &transition : node.transitions) {
        bytes += transition.motion.capacity();
    }
    for (const auto &binding : node.bindings) {
        bytes += binding.name.capacity();
    }
    for (const auto &ref : node.theme_refs) {
        bytes += ref.name.capacity();
    }
    if (node.gesture) {
        bytes += node.gesture->action.capacity();
    }
    for (const auto &rule : node.state_rules) {
        bytes += rule.properties.capacity() * sizeof(PropertyAssignment) +
                 rule.theme_refs.capacity() * sizeof(ThemeRef);
        for (const auto &property : rule.properties) {
            if (const auto *text = std::get_if<std::string>(&property.value)) {
                bytes += text->capacity();
            }
        }
        for (const auto &ref : rule.theme_refs) {
            bytes += ref.name.capacity();
        }
    }
    for (const auto &child : node.children) {
        bytes += NodeBytes(child);
    }
    return bytes;
}

void CountContracts(const PreparedNode &node, std::set<const NodePropertyContract *> &contracts)
{
    if (node.property_contract) {
        contracts.insert(node.property_contract.get());
    }
    for (const auto &child : node.children) {
        CountContracts(child, contracts);
    }
}

void CountComponentContracts(const PreparedNode &node,
                             std::set<const ComponentModelContract *> &models,
                             std::set<const ComponentTrace *> &traces)
{
    if (node.model_contract) {
        models.insert(node.model_contract.get());
    }
    if (node.component_trace) {
        traces.insert(node.component_trace.get());
    }
    for (const auto &child : node.children) {
        CountComponentContracts(child, models, traces);
    }
}

std::uint64_t ImageBytes(std::span<const PreparedImage> images)
{
    std::uint64_t bytes{};
    std::set<const ResolvedResource *> resources;
    std::set<const SourceBlob *> blobs;
    for (const auto &image : images) {
        bytes += image.uri.capacity() + MetadataBytes(image.source);
        if (!image.resource) {
            continue;
        }
        if (resources.insert(image.resource.get()).second) {
            const auto &ref = image.resource->reference;
            bytes += sizeof(ResolvedResource) + ref.module.value.capacity() +
                     ref.provider.value.capacity() + ref.path.capacity() +
                     ref.media_type.capacity();
        }
        const auto &blob = image.resource->bytes;
        if (blobs.insert(blob.get()).second) {
            bytes += sizeof(SourceBlob) + blob->provider.value.capacity() + blob->path.capacity() +
                     blob->uri.capacity() + blob->bytes.capacity() +
                     blob->metadata.media_type.capacity();
        }
    }
    return bytes;
}

struct RetentionPair {
    std::shared_ptr<const void> previous;
    std::shared_ptr<const void> current;
};
} // namespace

PreparedComponent PreparedComponentAccess::Make(ComponentSource source, PreparedNode root,
                                                std::vector<PreparedImage> images,
                                                std::size_t bytes, std::size_t nodes,
                                                CatalogLease catalog)
{
    std::set<const NodePropertyContract *> contracts;
    CountContracts(root, contracts);
    auto data = std::make_shared<PreparedComponent::Data>();
    data->source = std::move(source);
    data->catalog = std::move(catalog);
    data->root = std::move(root);
    data->images = std::move(images);
    data->image_bytes = ImageBytes(data->images);
    data->source_bytes = bytes;
    data->node_count = nodes;
    data->property_contract_bytes = contracts.size() * (sizeof(NodePropertyContract) + 32);
    std::set<const ComponentModelContract *> models;
    std::set<const ComponentTrace *> traces;
    CountComponentContracts(data->root, models, traces);
    for (const auto *model : models) {
        data->property_contract_bytes += model->RetainedBytes();
    }
    for (const auto *trace : traces) {
        data->property_contract_bytes += trace->RetainedBytes();
    }
    return PreparedComponent(std::move(data));
}

LoadFailure::LoadFailure(LoadDiagnostic diagnostic)
    : std::runtime_error(DiagnosticText(diagnostic)), diagnostic_(std::move(diagnostic))
{
}

const LoadDiagnostic &LoadFailure::Diagnostic() const noexcept
{
    return diagnostic_;
}

LoadDiagnostic ImageLinkDiagnostic(const PreparedImage &image, const ComponentSource &fallback,
                                   std::string message)
{
    const auto &source = image.source.source_path.empty() ? fallback : image.source;
    return {LoadStage::ResourceLink, source,
            image.origin.source.value ? static_cast<int>(image.origin.begin.line) : image.line,
            std::move(message),
            image.origin.source.value ? std::optional{image.origin} : std::nullopt};
}

PreparedComponent::PreparedComponent(std::shared_ptr<const Data> data) : data_(std::move(data))
{
}

PreparedComponent::operator bool() const noexcept
{
    return static_cast<bool>(data_);
}

const PreparedComponent::Data &PreparedComponent::GetData() const
{
    if (!data_) {
        throw std::logic_error("PreparedComponent has no immutable data");
    }
    return *data_;
}

const ComponentSource &PreparedComponent::Source() const
{
    return GetData().source;
}

const PreparedNode &PreparedComponent::Root() const
{
    return GetData().root;
}

std::span<const PreparedImage> PreparedComponent::Images() const
{
    return GetData().images;
}

std::size_t PreparedComponent::SourceBytes() const
{
    return GetData().source_bytes;
}

std::size_t PreparedComponent::NodeCount() const
{
    return GetData().node_count;
}

std::uint64_t PreparedComponent::RetainedBytes() const noexcept
{
    if (!data_) {
        return 0;
    }
    std::uint64_t bytes = sizeof(Data) + 256 + MetadataBytes(data_->source) +
                          NodeBytes(data_->root) + data_->property_contract_bytes +
                          data_->images.capacity() * sizeof(PreparedImage);
    bytes += data_->image_bytes;
    return bytes;
}

PreparedComponent PreparedComponent::WithRetention(std::shared_ptr<const void> retention) const
{
    GetData();
    PreparedComponent result(*this);
    if (retention && retention_) {
        result.retention_ =
            std::make_shared<const RetentionPair>(RetentionPair{retention_, std::move(retention)});
    } else if (retention) {
        result.retention_ = std::move(retention);
    }
    return result;
}

Blueprint LinkComponent(const PreparedComponent &prepared, ResolveImage resolve_image)
{
    if (!prepared) {
        LinkError({}, 0, "Cannot link an invalid PreparedComponent");
    }
    const auto resources = prepared.Images();
    if (!resources.empty() && !resolve_image) {
        ImageLinkError(prepared, resources.front(), "Image requires a resource owner resolver");
    }

    std::vector<contracts::ResourceId> images(resources.size());
    for (std::size_t i = 0; i < resources.size(); ++i) {
        const auto &resource = resources[i];
        try {
            images[i] = resolve_image(resource);
        } catch (const std::exception &error) {
            ImageLinkError(prepared, resource,
                           "Image resource request failed: " + resource.uri + ": " + error.what());
        } catch (...) {
            ImageLinkError(prepared, resource,
                           "Image resource request failed: " + resource.uri +
                               ": unknown exception");
        }
        if (!images[i]) {
            ImageLinkError(prepared, resource, "Image resource request failed: " + resource.uri);
        }
    }
    return LinkNode(prepared.Root(), images);
}

} // namespace prism::runtime
