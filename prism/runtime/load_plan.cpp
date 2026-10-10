#include "load_plan_p.hpp"
#include "prism/compiler/error.hpp"
#include "prism/compiler/lexer.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include "prism/runtime/loading_domain_handler.hpp"
#include "prism/runtime/node_property_contract.hpp"
#include <algorithm>
#include <utility>

namespace prism::runtime {

[[noreturn]] void LoadSemanticError(const ComponentSource &source, int line, std::string message)
{
    throw LoadFailure({LoadStage::Semantic, source, line, std::move(message)});
}

SyntaxNode ReadLoadSyntax(std::string_view text, const ComponentSource &source)
{
    if (text.size() > kMaxLoadFileBytes) {
        LoadSemanticError(source, 0, "DSL source exceeds 1 MiB limit");
    }
    try {
        return ParseSyntax(
            text, {SourceId{1}, source.source_path.empty() ? "<memory>" : source.source_path});
    } catch (const compiler::CompilerError &error) {
        throw LoadFailure({LoadStage::Syntax, source, error.Line(), error.Message(), error.Span()});
    }
}

bool IsLoadIdentifier(std::string_view name)
{
    if (name.empty() || name.size() > 128) {
        return false;
    }
    const auto letter = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    };
    if (!letter(name.front())) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [letter](char c) {
        return letter(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
    });
}

std::filesystem::path LoadRelativePath(std::string_view name, const ComponentSource &source,
                                       int line)
{
    const std::filesystem::path path(name);
    if (name.empty() || name.size() > 4096 || name.find('\0') != std::string_view::npos ||
        path.is_absolute() || path.has_root_path()) {
        LoadSemanticError(source, line, "source path must be package-root-relative");
    }
    for (const auto &part : path) {
        if (part.empty() || part == "." || part == "..") {
            LoadSemanticError(source, line,
                              "source path cannot contain empty, '.' or '..' segments");
        }
    }
    return path;
}

namespace {
bool BindingMatches(const LoadBinding &binding, StoredValueType type)
{
    switch (binding.type) {
    case LoadBindingType::String:
        return type == StoredValueType::String;
    case LoadBindingType::Number:
        return type == StoredValueType::Number;
    case LoadBindingType::Boolean:
        return type == StoredValueType::Boolean;
    case LoadBindingType::Color:
        return type == StoredValueType::Color;
    }
    return false;
}
} // namespace

const LoadUnit *FindLoadUnit(const LoadPlan &plan, std::string_view id)
{
    const auto found = std::find_if(plan.components.begin(), plan.components.end(),
                                    [id](const LoadUnit &unit) { return unit.id == id; });
    return found == plan.components.end() ? nullptr : &*found;
}

bool IsInterfaceSource(std::string_view text, ComponentSource metadata, CatalogLease catalog)
{
    if (!catalog) {
        LoadSemanticError(metadata, 0, "catalog is required");
    }
    if (text.size() > kMaxLoadFileBytes) {
        LoadSemanticError(metadata, 0, "DSL source exceeds 1 MiB limit");
    }
    try {
        const auto first =
            compiler::Lexer(
                std::string(text), true,
                {SourceId{1}, metadata.source_path.empty() ? "<memory>" : metadata.source_path})
                .ReadRootIdentifier();
        if (first.text == "export" || first.text == "document" || first.text == "import" ||
            first.text == "component" || first.text == "const") {
            const auto *domain = catalog->FindDomain(ReadLoadSyntax(text, metadata).name);
            return domain && domain->strategy == DomainStrategy::LoadInterface;
        }
        const auto *domain = catalog->FindDomain(first.text);
        return domain && domain->strategy == DomainStrategy::LoadInterface;
    } catch (const compiler::CompilerError &error) {
        throw LoadFailure(
            {LoadStage::Syntax, metadata, error.Line(), error.Message(), error.Span()});
    }
}

LoadPlan CompileLegacyLoadPlan(const PreparedComponent &prepared, ComponentSource metadata,
                               std::filesystem::path package_root)
{
    if (!prepared || prepared.SourceBytes() > kMaxLoadFileBytes) {
        LoadSemanticError(metadata, 0,
                          "legacy plan requires a valid prepared component within 1 MiB");
    }
    if (package_root.empty()) {
        LoadSemanticError(metadata, prepared.Root().line, "package root is required");
    }
    LoadPlan plan;
    plan.source = std::move(metadata);
    plan.package_root = package_root.lexically_normal();
    plan.source_bytes = prepared.SourceBytes();
    auto path = std::filesystem::path(plan.source.source_path);
    if (path.is_absolute()) {
        path = path.lexically_relative(plan.package_root);
    }
    const auto line = prepared.Root().line;
    plan.components.push_back({"master",
                               LoadRelativePath(path.generic_string(), plan.source, line),
                               LoadPhase::Critical,
                               {},
                               line});
    return plan;
}

