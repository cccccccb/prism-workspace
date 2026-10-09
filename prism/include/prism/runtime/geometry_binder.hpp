#pragma once
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/runtime/dsl_syntax.hpp"
#include "prism/runtime/property_binder.hpp"
#include <map>
#include <optional>
#include <variant>

namespace prism::runtime {
using GeometryValue = std::variant<PropertyValue, BoundThemeValue>;

// Synchronous compile services; never retained by Scene or immutable IR.
class GeometryValueResolver {
public:
    virtual ~GeometryValueResolver() = default;
    virtual GeometryKey Declaration(const SyntaxNode &) = 0;
    virtual std::optional<GeometryValue> Value(const SyntaxValue &,
                                               const GeometryFieldDescriptor &) = 0;
    virtual std::optional<GeometryKey> Recipe(const SyntaxValue &);
    virtual void Enter(const SyntaxNode &, std::size_t depth);
};

class LiteralGeometryValues : public GeometryValueResolver {
public:
    explicit LiteralGeometryValues(CatalogLease);
    GeometryKey Declaration(const SyntaxNode &) override;
    std::optional<GeometryValue> Value(const SyntaxValue &,
                                       const GeometryFieldDescriptor &) override;

private:
    CatalogLease catalog_;
};

struct BoundGeometry {
    GeometryKey declaration;
    std::optional<GeometryKey> recipe;
    std::variant<contracts::Contour, AttachedPanelRecipe> value;
    SourceSpan span;
};

class GeometryBinder {
public:
    GeometryBinder(CatalogLease, ComponentSource);
    BoundGeometry Bind(TypeId owner, const SyntaxNode &, GeometryValueResolver &);
    void CheckUsage(bool generated_parts, bool window_material, SourceSpan) const;

private:
    struct FieldValue {
        GeometryValue value;
        std::optional<unsigned> code;
    };

    using Fields = std::map<GeometryFieldRole, FieldValue>;
    CatalogLease catalog_;
    PropertyBinder errors_;
    bool written_{};
    const GeometryDescriptor &Descriptor(const SyntaxNode &, GeometryValueResolver &) const;
    Fields BindFields(const GeometryDescriptor &, const SyntaxNode &, GeometryValueResolver &,
                      std::optional<std::string_view> selector = {}) const;
    FieldValue Field(const GeometryFieldDescriptor &, GeometryValue, SourceSpan) const;
    const GeometryDescriptor *SelectRecipe(const GeometryDescriptor &, const SyntaxNode &,
                                           GeometryValueResolver &) const;
    contracts::Contour Path(const SyntaxNode &, GeometryValueResolver &) const;
    AttachedPanelRecipe Panel(const GeometryDescriptor &, const SyntaxNode &,
                              GeometryValueResolver &, std::string_view selector) const;
    contracts::LogicalPoint Point(const Fields &, GeometryFieldRole x = GeometryFieldRole::X,
                                  GeometryFieldRole y = GeometryFieldRole::Y) const;
    ContourNumber Number(const Fields &, GeometryFieldRole) const;
    ContourNumberBounds Bounds(const GeometryDescriptor &, GeometryFieldRole) const;
};
} // namespace prism::runtime
