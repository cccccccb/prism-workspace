#include "prism/compiler/error.hpp"
#include "prism/compiler/lexer.hpp"
#include "prism/runtime/dsl_frontend.hpp"
#include "prism/runtime/dsl_syntax.hpp"
#include "prism/runtime/load_plan.hpp"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <variant>

namespace {
using namespace prism::runtime;

const SyntaxDocumentExport &Entry(const SyntaxDocument &document)
{
    return std::get<SyntaxDocumentExport>(document.declarations.back());
}

std::string_view Slice(std::string_view source, SourceSpan span)
{
    assert(span.begin.offset <= span.end.offset && span.end.offset <= source.size());
    return source.substr(span.begin.offset, span.end.offset - span.begin.offset);
}

void Reject(std::string_view source, std::string_view expected)
{
    try {
        ParseDocument(source, {SourceId{91}, "memory://bad.prism"});
    } catch (const prism::compiler::CompilerError &error) {
        if (error.Message().find(expected) == std::string::npos) {
            std::fprintf(stderr, "expected %s; actual %s\n", std::string(expected).c_str(),
                         error.what());
        }
        assert(error.Message().find(expected) != std::string::npos);
        assert(error.Span().source == SourceId{91});
        assert(error.Origin().uri == "memory://bad.prism");
        assert(error.Line() == static_cast<int>(error.Span().begin.line));
        return;
    }
    assert(false);
}

void CheckDeclarations()
{
    const std::string source = R"(import Prism.Core as Core;
import "./Toolbar.prism" as Toolbar;
import resource "res://notes/assets/cover.png" as Cover;
const Gap: Core.Number = 12;
export const Accent: Core.Color = #4288FF;
component Private(title: Core.String = "Notes", children: Core.Nodes = [], gap: Core.Number = Gap,) {
    Unknown.Container(spacing: Gap) {
        UI.Text($title)
        Core.Content($children)
    }.UI.padding(12)
}
export component Public(visible: Core.Boolean = true) { Private(title: "Hello") }
export document Master(title: Core.String = "Notes", progress: Core.Number) {
    Load.Interface(layout: Toolbar.Root) {
        Load.Unit(component: Toolbar.Toolbar(title: $model.title, values: [false, #12345678, 0x12, -1.5, UI.Align.Center,],))
        UI.Image(Cover)
    }
})";
    const auto document = ParseDocument(source, {SourceId{7}, "res://notes/master.prism"});
    assert(document.imports.size() == 3 && document.declarations.size() == 5);
    assert(document.origin.id == SourceId{7});
    assert(document.span.source == SourceId{7} && Slice(source, document.span) == source);
    assert(document.imports[0].kind == SyntaxImportKind::Module);
    assert(document.imports[0].target.text == "Prism.Core");
    assert(document.imports[1].kind == SyntaxImportKind::Source);
    assert(document.imports[2].kind == SyntaxImportKind::Resource);
    assert(document.imports[2].alias.text == "Cover");
    assert(Slice(source, document.imports[1].span) == "import \"./Toolbar.prism\" as Toolbar;");
    assert(Slice(source, document.imports[2].target.span) == "\"res://notes/assets/cover.png\"");
    const auto &gap = std::get<SyntaxConstant>(document.declarations[0]);
    assert(!gap.exported && gap.type.text == "Core.Number" &&
           std::get<double>(gap.value.data) == 12);
    const auto &accent = std::get<SyntaxConstant>(document.declarations[1]);
    assert(accent.exported && std::get<ColorValue>(accent.value.data).rgba == 0x4288ffff);
    const auto &component = std::get<SyntaxComponent>(document.declarations[2]);
    assert(!component.exported && component.parameters.size() == 3);
    assert(std::get<std::string>(component.parameters[0].default_value->data) == "Notes");
    assert(std::get<SyntaxValue::List>(component.parameters[1].default_value->data).empty());
    assert(std::get<IdentifierValue>(component.parameters[2].default_value->data).name == "Gap");
    assert(Slice(source, component.parameters[0].span) == "title: Core.String = \"Notes\"");
    assert(component.root.name == "Unknown.Container");
    assert(component.root.modifiers[0].name == "UI.padding");
    assert(Slice(source, component.root.modifiers[0].span) == ".UI.padding(12)");
    assert(std::get<SyntaxComponent>(document.declarations[3]).exported);
    const auto &master = Entry(document);
    assert(master.exported && !master.implicit && master.name.text == "Master");
    assert(master.models.size() == 2 && master.models.front().name.text == "title");
    assert(std::get<std::string>(master.models.front().default_value->data) == "Notes");
    assert(!master.models.back().default_value);
    assert(Slice(source, master.models.front().span) == "title: Core.String = \"Notes\"");
    assert(master.root.name == "Load.Interface");
    const auto call = std::get<SyntaxValue::Call>(master.root.children[0].arguments[0].value.data);
    assert(call->name == "Toolbar.Toolbar" && call->arguments.size() == 2);
    assert(std::get<BindingValue>(call->arguments[0].value.data).name == "model.title");
    const auto &list = std::get<SyntaxValue::List>(call->arguments[1].value.data);
    assert(list.size() == 5 && !std::get<bool>(list[0].data));
    assert(std::get<ColorValue>(list[1].data).rgba == 0x12345678);
    assert(std::get<double>(list[2].data) == 18 && std::get<double>(list[3].data) == -1.5);
    assert(std::get<IdentifierValue>(list[4].data).name == "UI.Align.Center");
    assert(Slice(source, call->name_span) == "Toolbar.Toolbar");
    assert(Slice(source, call->arguments[0].name_span) == "title");
    assert(Slice(source, call->arguments[0].value.span) == "$model.title");
    assert(Slice(source, master.root.name_span) == "Load.Interface");
    auto copy = document;
    assert(std::get<SyntaxValue::Call>(Entry(copy).root.children[0].arguments[0].value.data) ==
           call);
}

void CheckRootAndNames()
{
    const auto contextual = ParseDocument(
        "component Wrapper(component: Core.Node) { UI.document(component: $component) }");
    const auto &wrapper = std::get<SyntaxComponent>(contextual.declarations.front());
    assert(wrapper.parameters.front().name.text == "component");
    assert(wrapper.root.name == "UI.document" &&
           wrapper.root.arguments.front().name == "component");

    SyntaxDocument detached;
    {
        std::string temporary = "Unknown(value: Other(\"owned\"))";
        detached = ParseDocument(temporary, {SourceId{90}, "memory://owned"});
        temporary.assign(temporary.size(), 'x');
    }
    const auto owned_call =
        std::get<SyntaxValue::Call>(Entry(detached).root.arguments[0].value.data);
    assert(owned_call->name == "Other" &&
           std::get<std::string>(owned_call->arguments[0].value.data) == "owned");
    const auto scalars = ParseSyntax("Unknown(-0x12, 0.75, -2, \"a\\n\\t\\r\\\\\\\"\")");
    assert(std::get<double>(scalars.arguments[0].value.data) == -18);
    assert(std::get<double>(scalars.arguments[1].value.data) == 0.75);
    assert(std::get<double>(scalars.arguments[2].value.data) == -2);
    assert(std::get<std::string>(scalars.arguments[3].value.data) == "a\n\t\r\\\"");

    const auto root = ParseDocument("Custom.View(value: Unknown.Call(Other(), [Third(1)]))");
    assert(Entry(root).implicit && Entry(root).exported && Entry(root).name.text == "Default");
    assert(Entry(root).root.name == "Custom.View");
    const auto qualified = ParseSyntax("Visual.state(when: true)");
    assert(qualified.name == "Visual.state" && qualified.modifiers.empty());
    const auto modified = ParseSyntax("UI.Visual().state(when: true).Custom.motion(2)");
    assert(modified.name == "UI.Visual" && modified.modifiers.size() == 2);
    assert(modified.modifiers[1].name == "Custom.motion");
    assert(ParseSyntax("UI.Card { UI.Text(\"x\") }.padding(12)").modifiers.size() == 1);
    assert(ParseSyntax("export document Main { Text(\"x\") }").name == "Text");
    assert(PrepareComponent("export document Main { Text(\"x\") }").Root().kind == Kind::Text);
    assert(IsInterfaceSource("export document Main { Interface() }"));
    assert(IsInterfaceSource("// fast header remains body-independent\n Interface(broken"));
    for (const auto source :
         {"import Prism.Controls as UI; UI.Text(\"x\")", "export component Main() { Text(\"x\") }",
          "const Gap: Number = 12; export document Main { Text(\"x\") }",
          "document Main { Text(\"x\") }",
          "export document Main(title: Core.String) { Text($title) }",
          "export document A { Text(\"a\") } export document B { Text(\"b\") }"}) {
        try {
            ParseSyntax(source);
            assert(false);
        } catch (const prism::compiler::CompilerError &error) {
            assert(error.Message().find("require document binding") != std::string::npos);
        }
    }
    try {
        PrepareComponent("Custom.Unknown()");
        assert(false);
    } catch (const LoadFailure &failure) {
        assert(failure.Diagnostic().stage == LoadStage::Semantic);
    }
    try {
        PrepareComponent("Text(\"x\", font: Other())");
        assert(false);
    } catch (const LoadFailure &failure) {
        assert(failure.Diagnostic().stage == LoadStage::Semantic);
    }
}

void CheckSpans()
{
    const std::string source =
        "// first\r\nexport document Main {\r\n  UI.Text(\"中文\", value: $model.name)\r\n}\r\n";
    const auto document = ParseDocument(source, {SourceId{42}, "memory://unicode.prism"});
    const auto &node = Entry(document).root;
    assert(node.line == 3 && node.name_span.begin.line == 3 && node.name_span.begin.column == 3);
    assert(node.span.source == SourceId{42});
    assert(Slice(source, node.arguments[0].value.span) == "\"中文\"");
    assert(node.arguments[1].span.begin.column == 21); // Byte columns, not glyph columns.
    assert(document.span.end == (prism::compiler::SourcePosition{source.size(), 5, 1}));
    const auto second = ParseDocument("Other()", {SourceId{43}, "res://other.prism"});
    assert(Entry(second).root.span.source != node.span.source);
    const auto tokens = prism::compiler::Lexer("A\rB\r\nC\nD", true).Tokenize();
    assert(tokens[1].span.begin.line == 2 && tokens[2].span.begin.line == 3 &&
           tokens[3].span.begin.line == 4);
    try {
        PrepareComponent("Card {\r\n  Text(\"x\"\r\n}", {"main", "ui/bad.prism", ""});
        assert(false);
    } catch (const LoadFailure &failure) {
        assert(failure.Diagnostic().stage == LoadStage::Syntax);
        assert(failure.Diagnostic().source.source_path == "ui/bad.prism");
        assert(failure.Diagnostic().span->begin.line == 3 &&
               failure.Diagnostic().span->begin.column == 1);
        assert(std::string(failure.what()).find("ui/bad.prism:3:1") != std::string::npos);
    }
    try {
        ParseDocument("export document Main { UI.Text(", {SourceId{88}, "memory://unfinished"});
        assert(false);
    } catch (const prism::compiler::CompilerError &error) {
        assert(error.Span().begin.offset == 31 && error.Span().end.offset == 31);
        assert(error.Span().begin.column == 32);
    }
}

void CheckFailuresAndBudgets()
{
    Reject("", "expected declaration");
    Reject("import Prism.Core Core; Text()", "expected 'as'");
    Reject("import Prism.Core as Core Text()", "expected ';'");
    Reject("import Prism.Core as X; import \"a\" as X; Text()", "duplicate");
    Reject("import Prism.Core as X; export component X() { Text() }", "duplicate");
    Reject("export document A { Text() } import Prism.Core as Core;", "imports must precede");
    Reject("export document A { Text() } export const A: Number = 1;", "duplicate");
    Reject("component A(x: Number, x: String) { Text() }", "duplicate parameter");
    Reject("component A(x Number) { Text() }", "expected ':'");
    Reject("component A() { Text() Text() }", "single declaration root");
    Reject("export document Main {}", "expected identifier");
    Reject("export Text()", "expected component, const or document");
    Reject("Text() import Prism.Core as Core;", "after root");
    Reject("const Gap: Number = 12", "expected ';'");
    Reject("const Gap: Number = $model;", "cannot contain a binding");
    Reject("const Gap: Number = [One, [$model]];", "cannot contain a binding");
    Reject("component A(x: Number = Other()) { Text() }", "cannot contain a call");
    Reject("UI.()", "expected identifier");
    Reject("UI.Text().padding", "expected '('");
    Reject("UI.Text($model.)", "expected identifier");
    Reject("UI.Text($1)", "expected identifier");
    Reject("UI.Text(@)", "unexpected character");
    Reject("UI.Text(\"a\\q\")", "unsupported string escape");
    Reject("UI.Text(\"a\n\")", "unescaped control character");
    Reject("UI.Text(\"a)", "unterminated string");
    Reject("UI.Text(#123)", "color must have");
    Reject("UI.Text(1.2.3)", "invalid or out-of-range number");
    Reject("UI.Text(0x)", "invalid hex number");
    Reject("UI.Text(0xFFFFFFFFFFFFFFFFF)", "out-of-range number");
    Reject("UI.Text(" + std::string(400, '9') + ")", "out-of-range number");
    Reject(std::string(1024 * 1024 + 1, ' '), "1 MiB");
    std::string tokens;
    for (int i = 0; i < 33000; ++i) {
        tokens += "A ";
    }
    tokens += tokens;
    Reject(tokens, "token count");
    std::string nodes = "Root {";
    for (int i = 0; i < 8192; ++i) {
        nodes += "Child() ";
    }
    Reject(nodes + "}", "component nesting or count");
    std::string nested;
    for (int i = 0; i < 66; ++i) {
        nested += "A {";
    }
    Reject(nested + std::string(66, '}'), "component nesting");
    Reject("A(" + std::string(66, '[') + "0" + std::string(66, ']') + ")", "value nesting");
    std::string calls = "A(";
    for (int i = 0; i < 66; ++i) {
        calls += "Other(";
    }
    Reject(calls + "0" + std::string(67, ')'), "value nesting");
}

void CheckDesignFixtures()
{
    const auto root =
        std::filesystem::canonical("/proc/self/exe").parent_path() / "fixtures/dsl-modules";
    unsigned id = 101;
    for (const auto file : {"master.prism", "preview.prism", "ui/Layout.prism", "ui/Toolbar.prism",
                            "widgets/ui/Section.prism"}) {
        std::ifstream input(root / file, std::ios::binary);
        assert(input);
        const std::string source((std::istreambuf_iterator<char>(input)), {});
        const auto document =
            ParseDocument(source, {SourceId{id++}, std::string("fixture://") + file});
        assert(!document.imports.empty() && !document.declarations.empty());
        assert(document.span.end.offset == source.size());
        if (std::string_view(file) == "master.prism") {
            assert(document.imports.size() == 7 && document.declarations.size() == 2);
            assert(Entry(document).name.text == "Master");
        }
    }
}
} // namespace

int main()
{
    CheckDeclarations();
    CheckRootAndNames();
    CheckSpans();
    CheckFailuresAndBudgets();
    CheckDesignFixtures();
    std::puts("DSL documents: declarations, imports, qualified expressions, spans, budgets and 5 "
              "design fixtures passed");
}
