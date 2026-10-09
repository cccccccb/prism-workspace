#include "dsl_typed_module_p.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
CatalogLease TypedModuleIR::Catalog() const
{
    return catalog_;
}

ContentDigest TypedModuleIR::CatalogDigest() const
{
    return catalog_digest_;
}

const ModuleBuildContext &TypedModuleIR::Context() const
{
    return context_;
}

std::span<const TypedDeclaration> TypedModuleIR::Declarations() const
{
    return declarations_;
}

std::span<const TypedEntry> TypedModuleIR::Entries() const
{
    return entries_;
}

std::span<const TypedSource> TypedModuleIR::Sources() const
{
    return sources_;
}

const ModuleContentLock &TypedModuleIR::ContentLock() const
{
    return lock_;
}

const TypedDeclaration *TypedModuleIR::Declaration(const DeclarationRef &ref) const
{
    const auto found = declaration_indices_.find(ref);
    return found == declaration_indices_.end() ? nullptr : &declarations_[found->second];
}

TypedModuleBinder::TypedModuleBinder(ResolvedModuleLease graph, std::stop_token stop,
                                     ModuleBindingLimits limits)
    : graph_(std::move(graph)), stop_(stop), limits_(limits)
{
    if (!graph_ || !limits.declarations || limits.declarations > 4096 || !limits.nodes ||
        limits.nodes > 32768 || !limits.expressions || limits.expressions > 65536 ||
        !limits.depth || limits.depth > 64 || !limits.literal_bytes ||
        limits.literal_bytes > 8 * 1024 * 1024) {
        throw std::invalid_argument("Invalid module binding context/limits");
    }

    ir_.catalog_ = graph_->Index()->Catalog();
    ir_.catalog_digest_ = graph_->Index()->CatalogDigest();
    ir_.context_ = graph_->Context();
    ir_.lock_ = CreateModuleLock(*graph_);
}

DeclarationRef TypedModuleBinder::Ref(const ModuleSymbol &symbol)
{
    return {symbol.module, symbol.source, symbol.declaration};
}

void TypedModuleBinder::Fail(const DeclarationRef &owner, SourceSpan span,
                             std::string message) const
{
    const auto *source = graph_->Source(owner.source);
    throw ModuleError(ModuleErrorCode::InvalidSemantic, std::move(message),
                      source ? source->document.origin : SourceOrigin{}, span);
}

void TypedModuleBinder::Check(std::size_t depth) const
{
    CheckSourceCancellation(stop_);
    if (depth > limits_.depth) {
        throw ModuleError(ModuleErrorCode::Budget, "Module binding depth exceeded");
    }
}

const SyntaxDeclaration &TypedModuleBinder::Syntax(const DeclarationRef &ref) const
{
    return graph_->Source(ref.source)->document.declarations.at(ref.declaration.value - 1);
}

TypedDeclaration &TypedModuleBinder::Declaration(const DeclarationRef &ref)
{
    return ir_.declarations_.at(ir_.declaration_indices_.at(ref));
}

TypedModuleBinder::ExpectedValue TypedModuleBinder::Type(const ValueTypeKey &key) const
{
    const auto *type = ir_.catalog_->FindValueType(key);
    if (!type) {
        throw ModuleError(ModuleErrorCode::UnknownSymbol, "Missing registered value type");
    }
    return {key, type->contract, type->role};
}

TypedModuleBinder::ExpectedValue TypedModuleBinder::ResolveType(const DeclarationRef &owner,
                                                                const SyntaxName &name) const
{
    const auto symbol = graph_->Resolve(owner.source, name);
    if (symbol.kind != ModuleSymbolKind::ValueType) {
        Fail(owner, name.span, "Expected registered value type: " + name.text);
    }
    return Type(symbol.value_type);
}

TypedModuleBinder::ExpectedValue TypedModuleBinder::Property(const PropertyRef &ref) const
{
    const auto *property = ir_.catalog_->FindProperty(ref.property);
    return {property->value_type, static_cast<const ValueContract &>(*property),
            ValueTypeRole::Scalar};
}

