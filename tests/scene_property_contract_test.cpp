#include "prism/runtime/dsl_frontend.hpp"
#include "prism/runtime/node_property_contract.hpp"
#include "prism/runtime/scene.hpp"
#include "support/region_transactions.hpp"
#include <cassert>
#include <memory>
#include <stdexcept>

using namespace prism;
using namespace prism::runtime;

namespace {
const ModuleId module{"Test.Runtime"};

ShapedText Shape(std::string_view text, double size)
{
    ShapedText result;
    result.width = text.size() * size * 0.5;
    result.height = size;
    return result;
}

CatalogLease Catalog(bool transitions = true)
{
    CatalogBuilder builder;
    const auto standard = StandardDslCatalog();
    for (const auto &item : standard->Modules()) {
        builder.AddModule(item);
    }
    for (const auto &item : standard->Geometries()) {
        builder.AddGeometry(item);
    }
    for (const auto &item : standard->Extensions()) {
        builder.AddExtension(item);
    }
    for (const auto &item : standard->ValueTypes()) {
        builder.AddValueType(item);
    }
    for (const auto &item : standard->Primitives()) {
        builder.AddPrimitive(item);
    }
    for (auto item : standard->Properties()) {
        if (item.target == DslProperty::ScaleX) {
            item.name = "zoom";
            item.max_value = 2;
            if (!transitions) {
                item.transition_kinds.clear();
            }
        }
        builder.AddProperty(std::move(item));
    }
    for (auto type : standard->Types()) {
        type.allowed_properties = 0;
        builder.AddType(std::move(type));
    }
    builder.AddModule({module, {ModuleId{"Prism.Core"}}});
    for (unsigned index = 1; index <= 2; ++index) {
        TypeDescriptor type;
        type.key = {module, StableSymbolId{index}};
        type.name = index == 1 ? "Narrow" : "Wide";
        type.properties = {NativePropertyKey(DslProperty::Width),
                           NativePropertyKey(DslProperty::Height)};
        type.bounds = {{type.properties.front(), 1, index == 1 ? 32.0 : 100.0}};
        builder.AddType(type);
    }
    return builder.Freeze();
}

void Build(Scene &scene)
{
    assert(scene.Build({1}));
    scene.AcknowledgeComposite();
}

template <typename F> void Reject(F operation)
{
    try {
        operation();
        assert(false);
    } catch (const std::invalid_argument &) {
    }
}

void RetainedLifetimeAndAtomicFanout()
{
    std::weak_ptr<const FrozenCatalog> retained;
    std::unique_ptr<Scene> scene;
    {
        auto catalog = Catalog();
        retained = catalog;
        auto prepared = PrepareComponent(
            "HStack { Wide(width:$size,height:20) Narrow(width:$size,height:20) }", {}, catalog);
        assert(prepared.Root().property_contract);
        const auto blueprint = LinkComponent(prepared);
        assert(blueprint.children[0].property_contract ==
               prepared.Root().children[0].property_contract);
        scene = std::make_unique<Scene>(blueprint, Shape);
    }
    assert(!retained.expired());
    scene->SetViewport({240, 40});
    assert(scene->SetBinding("size", 20.0));
    Build(*scene);
    assert(scene->Bounds({1, 1}).width == 20 && scene->Bounds({2, 1}).width == 20);
    assert(!scene->AcceptsBinding("size", 60.0));
    assert(!scene->SetBinding("size", 60.0));
    assert(scene->Bounds({1, 1}).width == 20 && scene->Bounds({2, 1}).width == 20);
    assert(!scene->SetProperty({2, 1}, DslProperty::Width, 60.0));
    assert(!scene->SetProperty({2, 1}, static_cast<DslProperty>(255), 1.0));
    assert(scene->AcceptsBinding("size", 30.0));
    assert(scene->SetBinding("size", 30.0));
    Build(*scene);
    assert(scene->Bounds({1, 1}).width == 30 && scene->Bounds({2, 1}).width == 30);
    assert(!prism::tests::ApplyBindingsForTest(*scene, {{"size", 60.0}}));
    assert(scene->Bounds({1, 1}).width == 30);
    scene.reset();
    assert(retained.expired());
}

contracts::ThemeSnapshot Theme(double width)
{
    contracts::ThemeSnapshot theme;
    theme.id = "test";
    theme.name = "Test";
    theme.generation = 1;
    theme.numbers = {{"size", width}};
    return theme;
}

void ThemeAndCandidateConstraints()
{
    const auto catalog = Catalog();
    const auto blueprint = LinkComponent(
        PrepareComponent("HStack { Narrow(width:\"@size\",height:20) }", {}, catalog));
    Scene scene(blueprint, Shape, {}, Theme(20));
    scene.SetViewport({100, 40});
    Build(scene);
    assert(scene.Bounds({1, 1}).width == 20);
    auto invalid = Theme(50);
    invalid.generation = 2;
    std::string diagnostic;
    assert(!scene.ApplyTheme(invalid, &diagnostic) && !diagnostic.empty());
    assert(scene.Bounds({1, 1}).width == 20);
    auto valid = Theme(25);
    valid.generation = 2;
    assert(scene.ApplyTheme(valid, &diagnostic));
    Build(scene);
    assert(scene.Bounds({1, 1}).width == 25);
    Reject([&] { Scene rejected(blueprint, Shape, {}, invalid); });
    auto forged = blueprint;
    forged.children.front().kind = Kind::Text;
    Reject([&] { Scene rejected(forged, Shape); });
}

void RegisteredAnimationProperties()
{
    const auto catalog = Catalog();
    const auto prepared =
        PrepareComponent("InteractionTarget(action:\"go\") { Visual(zoom:$scale)"
                         ".state(when:\"hovered\",scope:\"target\",zoom:1.5)"
                         ".transition(property:\"zoom\",durationMs:100,easing:\"linear\") }",
                         {}, catalog);
    assert(prepared.Root().children.front().transitions.front().property == DslProperty::ScaleX);
    assert(prepared.Root().children.front().state_rules.front().properties.front().id ==
           DslProperty::ScaleX);
    Scene scene(LinkComponent(prepared), Shape);
    assert(scene.SetBinding("scale", 1.25));
    assert(!scene.SetBinding("scale", 3.0));
    auto invalid = LinkComponent(prepared);
    invalid.children.front().state_rules.front().properties.front().value = 3.0;
    Reject([&] { Scene rejected(invalid, Shape); });
    const auto no_transition = Catalog(false);
    auto forbidden =
        LinkComponent(PrepareComponent("InteractionTarget { Visual(zoom:1) }", {}, no_transition));
    forbidden.children.front().transitions.push_back(
        {DslProperty::ScaleX, 100, animation::Easing::Linear, {}});
    Reject([&] { Scene rejected(forbidden, Shape); });
}

void SharedContracts()
{
    const auto prepared = PrepareComponent("HStack { Text(\"A\") Text(\"B\") Button(\"C\") }");
    const auto &children = prepared.Root().children;
    assert(children[0].property_contract == children[1].property_contract);
    assert(children[0].property_contract == children[2].children[0].property_contract);
    assert(children[0].property_contract != prepared.Root().property_contract);
    assert(prepared.RetainedBytes() >= sizeof(NodePropertyContract) * 3);
}
} // namespace

int main()
{
    RetainedLifetimeAndAtomicFanout();
    ThemeAndCandidateConstraints();
    RegisteredAnimationProperties();
    SharedContracts();
}