LoadPlan CompileLoadPlan(std::string_view text, ComponentSource metadata,
                         std::filesystem::path package_root, CatalogLease catalog)
{
    const auto syntax = ReadLoadSyntax(text, metadata);
    if (!catalog || package_root.empty()) {
        LoadSemanticError(metadata, syntax.line, "catalog and package root are required");
    }
    const auto *descriptor = catalog->FindDomain(syntax.name);
    if (!descriptor) {
        const auto prepared = PrepareVisualSyntax(syntax, metadata, text.size(), {}, catalog);
        return CompileLegacyLoadPlan(prepared, std::move(metadata), std::move(package_root));
    }
    LoadDefinition definition;
    try {
        const SourceOrigin origin{syntax.span.source, metadata.source_path};
        LiteralDomainValues values(catalog);
        const auto bound = DomainBinder(catalog, origin).Bind(syntax, values);
        definition = LoadingDomainHandler(origin).Lower(*bound);
    } catch (const DomainBindingError &error) {
        throw LoadFailure(
            {LoadStage::Semantic, metadata, error.Line(), error.Message(), error.Span()});
    }

    LoadPlan plan;
    plan.source = std::move(metadata);
    plan.package_root = package_root.lexically_normal();
    plan.source_bytes = text.size();
    plan.version = 2;
    plan.legacy = false;
    plan.layout_path = std::move(definition.layout_path);
    plan.components = std::move(definition.components);
    plan.bindings = std::move(definition.bindings);
    return plan;
}

void ValidateUnitBindings(const LoadPlan &plan, const PreparedNode &node,
                          const ComponentSource &source)
{
    if (!plan.legacy) {
        if (node.model_contract) {
            for (const auto &slot : node.model_contract->slots) {
                const auto binding = std::find_if(
                    plan.bindings.begin(), plan.bindings.end(),
                    [&slot](const LoadBinding &value) { return value.name == slot.name; });
                if (binding == plan.bindings.end()) {
                    LoadSemanticError(source, node.line, "undeclared model: " + slot.name);
                }
                for (const auto &constraint : slot.constraints) {
                    if (!BindingMatches(*binding, constraint.value.stored_type) ||
                        !constraint.Accepts(binding->initial)) {
                        LoadSemanticError(source, node.line,
                                          "Binding initial violates model contract: " + slot.name);
                    }
                }
            }
        }
        for (const auto &use : node.bindings) {
            const auto declaration = std::find_if(
                plan.bindings.begin(), plan.bindings.end(),
                [&use](const LoadBinding &binding) { return binding.name == use.name; });
            if (declaration == plan.bindings.end()) {
                LoadSemanticError(source, node.line, "undeclared binding: " + use.name);
            }
            const auto *spec = node.property_contract ? node.property_contract->Property(use.target)
                                                      : FindProperty(use.target);
            if (!spec || !BindingMatches(*declaration, spec->stored_type) ||
                !ValidPropertyValue(*spec, declaration->initial) ||
                (node.property_contract &&
                 !node.property_contract->Validate(use.target, declaration->initial))) {
                LoadSemanticError(source, node.line,
                                  "binding type/initial is incompatible with target: " + use.name);
            }
        }
    }
    for (const auto &child : node.children) {
        ValidateUnitBindings(plan, child, source);
    }
}

void ValidatePreparedUnit(const LoadPlan &plan, std::string_view id,
                          const PreparedComponent &prepared)
{
    const auto *unit = FindLoadUnit(plan, id);
    if (!unit || !prepared) {
        LoadSemanticError(plan.source, unit ? unit->line : 0,
                          "unknown or invalid prepared unit: " + std::string(id));
    }
    if (!prepared.Source().component_id.empty() && prepared.Source().component_id != id) {
        LoadSemanticError(prepared.Source(), 0, "prepared component identity does not match unit");
    }
    if (prepared.SourceBytes() > kMaxLoadFileBytes) {
        LoadSemanticError(prepared.Source(), 0, "prepared unit source exceeds 1 MiB limit");
    }
    ValidateUnitBindings(plan, prepared.Root(), prepared.Source());
}

} // namespace prism::runtime
