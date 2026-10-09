#include "dsl_module_graph_p.hpp"

namespace prism::runtime {
namespace module_detail {
struct DeclarationVisitor {
    DeclarationInfo operator()(const SyntaxComponent &value) const
    {
        return {value.name, ModuleSymbolKind::Component, value.exported, false};
    }

    DeclarationInfo operator()(const SyntaxConstant &value) const
    {
        return {value.name, ModuleSymbolKind::Constant, value.exported, false};
    }

    DeclarationInfo operator()(const SyntaxDocumentExport &value) const
    {
        return {value.name, ModuleSymbolKind::Document, value.exported, value.implicit};
    }
};

DeclarationInfo Describe(const SyntaxDeclaration &declaration)
{
    return std::visit(DeclarationVisitor{}, declaration);
}

ModuleSymbol PublicFileSymbol(const ResolvedModuleGraph &graph, SourceId file,
                              const SyntaxName &name, SourceOrigin origin)
{
    const auto *scope = graph.Scope(file);
    const auto it = scope->declarations.find(name.text);
    if (it == scope->declarations.end()) {
        throw ModuleError(ModuleErrorCode::UnknownSymbol, "Unknown export: " + name.text, origin,
                          name.span);
    }
    const auto &symbol = it->second;
    const auto &declaration =
        graph.Source(file)->document.declarations[symbol.declaration.value - 1];
    if (!Describe(declaration).exported) {
        throw ModuleError(ModuleErrorCode::NotExported, "Private declaration: " + name.text, origin,
                          name.span);
    }
    return symbol;
}
} // namespace module_detail

std::span<const ModuleSourceUnit> ResolvedModuleGraph::Sources() const
{
    return sources_;
}

std::span<const ResolvedModuleEntry> ResolvedModuleGraph::Entries() const
{
    return entries_;
}

const ModuleSourceUnit *ResolvedModuleGraph::Source(SourceId id) const
{
    return id.value && id.value <= sources_.size() ? &sources_[id.value - 1] : nullptr;
}

const ModuleFileScope *ResolvedModuleGraph::Scope(SourceId id) const
{
    return Source(id) ? &scopes_[id.value - 1] : nullptr;
}

const std::map<ModuleId, ResolvedModuleRecord> &ResolvedModuleGraph::Modules() const
{
    return modules_;
}

const ModuleBuildContext &ResolvedModuleGraph::Context() const
{
    return context_;
}

ModuleIndexLease ResolvedModuleGraph::Index() const
{
    return index_;
}

std::shared_ptr<const ResourceContext> ResolvedModuleGraph::Resources() const
{
    return resources_;
}

std::span<const ResourceLease> ResolvedModuleGraph::DataResources() const
{
    return data_;
}

ModuleSymbol ResolvedModuleGraph::Resolve(SourceId source, const SyntaxName &name,
                                          DeclarationId owner) const
{
    const auto *unit = Source(source);
    if (!unit) {
        throw ModuleError(ModuleErrorCode::Missing, "Source is not in this graph");
    }
    const auto &scope = scopes_[source.value - 1];
    if (owner) {
        if (owner.value > unit->document.declarations.size()) {
            throw ModuleError(ModuleErrorCode::UnknownSymbol, "Invalid declaration scope",
                              unit->document.origin, name.span);
        }
        const auto *component =
            std::get_if<SyntaxComponent>(&unit->document.declarations[owner.value - 1]);
        const auto *document =
            std::get_if<SyntaxDocumentExport>(&unit->document.declarations[owner.value - 1]);
        if (!component && !document) {
            throw ModuleError(ModuleErrorCode::UnknownSymbol,
                              "Parameter scope must be a component/document", unit->document.origin,
                              name.span);
        }
        const auto &parameters = component ? component->parameters : document->models;
        for (std::size_t i = 0; i < parameters.size(); ++i) {
            if (parameters[i].name.text == name.text) {
                return {ModuleSymbolKind::Parameter, unit->module, source, owner, {}, i, {}, {}};
            }
        }
    }
    const auto dot = name.text.find('.');
    if (dot == name.text.npos) {
        if (const auto resource = scope.resources.find(name.text);
            resource != scope.resources.end()) {
            ModuleSymbol symbol;
            symbol.kind = ModuleSymbolKind::Resource;
            symbol.module = resource->second.value->reference.module;
            symbol.source = source;
            symbol.resource = resource->second;
            return symbol;
        }
        const auto declaration = scope.declarations.find(name.text);
        if (declaration != scope.declarations.end()) {
            return declaration->second;
        }
        const auto alias = scope.imports.find(name.text);
        if (alias != scope.imports.end()) {
            return {ModuleSymbolKind::Namespace,
                    alias->second.module,
                    alias->second.source,
                    {},
                    {},
                    {},
                    {},
                    {}};
        }
    } else {
        const auto alias = scope.imports.find(name.text.substr(0, dot));
        if (alias != scope.imports.end()) {
            SyntaxName member{name.text.substr(dot + 1), name.span};
            if (alias->second.source.value) {
                return module_detail::PublicFileSymbol(*this, alias->second.source, member,
                                                       unit->document.origin);
            }
            const auto &exports = modules_.at(alias->second.module).exports;
            const auto symbol = exports.find(member.text);
            if (symbol != exports.end()) {
                return symbol->second;
            }
            const auto separator = member.text.find('.');
            if (separator != member.text.npos) {
                const auto type = exports.find(member.text.substr(0, separator));
                if (type != exports.end() && type->second.kind == ModuleSymbolKind::ValueType) {
                    const auto *descriptor =
                        index_->Catalog()->FindValueType(type->second.value_type);
                    for (std::size_t i = 0; i < descriptor->members.size(); ++i) {
                        if (descriptor->members[i].name == member.text.substr(separator + 1)) {
                            auto result = type->second;
                            result.kind = ModuleSymbolKind::EnumMember;
                            result.enum_member = i;
                            return result;
                        }
                    }
                }
            }
        }
    }
    throw ModuleError(ModuleErrorCode::UnknownSymbol, "Unknown symbol: " + name.text,
                      unit->document.origin, name.span);
}

ExtensionKey ResolvedModuleGraph::ResolveExtension(SourceId source, const SyntaxName &name) const
{
    if (name.text.find('.') != name.text.npos) {
        const auto symbol = Resolve(source, name);
        if (symbol.kind == ModuleSymbolKind::Extension) {
            return symbol.extension;
        }
        throw ModuleError(ModuleErrorCode::UnknownSymbol,
                          "Expected registered extension: " + name.text,
                          Source(source)->document.origin, name.span);
    }
    const auto *scope = Scope(source);
    if (!scope) {
        throw ModuleError(ModuleErrorCode::Missing, "Missing extension scope");
    }
    std::optional<ExtensionKey> result;
    for (const auto &[alias, space] : scope->imports) {
        if (space.source.value) {
            continue;
        }
        const auto &exports = modules_.at(space.module).exports;
        const auto symbol = exports.find(name.text);
        if (symbol == exports.end() || symbol->second.kind != ModuleSymbolKind::Extension) {
            continue;
        }
        if (result && *result != symbol->second.extension) {
            throw ModuleError(ModuleErrorCode::UnknownSymbol,
                              "Ambiguous extension; qualify its module: " + name.text,
                              Source(source)->document.origin, name.span);
        }
        result = symbol->second.extension;
    }
    if (!result) {
        throw ModuleError(ModuleErrorCode::UnknownSymbol, "Unknown extension: " + name.text,
                          Source(source)->document.origin, name.span);
    }
    return *result;
}
} // namespace prism::runtime
