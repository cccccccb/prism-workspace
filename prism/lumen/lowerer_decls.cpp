#include "lowerer_p.hpp"

#include "sha256_p.hpp"

#include "prism/compiler/error.hpp"

#include <cmath>
#include <fstream>
#include <sstream>
#include <variant>

namespace prism::lumen {

IrLowerer::IrLowerer(const ModuleDag &dag, const CompileOptions &options)
    : dag_(dag), options_(options)
{
    ir_.content_digest = dag.content_digest;
    module_symbols_.resize(dag.modules.size());
}

const LoadedModule &IrLowerer::Module(std::uint32_t id) const
{
    return dag_.modules.at(id);
}

void IrLowerer::Error(std::uint32_t module_id, compiler::SourceSpan span, std::string message) const
{
    throw compiler::CompilerError(Module(module_id).ast.origin, span, std::move(message));
}

ir::StringSlice IrLowerer::InternString(std::string_view text)
{
    const std::string key(text);
    if (const auto it = interned_strings_.find(key); it != interned_strings_.end()) {
        return it->second;
    }

    const ir::StringSlice slice{static_cast<std::uint32_t>(ir_.string_pool.size()),
                                static_cast<std::uint32_t>(text.size())};
    ir_.string_pool.insert(ir_.string_pool.end(), text.begin(), text.end());
    interned_strings_.emplace(key, slice);
    return slice;
}

std::uint32_t IrLowerer::InternGradient(const contracts::GradientTemplate &tmpl)
{
    const std::uint32_t stop_offset = static_cast<std::uint32_t>(ir_.gradient_stops.size());
    const std::uint32_t stop_count = static_cast<std::uint32_t>(tmpl.stops.size());

    std::vector<ir::CompiledGradientStopDesc> stops;
    stops.reserve(stop_count);
    for (const auto &stop : tmpl.stops) {
        ir::CompiledGradientStopDesc desc;
        desc.offset = stop.offset;
        desc.rgba = (static_cast<std::uint32_t>(stop.r) << 24U) |
                    (static_cast<std::uint32_t>(stop.g) << 16U) |
                    (static_cast<std::uint32_t>(stop.b) << 8U) | static_cast<std::uint32_t>(stop.a);
        if (!stop.theme_token.empty()) {
            desc.theme_token = InternString(stop.theme_token);
        }
        stops.push_back(desc);
    }

    for (std::uint32_t i = 0; i < ir_.gradients.size(); ++i) {
        const auto &existing = ir_.gradients[i];
        if (existing.kind != static_cast<std::uint8_t>(tmpl.kind) ||
            existing.uses_theme_token != tmpl.uses_theme_token ||
            existing.angle_deg != tmpl.angle_deg || existing.stops.count != stop_count) {
            continue;
        }
        bool match = true;
        for (std::uint32_t k = 0; k < stop_count; ++k) {
            if (ir_.gradient_stops[existing.stops.offset + k] != stops[k]) {
                match = false;
                break;
            }
        }
        if (match) {
            return i;
        }
    }

    ir_.gradient_stops.insert(ir_.gradient_stops.end(), stops.begin(), stops.end());
    ir::CompiledGradientDesc desc;
    desc.kind = static_cast<std::uint8_t>(tmpl.kind);
    desc.uses_theme_token = tmpl.uses_theme_token;
    desc.angle_deg = tmpl.angle_deg;
    desc.stops = {stop_offset, stop_count};

    const std::uint32_t id = static_cast<std::uint32_t>(ir_.gradients.size());
    ir_.gradients.push_back(desc);
    return id;
}

std::uint32_t IrLowerer::RegisterAsset(std::string_view path, const compiler::SourceOrigin &origin,
                                       compiler::SourceSpan span)
{
    const std::string key(path);
    if (const auto it = asset_ids_.find(key); it != asset_ids_.end()) {
        return it->second;
    }

    ir::AssetDesc desc;
    desc.logical_path = InternString(path);
    const auto rel_path = (options_.assets_dir / std::filesystem::path(path)).generic_string();
    desc.resolved_relative_path = InternString(rel_path);

    if (options_.verify_assets && !dag_.package_root.empty()) {
        const auto full = dag_.package_root / options_.assets_dir / std::filesystem::path(path);
        std::ifstream file(full, std::ios::binary);
        if (!file) {
            throw compiler::CompilerError(origin, span, "Static asset not found: " + full.string());
        }
        std::ostringstream buf;
        buf << file.rdbuf();
        desc.content_digest = Sha256Hasher::Hash(buf.str());
    }

    const std::uint32_t id = static_cast<std::uint32_t>(ir_.assets.size());
    ir_.assets.push_back(desc);
    asset_ids_.emplace(key, id);
    return id;
}

ir::CompiledPackageIR IrLowerer::Lower()
{
    IndexModuleDeclarations();

    const LoadedModule &entry = Module(dag_.entry_module);
    bool found_entry = false;
    for (const auto &decl : entry.ast.declarations) {
        if (const auto *app = std::get_if<AppDecl>(&decl)) {
            LowerApp(dag_.entry_module, *app);
            found_entry = true;
            break;
        }
        if (const auto *preview = std::get_if<PreviewDecl>(&decl)) {
            LowerPreview(dag_.entry_module, *preview);
            found_entry = true;
            break;
        }
    }

    if (!found_entry) {
        Error(dag_.entry_module, {}, "Entry module must contain an 'app' or 'preview' declaration");
    }

    RunPostLoweringPasses();
    return std::move(ir_);
}

void IrLowerer::IndexModuleDeclarations()
{
    for (const auto &mod : dag_.modules) {
        auto &syms = module_symbols_[mod.id];

        for (const auto &use_decl : mod.ast.uses) {
            const std::uint32_t dep_id = mod.import_targets.at(use_decl.target);
            if (!use_decl.alias.empty()) {
                syms.aliases[use_decl.alias] = dep_id;
            }
            for (const auto &sym_name : use_decl.imported_names) {
                syms.imported_symbol_module[sym_name] = dep_id;
            }
        }

        for (const auto &decl : mod.ast.declarations) {
            if (const auto *st = std::get_if<StructDecl>(&decl)) {
                RegisterStruct(mod.id, *st);
            } else if (const auto *cn = std::get_if<ConstDecl>(&decl)) {
                RegisterConst(mod.id, *cn);
            } else if (const auto *pr = std::get_if<PresetDecl>(&decl)) {
                RegisterPreset(mod.id, *pr);
            } else if (const auto *comp = std::get_if<ComponentDecl>(&decl)) {
                syms.components[comp->name] = comp;
            } else if (const auto *beh = std::get_if<BehaviorDecl>(&decl)) {
                syms.behaviors[beh->name] = beh;
            } else if (const auto *view = std::get_if<ViewDecl>(&decl)) {
                syms.views[view->name] = view;
            }
        }
    }
}

ir::ValueType IrLowerer::ResolveTypeRef(std::uint32_t module_id, const TypeRef &type_ref,
                                        std::uint32_t &out_struct_layout) const
{
    out_struct_layout = ir::kInvalidIndex;
    if (type_ref.is_list && type_ref.element_type) {
        const auto it = struct_ids_.find(*type_ref.element_type);
        if (it == struct_ids_.end()) {
            Error(module_id, type_ref.span,
                  "Unknown list element struct '" + *type_ref.element_type + "'");
        }
        out_struct_layout = it->second;
        return ir::ValueType::List;
    }

    if (const auto builtin = FindBuiltinType(type_ref.name)) {
        return *builtin;
    }

    if (const auto it = struct_ids_.find(type_ref.name); it != struct_ids_.end()) {
        out_struct_layout = it->second;
        return ir::ValueType::Struct;
    }

    Error(module_id, type_ref.span, "Unknown type '" + type_ref.name + "'");
}

void IrLowerer::RegisterStruct(std::uint32_t module_id, const StructDecl &decl)
{
    if (struct_ids_.contains(decl.name)) {
        Error(module_id, decl.span, "Duplicate struct declaration '" + decl.name + "'");
    }

    const std::uint32_t field_offset = static_cast<std::uint32_t>(ir_.struct_fields.size());
    for (const auto &field : decl.fields) {
        std::uint32_t nested = ir::kInvalidIndex;
        const ir::ValueType type = ResolveTypeRef(module_id, field.type, nested);
        ir_.struct_fields.push_back({InternString(field.name), type, nested});
    }

    const std::uint32_t id = static_cast<std::uint32_t>(ir_.struct_layouts.size());
    ir_.struct_layouts.push_back(
        {InternString(decl.name), {field_offset, static_cast<std::uint32_t>(decl.fields.size())}});
    struct_ids_.emplace(decl.name, id);
}

void IrLowerer::RegisterConst(std::uint32_t module_id, const ConstDecl &decl)
{
    std::uint32_t layout = ir::kInvalidIndex;
    const ir::ValueType expected = ResolveTypeRef(module_id, decl.type, layout);
    EvalScope scope;
    scope.module_id = module_id;
    scope.allow_global_state = false;

    const BoundExpr value = CompileExpr(*decl.value, scope, expected);
    if (!value.is_static) {
        Error(module_id, decl.span, "'const' initializer must be a compile-time constant");
    }
    const_values_[decl.name] = value;
}

ir::LifecyclePoseDesc IrLowerer::CompileLifecyclePose(std::uint32_t module_id,
                                                      const LifecyclePoseAst &pose,
                                                      const EvalScope &scope,
                                                      std::vector<ir::PropAssign> &prop_pool,
                                                      const ir::LifecyclePoseDesc *base,
                                                      const std::vector<ir::PropAssign> *base_pool)
{
    ir::LifecyclePoseDesc out{};
    std::vector<ir::PropAssign> merged;
    if (base && base_pool) {
        out.motion_name = base->motion_name;
        merged.reserve(base->props.count + pose.properties.size());
        for (std::uint32_t i = 0; i < base->props.count; ++i) {
            merged.push_back((*base_pool)[base->props.offset + i]);
        }
    } else {
        merged.reserve(pose.properties.size());
    }

    for (const auto &prop : pose.properties) {
        if (prop.name == "motion") {
            const BoundExpr val = CompileExpr(*prop.value, scope, ir::ValueType::String);
            if (!val.is_static || val.static_value.kind != ir::ValueKind::String) {
                Error(module_id, prop.span,
                      "Lifecycle pose 'motion' must be a compile-time string literal");
            }
            out.motion_name = {val.static_value.u32_a, val.static_value.u32_b};
            continue;
        }

        std::vector<ir::PropId> targets;
        ExpandPropShorthand(prop.name, targets);
        if (targets.empty()) {
            Error(module_id, prop.span, "Unknown lifecycle pose property '" + prop.name + "'");
        }
        for (const ir::PropId pid : targets) {
            const auto &meta = ui::MetaOf(pid);
            if (!meta.Has(ui::PropFlags::VisualOnlyTransform) ||
                !meta.Has(ui::PropFlags::Animatable)) {
                Error(module_id, prop.span,
                      "Lifecycle pose only permits animatable Visual transform properties");
            }
            const auto *pdesc = DescribeProp(pid);
            const BoundExpr val = CompileExpr(*prop.value, scope, pdesc->type, pdesc->enum_domain);
            if (!val.is_static || val.static_value.kind != ir::ValueKind::Number) {
                Error(module_id, prop.span,
                      "Lifecycle pose values must be compile-time numeric constants");
            }
            bool replaced = false;
            for (auto &existing : merged) {
                if (existing.prop == pid) {
                    existing.value = val.static_value;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                merged.push_back({pid, val.static_value});
            }
        }
    }

    const std::uint32_t start = static_cast<std::uint32_t>(prop_pool.size());
    prop_pool.insert(prop_pool.end(), merged.begin(), merged.end());
    out.props = {start, static_cast<std::uint32_t>(merged.size())};
    return out;
}

ir::MagnifyDesc IrLowerer::CompileMagnify(std::uint32_t module_id, const MagnifyAst &mag,
                                          const EvalScope &scope)
{
    ir::MagnifyDesc out{};
    out.enabled = true;

    for (const auto &prop : mag.properties) {
        if (prop.name == "motion") {
            const BoundExpr val = CompileExpr(*prop.value, scope, ir::ValueType::String);
            if (!val.is_static || val.static_value.kind != ir::ValueKind::String) {
                Error(module_id, prop.span,
                      "magnify 'motion' must be a compile-time string literal");
            }
            out.motion_name = {val.static_value.u32_a, val.static_value.u32_b};
            continue;
        }

        const BoundExpr val = CompileExpr(*prop.value, scope, ir::ValueType::Number);
        if (!val.is_static || val.static_value.kind != ir::ValueKind::Number ||
            !std::isfinite(val.static_value.number_value)) {
            Error(module_id, prop.span,
                  "magnify '" + prop.name + "' must be a finite compile-time numeric constant");
        }
        const double num = val.static_value.number_value;
        if (prop.name == "scale") {
            if (num < 1.0 || num > 2.5) {
                Error(module_id, prop.span, "magnify 'scale' must be within [1.0, 2.5]");
            }
            out.scale = num;
        } else if (prop.name == "lift") {
            if (num < -64.0 || num > 64.0) {
                Error(module_id, prop.span, "magnify 'lift' must be within [-64.0, 64.0]");
            }
            out.lift = num;
        } else if (prop.name == "radius") {
            if (num < 16.0 || num > 512.0) {
                Error(module_id, prop.span, "magnify 'radius' must be within [16.0, 512.0]");
            }
            out.radius = num;
        } else {
            Error(module_id, prop.span, "Unknown magnify property '" + prop.name + "'");
        }
    }

    if (out.motion_name.length == 0U) {
        Error(module_id, mag.span, "magnify requires an explicit 'motion' transition name");
    }

    return out;
}

void IrLowerer::RegisterPreset(std::uint32_t module_id, const PresetDecl &decl)
{
    EvalScope scope;
    scope.module_id = module_id;
    scope.allow_global_state = false;

    ir::LifecyclePoseDesc enter_pose{};
    ir::LifecyclePoseDesc exit_pose{};

    const std::uint32_t base_prop_start = static_cast<std::uint32_t>(ir_.preset_props.size());
    if (!decl.base_preset.empty()) {
        const auto base_id = ResolvePresetId(module_id, decl.base_preset);
        if (!base_id) {
            Error(module_id, decl.span, "Unknown base preset '" + decl.base_preset + "'");
        }
        const auto &base = ir_.presets[*base_id];
        for (std::uint32_t i = 0; i < base.base_props.count; ++i) {
            ir_.preset_props.push_back(ir_.preset_props[base.base_props.offset + i]);
        }
        enter_pose = base.enter_pose;
        exit_pose = base.exit_pose;
    }

    for (const auto &prop : decl.properties) {
        const auto *desc = FindProp(prop.name);
        if (!desc) {
            Error(module_id, prop.span, "Unknown property '" + prop.name + "' in preset");
        }
        const BoundExpr val = CompileExpr(*prop.value, scope, desc->type, desc->enum_domain);
        if (!val.is_static) {
            Error(module_id, prop.span, "Preset properties must be static or @theme tokens");
        }
        ir_.preset_props.push_back({desc->id, val.static_value});
    }
    const std::uint32_t base_prop_count =
        static_cast<std::uint32_t>(ir_.preset_props.size()) - base_prop_start;

    const std::uint32_t state_start = static_cast<std::uint32_t>(ir_.state_overrides.size());
    for (const auto &state : decl.states) {
        const auto trigger = FindStateTrigger(state.trigger);
        if (!trigger) {
            Error(module_id, state.span, "Unknown state trigger '" + state.trigger + "'");
        }
        const std::uint32_t override_prop_start =
            static_cast<std::uint32_t>(ir_.preset_props.size());
        for (const auto &prop : state.properties) {
            std::vector<ir::PropId> targets;
            ExpandPropShorthand(prop.name, targets);
            if (targets.empty()) {
                Error(module_id, prop.span, "Unknown state property '" + prop.name + "'");
            }
            for (const ir::PropId pid : targets) {
                const auto *pdesc = DescribeProp(pid);
                const BoundExpr val =
                    CompileExpr(*prop.value, scope, pdesc->type, pdesc->enum_domain);
                ir_.preset_props.push_back({pid, val.static_value});
            }
        }
        const std::uint32_t override_prop_count =
            static_cast<std::uint32_t>(ir_.preset_props.size()) - override_prop_start;
        ir_.state_overrides.push_back({*trigger, {override_prop_start, override_prop_count}});
    }
    const std::uint32_t state_count =
        static_cast<std::uint32_t>(ir_.state_overrides.size()) - state_start;

    const std::uint32_t trans_start = static_cast<std::uint32_t>(ir_.transitions.size());
    for (const auto &motion : decl.motions) {
        const auto motion_slice = InternString(motion.motion_name);
        for (const auto &prop_name : motion.properties) {
            std::vector<ir::PropId> targets;
            ExpandPropShorthand(prop_name, targets);
            if (targets.empty()) {
                Error(module_id, motion.span, "Unknown motion property '" + prop_name + "'");
            }
            for (const ir::PropId pid : targets) {
                ir_.transitions.push_back({pid, motion_slice});
            }
        }
    }
    const std::uint32_t trans_count =
        static_cast<std::uint32_t>(ir_.transitions.size()) - trans_start;

    ir::FocusRingDesc focus_ring{};
    if (decl.focus_ring) {
        focus_ring.enabled = true;
        for (const auto &prop : decl.focus_ring->properties) {
            const auto kind = FindFocusRingProp(prop.name);
            if (!kind) {
                Error(module_id, prop.span, "Unknown focusRing property '" + prop.name + "'");
            }
            if (*kind == FocusRingProp::CornerRadius) {
                const BoundExpr v = CompileExpr(*prop.value, scope, ir::ValueType::Number);
                focus_ring.corner_radius = v.static_value.number_value;
            } else if (*kind == FocusRingProp::BorderWidth) {
                const BoundExpr v = CompileExpr(*prop.value, scope, ir::ValueType::Number);
                focus_ring.border_width = v.static_value.number_value;
            } else if (*kind == FocusRingProp::BorderColor) {
                const BoundExpr v = CompileExpr(*prop.value, scope, ir::ValueType::Color);
                focus_ring.border_color_token = {v.static_value.u32_a, v.static_value.u32_b};
            } else if (*kind == FocusRingProp::Motion) {
                const BoundExpr v = CompileExpr(*prop.value, scope, ir::ValueType::String);
                focus_ring.motion_name = {v.static_value.u32_a, v.static_value.u32_b};
            }
        }
    }

    if (decl.enter_pose) {
        const auto base_enter = enter_pose;
        enter_pose =
            CompileLifecyclePose(module_id, *decl.enter_pose, scope, ir_.preset_props,
                                 base_enter.Empty() ? nullptr : &base_enter, &ir_.preset_props);
    }
    if (decl.exit_pose) {
        const auto base_exit = exit_pose;
        exit_pose =
            CompileLifecyclePose(module_id, *decl.exit_pose, scope, ir_.preset_props,
                                 base_exit.Empty() ? nullptr : &base_exit, &ir_.preset_props);
    }

    const std::uint32_t preset_id = static_cast<std::uint32_t>(ir_.presets.size());
    ir_.presets.push_back({InternString(decl.name),
                           {base_prop_start, base_prop_count},
                           {state_start, state_count},
                           {trans_start, trans_count},
                           focus_ring,
                           enter_pose,
                           exit_pose});
    preset_ids_[decl.name] = preset_id;
    module_symbols_[module_id].presets[decl.name] = preset_id;
}

void IrLowerer::LowerApp(std::uint32_t module_id, const AppDecl &app)
{
    ir_.kind = ir::PackageKind::App;
    ir_.app_name = InternString(app.name);

    EvalScope init_scope;
    init_scope.module_id = module_id;
    init_scope.allow_global_state = false;

    for (const auto &field : app.state_fields) {
        if (slot_ids_.contains(field.name)) {
            Error(module_id, field.span, "Duplicate state slot '" + field.name + "'");
        }
        std::uint32_t struct_layout = ir::kInvalidIndex;
        const ir::ValueType type = ResolveTypeRef(module_id, field.type, struct_layout);

        ir::ScalarValue initial{};
        if (field.initial_value && type != ir::ValueType::List) {
            const BoundExpr v = CompileExpr(*field.initial_value, init_scope, type);
            initial = v.static_value;
        }

        const std::uint32_t slot_id = static_cast<std::uint32_t>(ir_.slots.size());
        ir_.slots.push_back(
            {InternString(field.name), type, struct_layout, field.is_local, initial});
        slot_ids_.emplace(field.name, slot_id);
    }

    for (const auto &action : app.actions) {
        if (action_ids_.contains(action.name)) {
            Error(module_id, action.span, "Duplicate action '" + action.name + "'");
        }
        const std::uint32_t param_start = static_cast<std::uint32_t>(ir_.action_params.size());
        for (const auto &param : action.params) {
            std::uint32_t ignored = ir::kInvalidIndex;
            const ir::ValueType ptype = ResolveTypeRef(module_id, param.type, ignored);
            ir_.action_params.push_back({InternString(param.name), ptype});
        }
        const std::uint32_t action_id = static_cast<std::uint32_t>(ir_.actions.size());
        ir_.actions.push_back({InternString(action.name),
                               {param_start, static_cast<std::uint32_t>(action.params.size())}});
        action_ids_.emplace(action.name, action_id);
    }

    for (const auto &region : app.regions) {
        const std::uint32_t region_id = static_cast<std::uint32_t>(ir_.regions.size());
        ir_.regions.push_back({InternString(region.name), ir::kInvalidIndex, region.phase});
        region_ids_.emplace(region.name, region_id);
    }

    if (app.layout_root) {
        EvalScope layout_scope;
        layout_scope.module_id = module_id;
        layout_scope.allow_global_state = true;
        BeginViewRefScope();
        ir_.root_node = LowerUiNode(*app.layout_root, ir::kInvalidIndex, layout_scope, 0);
        FinalizeViewRefScope();
    }

    for (std::size_t i = 0; i < app.regions.size(); ++i) {
        std::uint32_t view_module = module_id;
        const ViewDecl *view = ResolveRegionView(module_id, app.regions[i], view_module);
        if (!view || !view->root) {
            Error(module_id, app.regions[i].span,
                  "Cannot resolve region view '" + app.regions[i].target_view + "'");
        }
        EvalScope view_scope;
        view_scope.module_id = view_module;
        view_scope.allow_global_state = true;
        BeginViewRefScope();
        ir_.regions[i].root_node = LowerUiNode(*view->root, ir::kInvalidIndex, view_scope, 0);
        FinalizeViewRefScope();
    }
}

void IrLowerer::LowerPreview(std::uint32_t module_id, const PreviewDecl &preview)
{
    ir_.kind = ir::PackageKind::Preview;
    ir_.app_name = InternString(preview.name);

    EvalScope scope;
    scope.module_id = module_id;
    scope.allow_global_state = false;
    BeginViewRefScope();
    ir_.root_node = LowerUiNode(*preview.root, ir::kInvalidIndex, scope, 0);
    FinalizeViewRefScope();
}

void IrLowerer::BeginViewRefScope()
{
    view_refs_.clear();
    pending_refs_.clear();
}

void IrLowerer::RegisterRefSlot(std::uint32_t ref_key_slot, std::uint32_t module_id,
                                std::string ref_name, compiler::SourceSpan span)
{
    pending_refs_.push_back({ref_key_slot, module_id, std::move(ref_name), span});
}

void IrLowerer::FinalizeViewRefScope()
{
    for (const auto &pending : pending_refs_) {
        const auto it = view_refs_.find(pending.ref_name);
        if (it == view_refs_.end()) {
            Error(pending.module_id, pending.span,
                  "Unknown ref target '" + pending.ref_name + "' in view");
        }
        ir_.reactive_ref_keys[pending.ref_key_slot] = static_cast<std::uint64_t>(it->second);
    }
    view_refs_.clear();
    pending_refs_.clear();
}

std::uint32_t IrLowerer::RegisterActionCall(const CallExpr &call, const EvalScope &scope,
                                            compiler::SourceSpan span)
{
    const auto *member = std::get_if<MemberExpr>(&call.callee->data);
    const auto *root_builtin =
        member ? std::get_if<BuiltinRootExpr>(&member->object->data) : nullptr;
    if (!root_builtin || root_builtin->root != BuiltinRoot::Actions) {
        Error(scope.module_id, span, "Only 'actions.<name>(...)' calls are allowed");
    }
    if (!scope.allow_global_state) {
        Error(scope.module_id, span,
              "Immutable components cannot reference 'actions' directly; pass ActionRef via props");
    }

    const auto it = action_ids_.find(member->member);
    if (it == action_ids_.end()) {
        Error(scope.module_id, span, "Unknown action '" + member->member + "'");
    }

    const std::uint32_t action_id = it->second;
    const auto &action_desc = ir_.actions[action_id];
    const auto last_param_type =
        action_desc.params.count > 0
            ? ir_.action_params[action_desc.params.offset + action_desc.params.count - 1].type
            : ir::ValueType::Void;
    const bool allow_implicit_control_value =
        call.args.size() + 1 == action_desc.params.count &&
        (last_param_type == ir::ValueType::String || last_param_type == ir::ValueType::Number ||
         last_param_type == ir::ValueType::Bool);

    if (call.args.size() != action_desc.params.count && !allow_implicit_control_value) {
        Error(scope.module_id, span, "Action '" + member->member + "' argument count mismatch");
    }

    const std::uint32_t args_offset = static_cast<std::uint32_t>(ir_.action_arg_exprs.size());
    for (std::size_t i = 0; i < call.args.size(); ++i) {
        const auto expected = ir_.action_params[action_desc.params.offset + i].type;
        const BoundExpr arg = CompileExpr(*call.args[i], scope, expected);
        ir_.action_arg_exprs.push_back(MaterializeBoundExpr(arg));
    }

    const std::uint32_t call_id = static_cast<std::uint32_t>(ir_.action_calls.size());
    ir_.action_calls.push_back(
        {action_id, {args_offset, static_cast<std::uint32_t>(call.args.size())}});
    return call_id;
}

std::uint32_t IrLowerer::RegisterLocalMutation(const LocalMutationExpr &mutation,
                                               const EvalScope &scope, compiler::SourceSpan span)
{
    if (!scope.allow_global_state) {
        Error(scope.module_id, span, "Immutable components cannot mutate state directly");
    }

    const auto it = slot_ids_.find(mutation.target_slot);
    if (it == slot_ids_.end()) {
        Error(scope.module_id, span, "Unknown state slot '" + mutation.target_slot + "'");
    }

    const std::uint32_t slot_id = it->second;
    const auto &slot = ir_.slots[slot_id];
    if (!slot.is_local) {
        Error(scope.module_id, span,
              "Only 'local' state fields may be mutated with 'set'/'toggle': " +
                  mutation.target_slot);
    }

    std::uint32_t expr_index = ir::kInvalidIndex;
    if (mutation.kind == ir::LocalMutationKind::Toggle) {
        if (slot.type != ir::ValueType::Bool) {
            Error(scope.module_id, span, "'toggle' requires a bool local state slot");
        }
    } else {
        const BoundExpr val = CompileExpr(*mutation.value, scope, slot.type);
        expr_index = MaterializeBoundExpr(val);
    }

    const std::uint32_t mutation_id = static_cast<std::uint32_t>(ir_.local_mutations.size());
    ir_.local_mutations.push_back({mutation.kind, slot_id, expr_index});
    return mutation_id;
}

} // namespace prism::lumen
