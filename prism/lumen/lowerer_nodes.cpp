#include "lowerer_p.hpp"

#include "prism/compiler/error.hpp"

#include <algorithm>
#include <variant>

namespace prism::lumen {

namespace {

constexpr std::size_t kMaxComponentDepth = 32;

static bool IsPresentationProp(ir::PropId prop) noexcept
{
    return prop == ir::PropId::Opacity || prop == ir::PropId::ScaleX ||
           prop == ir::PropId::ScaleY || prop == ir::PropId::TranslateX ||
           prop == ir::PropId::TranslateY;
}

static bool HasTransitionProp(const std::vector<ir::TransitionDesc> &transitions,
                              ir::IndexRange range, ir::PropId prop) noexcept
{
    for (std::uint32_t i = 0; i < range.count; ++i) {
        if (transitions[range.offset + i].prop == prop) {
            return true;
        }
    }
    return false;
}

static std::optional<std::uint32_t> FindStaticEnumProp(const std::vector<ir::PropAssign> &pool,
                                                       ir::IndexRange range,
                                                       ir::PropId prop) noexcept
{
    std::optional<std::uint32_t> found;
    for (std::uint32_t i = 0; i < range.count; ++i) {
        const auto &assign = pool[range.offset + i];
        if (assign.prop == prop && assign.value.kind == ir::ValueKind::Enum) {
            found = assign.value.u32_a;
        }
    }
    return found;
}

static bool HasNonTextTransition(const std::vector<ir::TransitionDesc> &transitions,
                                 ir::IndexRange range) noexcept
{
    for (std::uint32_t i = 0; i < range.count; ++i) {
        if (transitions[range.offset + i].prop != ir::PropId::Text) {
            return true;
        }
    }
    return false;
}

} // namespace

const ComponentDecl *IrLowerer::ResolveComponent(std::uint32_t module_id, std::string_view name,
                                                 std::uint32_t &out_owner_module) const
{
    const auto &syms = module_symbols_[module_id];
    const std::string key(name);

    if (const auto it = syms.components.find(key); it != syms.components.end()) {
        out_owner_module = module_id;
        return it->second;
    }
    if (const auto imp = syms.imported_symbol_module.find(key);
        imp != syms.imported_symbol_module.end()) {
        const auto &dep_syms = module_symbols_[imp->second];
        if (const auto it = dep_syms.components.find(key);
            it != dep_syms.components.end() && it->second->is_public) {
            out_owner_module = imp->second;
            return it->second;
        }
    }
    return nullptr;
}

const BehaviorDecl *IrLowerer::ResolveBehavior(std::uint32_t module_id, std::string_view name,
                                               std::uint32_t &out_owner_module) const
{
    const auto &syms = module_symbols_[module_id];
    const std::string key(name);

    if (const auto it = syms.behaviors.find(key); it != syms.behaviors.end()) {
        out_owner_module = module_id;
        return it->second;
    }
    if (const auto imp = syms.imported_symbol_module.find(key);
        imp != syms.imported_symbol_module.end()) {
        const auto &dep_syms = module_symbols_[imp->second];
        if (const auto it = dep_syms.behaviors.find(key);
            it != dep_syms.behaviors.end() && it->second->is_public) {
            out_owner_module = imp->second;
            return it->second;
        }
    }
    return nullptr;
}

std::optional<std::uint32_t> IrLowerer::ResolvePresetId(std::uint32_t module_id,
                                                        std::string_view name) const
{
    const auto &syms = module_symbols_[module_id];
    const std::string key(name);

    if (const auto it = syms.presets.find(key); it != syms.presets.end()) {
        return it->second;
    }
    if (const auto imp = syms.imported_symbol_module.find(key);
        imp != syms.imported_symbol_module.end()) {
        const auto &dep_syms = module_symbols_[imp->second];
        if (const auto it = dep_syms.presets.find(key); it != dep_syms.presets.end()) {
            return it->second;
        }
    }
    return std::nullopt;
}

const ViewDecl *IrLowerer::ResolveRegionView(std::uint32_t app_module_id,
                                             const RegionDeclAst &region,
                                             std::uint32_t &out_view_module) const
{
    const auto &syms = module_symbols_[app_module_id];
    std::uint32_t target_mod = app_module_id;

    if (!region.target_module.empty()) {
        const auto alias_it = syms.aliases.find(region.target_module);
        if (alias_it == syms.aliases.end()) {
            return nullptr;
        }
        target_mod = alias_it->second;
    }

    const auto &target_syms = module_symbols_[target_mod];
    const auto view_it = target_syms.views.find(region.target_view);
    if (view_it == target_syms.views.end()) {
        return nullptr;
    }
    if (target_mod != app_module_id && !view_it->second->is_public) {
        return nullptr;
    }

    out_view_module = target_mod;
    return view_it->second;
}

std::uint32_t IrLowerer::AllocateNode(ir::ControlKind kind, std::uint32_t parent)
{
    if (ir_.nodes.size() >= options_.max_nodes) {
        throw compiler::CompilerError(0, "Compiled node count exceeds maximum budget");
    }

    const std::uint32_t id = static_cast<std::uint32_t>(ir_.nodes.size());
    ir::TemplateNode node;
    node.kind = kind;
    node.parent = parent;
    ir_.nodes.push_back(node);
    node_uses_theme_.push_back(false);

    if (parent != ir::kInvalidIndex) {
        auto &parent_node = ir_.nodes[parent];
        if (parent_node.first_child == ir::kInvalidIndex) {
            parent_node.first_child = id;
        } else {
            std::uint32_t sibling = parent_node.first_child;
            while (ir_.nodes[sibling].next_sibling != ir::kInvalidIndex) {
                sibling = ir_.nodes[sibling].next_sibling;
            }
            ir_.nodes[sibling].next_sibling = id;
        }
    }

    return id;
}

std::uint32_t IrLowerer::LowerUiNode(const UiNode &node, std::uint32_t parent,
                                     const EvalScope &scope, std::size_t call_depth)
{
    if (const auto *elem = std::get_if<ElementNode>(&node.data)) {
        return LowerElement(*elem, node.span, parent, scope, call_depth);
    }
    if (const auto *cond = std::get_if<ConditionalNode>(&node.data)) {
        return LowerConditional(*cond, node.span, parent, scope, call_depth);
    }
    return LowerForLoop(std::get<ForLoopNode>(node.data), node.span, parent, scope, call_depth);
}

std::uint32_t IrLowerer::LowerElement(const ElementNode &elem, compiler::SourceSpan span,
                                      std::uint32_t parent, const EvalScope &scope,
                                      std::size_t call_depth)
{
    std::uint32_t comp_module = scope.module_id;
    if (const ComponentDecl *comp = ResolveComponent(scope.module_id, elem.name, comp_module)) {
        return LowerComponentInvocation(*comp, comp_module, elem, span, parent, scope, call_depth);
    }

    const ControlDescriptor *ctrl = FindControl(elem.name);
    if (!ctrl) {
        Error(scope.module_id, span, "Unknown control or component '" + elem.name + "'");
    }

    const std::uint32_t node_id = AllocateNode(ctrl->kind, parent);
    std::vector<ir::PropAssign> node_statics;
    std::vector<ir::DynamicBinding> node_dynamics;
    bool has_fixed_width = false;
    bool has_fixed_height = false;

    for (const auto &arg : elem.args) {
        if (arg.special == SpecialArgKind::Preset) {
            const auto *ident = std::get_if<IdentExpr>(&arg.value->data);
            if (!ident) {
                Error(scope.module_id, arg.span, "'preset' expects a preset identifier");
            }
            const auto pid = ResolvePresetId(scope.module_id, ident->name);
            if (!pid) {
                Error(scope.module_id, arg.span, "Unknown preset '" + ident->name + "'");
            }
            ir_.nodes[node_id].preset_id = *pid;
            const auto &pdesc = ir_.presets[*pid];
            if (HasNonTextTransition(ir_.transitions, pdesc.transitions) ||
                pdesc.focus_ring.enabled || !pdesc.enter_pose.Empty() || !pdesc.exit_pose.Empty()) {
                ir_.nodes[node_id].needs_presentation_scope = true;
            }
            continue;
        }

        if (arg.special == SpecialArgKind::Key && !ui::IsChoiceOption(ctrl->kind)) {
            const BoundExpr bound = CompileExpr(*arg.value, scope);
            if (bound.type != ir::ValueType::String && bound.type != ir::ValueType::Number &&
                bound.type != ir::ValueType::Bool) {
                Error(scope.module_id, arg.span,
                      "'key' expression must evaluate to string, number, or bool");
            }
            ir_.nodes[node_id].key_expr = MaterializeBoundExpr(bound);
            for (const std::uint32_t slot_id : bound.touched_slots) {
                pending_deps_.push_back(
                    {slot_id, node_id, ir::kInvalidIndex, ir::ImpactFlags::FullLayout});
            }
            continue;
        }

        if (arg.special == SpecialArgKind::SharedKey) {
            const BoundExpr bound = CompileExpr(*arg.value, scope);
            if (bound.type != ir::ValueType::String && bound.type != ir::ValueType::Number &&
                bound.type != ir::ValueType::Bool) {
                Error(scope.module_id, arg.span,
                      "'sharedKey' expression must evaluate to string, number, or bool");
            }
            ir_.nodes[node_id].shared_key_expr = MaterializeBoundExpr(bound);
            for (const std::uint32_t slot_id : bound.touched_slots) {
                pending_deps_.push_back(
                    {slot_id, node_id, ir::kInvalidIndex, ir::ImpactFlags::FullLayout});
            }
            continue;
        }

        if (arg.special == SpecialArgKind::Ref) {
            if (!scope.loop_stack.empty()) {
                Error(scope.module_id, arg.span,
                      "'ref' cannot be declared inside a keyed 'for' loop");
            }
            const BoundExpr bound = CompileExpr(*arg.value, scope, ir::ValueType::String);
            if (!bound.is_static || bound.static_value.kind != ir::ValueKind::String) {
                Error(scope.module_id, arg.span, "'ref' must be a compile-time string literal");
            }
            const std::string ref_name(
                ir_.String({bound.static_value.u32_a, bound.static_value.u32_b}));
            if (ref_name.empty()) {
                Error(scope.module_id, arg.span, "'ref' name cannot be empty");
            }
            if (!view_refs_.emplace(ref_name, node_id).second) {
                Error(scope.module_id, arg.span, "Duplicate ref '" + ref_name + "' in view");
            }
            ir_.nodes[node_id].ref_name = {bound.static_value.u32_a, bound.static_value.u32_b};
            continue;
        }

        if (ctrl->kind == ir::ControlKind::Slot && arg.name.empty()) {
            const auto *ident = std::get_if<IdentExpr>(&arg.value->data);
            if (!ident || !region_ids_.contains(ident->name)) {
                Error(scope.module_id, arg.span, "Slot target must reference a declared region");
            }
            ir::ScalarValue val;
            val.kind = ir::ValueKind::Number;
            val.u32_a = region_ids_.at(ident->name);
            node_statics.push_back({ir::PropId::SlotTarget, val});
            continue;
        }

        const PropDescriptor *pdesc = nullptr;
        if (arg.name.empty()) {
            if (!ctrl->positional_prop) {
                Error(scope.module_id, arg.span,
                      "Control '" + elem.name + "' does not accept a positional argument");
            }
            pdesc = DescribeProp(*ctrl->positional_prop);
        } else {
            pdesc = FindProp(arg.name);
            if (!pdesc) {
                Error(scope.module_id, arg.span,
                      "Unknown property '" + arg.name + "' on '" + elem.name + "'");
            }
        }

        const BoundExpr bound = CompileExpr(*arg.value, scope, pdesc->type, pdesc->enum_domain);
        if (bound.uses_theme_token) {
            node_uses_theme_[node_id] = true;
        }
        if (pdesc->id == ir::PropId::BackdropBlur) {
            ir_.nodes[node_id].has_backdrop = true;
        }

        if (bound.is_static) {
            if (pdesc->id == ir::PropId::Width) {
                has_fixed_width = true;
            } else if (pdesc->id == ir::PropId::Height) {
                has_fixed_height = true;
            }
            node_statics.push_back({pdesc->id, bound.static_value});
        } else {
            if (IsPresentationProp(pdesc->id)) {
                ir_.nodes[node_id].needs_presentation_scope = true;
            }
            const std::uint32_t dyn_idx =
                static_cast<std::uint32_t>(ir_.dyn_bindings.size() + node_dynamics.size());
            node_dynamics.push_back({node_id, pdesc->id, bound.expr_index, pdesc->impact});
            for (const std::uint32_t slot_id : bound.touched_slots) {
                pending_deps_.push_back({slot_id, node_id, dyn_idx, pdesc->impact});
            }
        }
    }

    const std::uint32_t static_start = static_cast<std::uint32_t>(ir_.static_props.size());
    ir_.static_props.insert(ir_.static_props.end(), node_statics.begin(), node_statics.end());
    ir_.nodes[node_id].static_props = {static_start,
                                       static_cast<std::uint32_t>(node_statics.size())};

    const std::uint32_t dyn_start = static_cast<std::uint32_t>(ir_.dyn_bindings.size());
    ir_.dyn_bindings.insert(ir_.dyn_bindings.end(), node_dynamics.begin(), node_dynamics.end());
    ir_.nodes[node_id].dynamic_bindings = {dyn_start,
                                           static_cast<std::uint32_t>(node_dynamics.size())};

    if (!elem.motions.empty()) {
        const std::uint32_t tstart = static_cast<std::uint32_t>(ir_.transitions.size());
        for (const auto &motion : elem.motions) {
            if (motion.motion_name.empty()) {
                Error(scope.module_id, motion.span,
                      "motion transition requires a non-empty motion name");
            }
            const auto motion_slice = InternString(motion.motion_name);
            for (const auto &pname : motion.properties) {
                if (pname == kLayoutMotionTarget) {
                    ir_.nodes[node_id].layout_motion = motion_slice;
                    continue;
                }
                std::vector<ir::PropId> pids;
                ExpandPropShorthand(pname, pids);
                if (pids.empty()) {
                    Error(scope.module_id, motion.span, "Unknown motion property '" + pname + "'");
                }
                for (const ir::PropId pid : pids) {
                    if (pid == ir::PropId::Text && ctrl->kind != ir::ControlKind::Text) {
                        Error(scope.module_id, motion.span,
                              "motion (text) is only supported on Text controls");
                    }
                    ir_.transitions.push_back({pid, motion_slice});
                }
            }
        }
        ir_.nodes[node_id].transitions = {
            tstart, static_cast<std::uint32_t>(ir_.transitions.size()) - tstart};
        if (HasNonTextTransition(ir_.transitions, ir_.nodes[node_id].transitions)) {
            ir_.nodes[node_id].needs_presentation_scope = true;
        }
    }

    if (ctrl->kind == ir::ControlKind::Text) {
        const auto &node_ir = ir_.nodes[node_id];
        bool has_text_transition =
            HasTransitionProp(ir_.transitions, node_ir.transitions, ir::PropId::Text);
        std::optional<std::uint32_t> text_motion_enum;
        if (node_ir.preset_id < ir_.presets.size()) {
            const auto &preset = ir_.presets[node_ir.preset_id];
            has_text_transition =
                has_text_transition ||
                HasTransitionProp(ir_.transitions, preset.transitions, ir::PropId::Text);
            text_motion_enum =
                FindStaticEnumProp(ir_.preset_props, preset.base_props, ir::PropId::TextMotion);
        }
        if (const auto node_tm = FindStaticEnumProp(ir_.static_props, node_ir.static_props,
                                                    ir::PropId::TextMotion)) {
            text_motion_enum = node_tm;
        }
        bool has_dynamic_text_motion = false;
        for (std::uint32_t i = 0; i < node_ir.dynamic_bindings.count; ++i) {
            if (ir_.dyn_bindings[node_ir.dynamic_bindings.offset + i].prop ==
                ir::PropId::TextMotion) {
                has_dynamic_text_motion = true;
                break;
            }
        }
        const bool has_text_motion =
            has_dynamic_text_motion || (text_motion_enum && *text_motion_enum != 0U);
        if (has_text_transition && !has_text_motion) {
            Error(scope.module_id, span,
                  "motion (text) requires a non-none 'textMotion' mode (.numericRoll or "
                  ".crossSlide)");
        }
        if (has_text_motion && !has_text_transition) {
            Error(scope.module_id, span,
                  "'textMotion' requires a paired 'motion (text): \"...\"' transition");
        }
    } else if (ir_.nodes[node_id].preset_id < ir_.presets.size()) {
        const auto &preset = ir_.presets[ir_.nodes[node_id].preset_id];
        if (HasTransitionProp(ir_.transitions, preset.transitions, ir::PropId::Text)) {
            Error(scope.module_id, span, "motion (text) is only supported on Text controls");
        }
    }

    if (elem.enter_pose || elem.exit_pose) {
        if (ctrl->kind != ir::ControlKind::Visual) {
            Error(scope.module_id, elem.enter_pose ? elem.enter_pose->span : elem.exit_pose->span,
                  "enter/exit lifecycle poses are only supported on Visual");
        }
        if (elem.enter_pose) {
            ir_.nodes[node_id].enter_pose =
                CompileLifecyclePose(scope.module_id, *elem.enter_pose, scope, ir_.static_props);
        }
        if (elem.exit_pose) {
            ir_.nodes[node_id].exit_pose =
                CompileLifecyclePose(scope.module_id, *elem.exit_pose, scope, ir_.static_props);
        }
        ir_.nodes[node_id].needs_presentation_scope = true;
    }

    if (!elem.attaches.empty() || !elem.watches.empty()) {
        LowerAttachedBehaviors(node_id, elem, *ctrl, scope);
    }

    ir_.nodes[node_id].fixed_size = has_fixed_width && has_fixed_height;

    for (const auto &child : elem.children) {
        LowerUiNode(*child, node_id, scope, call_depth);
    }

    return node_id;
}

std::uint32_t IrLowerer::LowerComponentInvocation(const ComponentDecl &comp,
                                                  std::uint32_t comp_module,
                                                  const ElementNode &call_site,
                                                  compiler::SourceSpan span, std::uint32_t parent,
                                                  const EvalScope &caller_scope,
                                                  std::size_t call_depth)
{
    if (call_depth >= kMaxComponentDepth) {
        Error(caller_scope.module_id, span, "Component expansion depth exceeded");
    }

    EvalScope child_scope;
    child_scope.module_id = comp_module;
    child_scope.allow_global_state = false;
    child_scope.loop_stack.resize(caller_scope.loop_stack.size());

    for (const auto &param : comp.params) {
        std::uint32_t param_struct = ir::kInvalidIndex;
        const ir::ValueType param_type = ResolveTypeRef(comp_module, param.type, param_struct);
        const EnumDomain domain =
            param_type == ir::ValueType::Icon ? EnumDomain::Icon : EnumDomain::None;

        const Expr *supplied = nullptr;
        for (const auto &arg : call_site.args) {
            if (arg.name == param.name) {
                supplied = arg.value.get();
                break;
            }
        }

        if (supplied) {
            if (param_type == ir::ValueType::Struct) {
                const auto *ident = std::get_if<IdentExpr>(&supplied->data);
                std::uint32_t matched_frame = ir::kInvalidIndex;
                std::vector<std::uint32_t> matched_deps;
                if (ident) {
                    for (std::size_t idx = caller_scope.loop_stack.size(); idx > 0U; --idx) {
                        const auto &frame = caller_scope.loop_stack[idx - 1U];
                        if (!frame.item_var.empty() && frame.item_var == ident->name &&
                            frame.struct_layout == param_struct) {
                            matched_frame = static_cast<std::uint32_t>(idx - 1U);
                            matched_deps = frame.dep_slots;
                            break;
                        }
                    }
                    if (matched_frame == ir::kInvalidIndex) {
                        if (const auto pit = caller_scope.params.find(ident->name);
                            pit != caller_scope.params.end() &&
                            pit->second.type == ir::ValueType::Struct &&
                            pit->second.static_value.u32_a == param_struct) {
                            matched_frame = pit->second.static_value.u32_b;
                            matched_deps = pit->second.touched_slots;
                        }
                    }
                }
                if (matched_frame == ir::kInvalidIndex) {
                    Error(caller_scope.module_id, supplied->span,
                          "Struct parameter '" + param.name + "' requires a matching struct item");
                }
                BoundExpr struct_ref;
                struct_ref.is_static = false;
                struct_ref.type = ir::ValueType::Struct;
                struct_ref.static_value.u32_a = param_struct;
                struct_ref.static_value.u32_b = matched_frame;
                struct_ref.touched_slots = std::move(matched_deps);
                child_scope.params.emplace(param.name, std::move(struct_ref));
            } else {
                child_scope.params.emplace(
                    param.name, CompileExpr(*supplied, caller_scope, param_type, domain));
            }
        } else if (param.default_value) {
            EvalScope def_scope;
            def_scope.module_id = comp_module;
            def_scope.allow_global_state = false;
            child_scope.params.emplace(
                param.name, CompileExpr(*param.default_value, def_scope, param_type, domain));
        } else {
            Error(caller_scope.module_id, span,
                  "Missing required component parameter '" + param.name + "' for '" + comp.name +
                      "'");
        }
    }

    return LowerUiNode(*comp.root, parent, child_scope, call_depth + 1);
}

std::uint32_t IrLowerer::LowerConditional(const ConditionalNode &cond, compiler::SourceSpan span,
                                          std::uint32_t parent, const EvalScope &scope,
                                          std::size_t call_depth)
{
    const BoundExpr test = CompileExpr(*cond.condition, scope, ir::ValueType::Bool);
    if (test.is_static && test.static_value.kind == ir::ValueKind::Bool) {
        const auto &branch =
            test.static_value.u32_a != 0U ? cond.then_children : cond.else_children;
        std::uint32_t first = ir::kInvalidIndex;
        for (const auto &child : branch) {
            const std::uint32_t cid = LowerUiNode(*child, parent, scope, call_depth);
            if (first == ir::kInvalidIndex) {
                first = cid;
            }
        }
        return first;
    }

    const std::uint32_t node_id = AllocateNode(ir::ControlKind::Conditional, parent);

    const std::uint32_t cond_idx = static_cast<std::uint32_t>(ir_.conditionals.size());
    ir_.conditionals.push_back({node_id, test.expr_index, {}, {}});
    ir_.nodes[node_id].control_flow_index = cond_idx;

    const std::uint32_t then_start = static_cast<std::uint32_t>(ir_.nodes.size());
    for (const auto &child : cond.then_children) {
        LowerUiNode(*child, node_id, scope, call_depth);
    }
    const std::uint32_t then_count = static_cast<std::uint32_t>(ir_.nodes.size()) - then_start;

    const std::uint32_t else_start = static_cast<std::uint32_t>(ir_.nodes.size());
    for (const auto &child : cond.else_children) {
        LowerUiNode(*child, node_id, scope, call_depth);
    }
    const std::uint32_t else_count = static_cast<std::uint32_t>(ir_.nodes.size()) - else_start;

    ir_.conditionals[cond_idx].then_children = {then_start, then_count};
    ir_.conditionals[cond_idx].else_children = {else_start, else_count};

    for (const std::uint32_t slot_id : test.touched_slots) {
        pending_deps_.push_back({slot_id, node_id, cond_idx,
                                 ir::ImpactFlags::FullLayout | ir::ImpactFlags::InputGeometry});
    }
    (void)span;
    return node_id;
}

std::uint32_t IrLowerer::LowerForLoop(const ForLoopNode &loop, compiler::SourceSpan span,
                                      std::uint32_t parent, const EvalScope &scope,
                                      std::size_t call_depth)
{
    const ResolvedForSource source = ResolveForLoopSource(*loop.list_expr, scope, span);

    const std::uint32_t node_id = AllocateNode(ir::ControlKind::KeyedList, parent);
    const std::uint32_t list_idx = static_cast<std::uint32_t>(ir_.keyed_lists.size());
    ir_.keyed_lists.push_back({node_id, source.source_slot, source.item_struct_layout,
                               ir::kInvalidIndex, ir::kInvalidIndex, ir::kInvalidIndex, 1024U,
                               source.kind, source.source_index, source.nested_parent_depth});
    ir_.nodes[node_id].control_flow_index = list_idx;

    if ((!loop.index_name.empty() && loop.index_name == loop.item_name) ||
        (!loop.count_name.empty() &&
         (loop.count_name == loop.item_name || loop.count_name == loop.index_name))) {
        Error(scope.module_id, span, "Duplicate loop variable name in 'for' header");
    }

    EvalScope body_scope = scope;
    body_scope.loop_stack.push_back({loop.item_name, loop.index_name, loop.count_name,
                                     source.item_struct_layout, source.dep_slots});

    std::vector<std::uint32_t> loop_deps = source.dep_slots;

    std::uint32_t filter_expr = ir::kInvalidIndex;
    if (loop.filter_expr) {
        const BoundExpr pred = CompileExpr(*loop.filter_expr, body_scope, ir::ValueType::Bool);
        filter_expr = MaterializeBoundExpr(pred);
        for (const std::uint32_t slot_id : pred.touched_slots) {
            if (std::find(loop_deps.begin(), loop_deps.end(), slot_id) == loop_deps.end()) {
                loop_deps.push_back(slot_id);
            }
        }
    }

    const BoundExpr key = CompileExpr(*loop.key_expr, body_scope, std::nullopt);
    if (key.type != ir::ValueType::Number && key.type != ir::ValueType::String) {
        Error(scope.module_id, loop.key_expr->span,
              "Keyed 'for' loop key must be number or string");
    }
    for (const std::uint32_t slot_id : key.touched_slots) {
        if (std::find(loop_deps.begin(), loop_deps.end(), slot_id) == loop_deps.end()) {
            loop_deps.push_back(slot_id);
        }
    }
    const std::uint32_t key_expr_index = MaterializeBoundExpr(key);

    std::uint32_t template_root = ir::kInvalidIndex;
    for (const auto &child : loop.body) {
        const std::uint32_t cid = LowerUiNode(*child, node_id, body_scope, call_depth);
        if (template_root == ir::kInvalidIndex) {
            template_root = cid;
        }
    }

    auto &desc = ir_.keyed_lists[list_idx];
    desc.filter_expr = filter_expr;
    desc.key_expr = key_expr_index;
    desc.template_root = template_root;

    for (const std::uint32_t slot_id : loop_deps) {
        pending_deps_.push_back({slot_id, node_id, list_idx,
                                 ir::ImpactFlags::FullLayout | ir::ImpactFlags::InputGeometry});
    }

    return node_id;
}

} // namespace prism::lumen