void TypedModuleBinder::Signature(const DeclarationRef &ref, const SyntaxDeclaration &syntax)
{
    TypedDeclaration declaration;
    declaration.identity = ref;
    const std::vector<SyntaxParameter> *parameters = nullptr;
    if (const auto *component = std::get_if<SyntaxComponent>(&syntax)) {
        declaration.name = component->name.text;
        declaration.kind = ModuleSymbolKind::Component;
        declaration.span = component->span;
        parameters = &component->parameters;
    } else if (const auto *document = std::get_if<SyntaxDocumentExport>(&syntax)) {
        declaration.name = document->name.text;
        declaration.kind = ModuleSymbolKind::Document;
        declaration.span = document->span;
        parameters = &document->models;
    } else {
        const auto &constant = std::get<SyntaxConstant>(syntax);
        declaration.name = constant.name.text;
        declaration.kind = ModuleSymbolKind::Constant;
        declaration.span = constant.span;
        ResolveType(ref, constant.type);
    }

    if (parameters) {
        const auto *scope = graph_->Scope(ref.source);
        bool nodes_parameter{};
        for (const auto &parameter : *parameters) {
            Check(0);
            CountExpression();
            if (scope->declarations.contains(parameter.name.text) ||
                scope->imports.contains(parameter.name.text) ||
                scope->resources.contains(parameter.name.text)) {
                Fail(ref, parameter.name.span,
                     "Parameter/model shadows file symbol: " + parameter.name.text);
            }
            const auto type = ResolveType(ref, parameter.type);
            if (declaration.kind == ModuleSymbolKind::Document &&
                type.contract.stored_type == StoredValueType::Resource) {
                Fail(ref, parameter.type.span,
                     "Resource models require an owner resource protocol; use compile-time "
                     "resource parameters");
            }
            if (declaration.kind == ModuleSymbolKind::Document &&
                type.role != ValueTypeRole::Scalar) {
                Fail(ref, parameter.type.span, "Host models require scalar types");
            }
            if (type.role == ValueTypeRole::Nodes) {
                if (nodes_parameter) {
                    Fail(ref, parameter.type.span, "Component permits one Nodes parameter");
                }
                nodes_parameter = true;
            }
            declaration.parameters.push_back({parameter.name.text, *type.type, {}, parameter.span});
        }
    }
    if (ir_.declarations_.size() >= limits_.declarations) {
        throw ModuleError(ModuleErrorCode::Budget, "Declaration budget exceeded");
    }

    ir_.declaration_indices_.emplace(ref, ir_.declarations_.size());
    ir_.declarations_.push_back(std::move(declaration));
}

void TypedModuleBinder::Signatures()
{
    for (const auto &source : graph_->Sources()) {
        ir_.sources_.push_back({source.module, source.document.origin.id, source.source});
        for (std::size_t i = 0; i < source.document.declarations.size(); ++i) {
            Check(0);
            Signature({source.module, source.document.origin.id,
                       DeclarationId{static_cast<unsigned>(i + 1)}},
                      source.document.declarations[i]);
        }
    }
}

const TypedExpression &TypedModuleBinder::Constant(const DeclarationRef &ref, std::size_t depth)
{
    Check(depth);
    if (constant_marks_[ref] == 1) {
        Fail(ref, Declaration(ref).span, "Constant dependency cycle");
    }
    auto &declaration = Declaration(ref);
    if (declaration.constant) {
        return *declaration.constant;
    }

    constant_marks_[ref] = 1;
    const auto &syntax = std::get<SyntaxConstant>(Syntax(ref));
    declaration.constant =
        Expression(ref, syntax.value, ResolveType(ref, syntax.type), true, depth + 1);
    constant_marks_[ref] = 2;
    return *declaration.constant;
}

void TypedModuleBinder::Defaults()
{
    for (auto &declaration : ir_.declarations_) {
        Check(0);
        if (declaration.kind == ModuleSymbolKind::Constant) {
            Constant(declaration.identity, 0);
            continue;
        }
        const auto &syntax = Syntax(declaration.identity);
        const auto &parameters = declaration.kind == ModuleSymbolKind::Component
                                     ? std::get<SyntaxComponent>(syntax).parameters
                                     : std::get<SyntaxDocumentExport>(syntax).models;

        for (std::size_t i = 0; i < parameters.size(); ++i) {
            if (parameters[i].default_value) {
                declaration.parameters[i].default_value =
                    Expression(declaration.identity, *parameters[i].default_value,
                               Type(declaration.parameters[i].type), true, 0);
            }
        }
    }
}

TypedModuleLease TypedModuleBinder::Build()
{
    Check(0);
    Signatures();
    Defaults();

    for (auto &declaration : ir_.declarations_) {
        if (declaration.kind == ModuleSymbolKind::Constant) {
            continue;
        }
        const auto &syntax = Syntax(declaration.identity);
        const auto &root = declaration.kind == ModuleSymbolKind::Component
                               ? std::get<SyntaxComponent>(syntax).root
                               : std::get<SyntaxDocumentExport>(syntax).root;
        const auto symbol =
            graph_->Resolve(declaration.identity.source, {root.name, root.name_span});
        if (symbol.kind == ModuleSymbolKind::Domain) {
            BindDomain(declaration, root);
        } else {
            declaration.root = Node(declaration.identity, root, 0);
        }
    }

    CheckCalls();
    for (const auto &entry : graph_->Entries()) {
        ir_.entries_.push_back({entry.role, Ref(entry.symbol)});
    }
    Check(0);

    return std::make_shared<const TypedModuleIR>(std::move(ir_));
}

TypedModuleLease BindModule(ResolvedModuleLease graph, std::stop_token stop,
                            ModuleBindingLimits limits)
{
    return TypedModuleBinder(std::move(graph), stop, limits).Build();
}
} // namespace prism::runtime
