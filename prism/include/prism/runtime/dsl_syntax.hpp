#pragma once
#include "prism/compiler/source.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace prism::runtime {

using compiler::SourceId;
using compiler::SourceOrigin;
using compiler::SourceSpan;

struct BindingValue {
    std::string name;
};

struct IdentifierValue {
    std::string name;
};

struct ColorValue {
    std::uint32_t rgba;
};

struct SyntaxCall;

struct SyntaxValue {
    using List = std::vector<SyntaxValue>;
    using Call = std::shared_ptr<const SyntaxCall>;
    std::variant<double, bool, std::string, BindingValue, IdentifierValue, ColorValue, List, Call>
        data;
    SourceSpan span{};
};

struct SyntaxArgument {
    std::string name; // Empty for a positional argument.
    SyntaxValue value;
    int line{1};
    SourceSpan span{};
    SourceSpan name_span{};
};

struct SyntaxCall {
    std::string name;
    std::vector<SyntaxArgument> arguments;
    SourceSpan span{};
    SourceSpan name_span{};
};

struct SyntaxModifier {
    std::string name;
    std::vector<SyntaxArgument> arguments;
    int line{1};
    SourceSpan span{};
    SourceSpan name_span{};
};

struct SyntaxNode {
    std::string name;
    std::vector<SyntaxArgument> arguments;
    std::vector<SyntaxNode> children;
    std::vector<SyntaxModifier> modifiers;
    int line{1};
    SourceSpan span{};
    SourceSpan name_span{};
    bool has_child_block{};
};

struct SyntaxName {
    std::string text;
    SourceSpan span{};
};

enum class SyntaxImportKind { Module, Source, Resource };

struct SyntaxImport {
    SyntaxImportKind kind{SyntaxImportKind::Module};
    SyntaxName target;
    SyntaxName alias;
    SourceSpan span{};
};

struct SyntaxParameter {
    SyntaxName name;
    SyntaxName type;
    std::optional<SyntaxValue> default_value;
    SourceSpan span{};
};

struct SyntaxComponent {
    SyntaxName name;
    bool exported{false};
    std::vector<SyntaxParameter> parameters;
    SyntaxNode root;
    SourceSpan span{};
};

struct SyntaxConstant {
    SyntaxName name;
    bool exported{false};
    SyntaxName type;
    SyntaxValue value;
    SourceSpan span{};
};

struct SyntaxDocumentExport {
    SyntaxName name;
    bool exported{false};
    bool implicit{false};
    SyntaxNode root;
    SourceSpan span{};
    std::vector<SyntaxParameter> models;
};

using SyntaxDeclaration = std::variant<SyntaxComponent, SyntaxConstant, SyntaxDocumentExport>;

struct SyntaxDocument {
    SourceOrigin origin;
    std::vector<SyntaxImport> imports;
    std::vector<SyntaxDeclaration> declarations;
    SourceSpan span{};
};

// Syntax only: names and import targets are opaque; no file IO or catalog lookup.
SyntaxDocument ParseDocument(std::string_view source, SourceOrigin origin = {});
// Single-root consumer adapter over ParseDocument. Rejects unresolved module declarations.
SyntaxNode ParseSyntax(std::string_view source, SourceOrigin origin = {});
} // namespace prism::runtime
