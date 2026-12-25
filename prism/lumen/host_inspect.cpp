#include "prism/lumen/host_inspect.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <unistd.h>
#include <utility>
#include <variant>

namespace prism::lumen {

namespace {

constexpr std::size_t kMaxPreviewRows = 64U;
constexpr std::size_t kMaxSnapshotStringBytes = 4096U;

struct OpEntry {
    HostInspectOp op;
    std::string_view name;
};

constexpr std::array<OpEntry, 3> kOpTable = {{
    {HostInspectOp::Inspect, PRISM_HOST_INSPECT_OP_INSPECT},
    {HostInspectOp::InvokeAction, PRISM_HOST_INSPECT_OP_INVOKE_ACTION},
    {HostInspectOp::HotReload, PRISM_HOST_INSPECT_OP_HOT_RELOAD},
}};

struct ArgKindEntry {
    HostArgKind kind;
    std::string_view name;
};

constexpr std::array<ArgKindEntry, 3> kArgKindTable = {{
    {HostArgKind::String, PRISM_HOST_ARG_KIND_STRING},
    {HostArgKind::Number, PRISM_HOST_ARG_KIND_NUMBER},
    {HostArgKind::Bool, PRISM_HOST_ARG_KIND_BOOL},
}};

struct ValueTypeEntry {
    ir::ValueType type;
    std::string_view name;
};

constexpr std::array<ValueTypeEntry, 10> kValueTypeTable = {{
    {ir::ValueType::Void, "void"},
    {ir::ValueType::String, "string"},
    {ir::ValueType::Number, "number"},
    {ir::ValueType::Bool, "bool"},
    {ir::ValueType::Color, "color"},
    {ir::ValueType::Icon, "icon"},
    {ir::ValueType::Asset, "asset"},
    {ir::ValueType::Enum, "enum"},
    {ir::ValueType::ActionRef, "action_ref"},
    {ir::ValueType::List, "list"},
}};

struct RoleNameEntry {
    ir::A11yRole role;
    std::string_view name;
};

constexpr std::array<RoleNameEntry, 15> kRoleNameTable = {{
    {ir::A11yRole::None, "none"},
    {ir::A11yRole::Window, "window"},
    {ir::A11yRole::Toolbar, "toolbar"},
    {ir::A11yRole::Button, "button"},
    {ir::A11yRole::Tab, "tab"},
    {ir::A11yRole::Textbox, "textbox"},
    {ir::A11yRole::List, "list"},
    {ir::A11yRole::ListItem, "listitem"},
    {ir::A11yRole::Toggle, "toggle"},
    {ir::A11yRole::Slider, "slider"},
    {ir::A11yRole::Status, "status"},
    {ir::A11yRole::Dialog, "dialog"},
    {ir::A11yRole::Menu, "menu"},
    {ir::A11yRole::MenuItem, "menuitem"},
    {ir::A11yRole::Heading, "heading"},
}};

static std::string TruncateUtf8Preview(std::string_view text)
{
    if (text.size() <= kMaxSnapshotStringBytes) {
        return std::string(text);
    }

    std::size_t cut = kMaxSnapshotStringBytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0U) == 0x80U) {
        --cut;
    }

    std::string out(text.substr(0, cut));
    out.append(PRISM_HOST_INSPECT_TRUNCATED_SUFFIX);
    return out;
}

class RuntimeValueToJson {
public:
    nlohmann::json operator()(std::monostate) const
    {
        return nullptr;
    }

    nlohmann::json operator()(double v) const
    {
        return v;
    }

    nlohmann::json operator()(bool v) const
    {
        return v;
    }

    nlohmann::json operator()(const std::string &v) const
    {
        return TruncateUtf8Preview(v);
    }

    nlohmann::json operator()(std::uint32_t v) const
    {
        return v;
    }

    nlohmann::json operator()(GradientId v) const
    {
        return v.index;
    }

    nlohmann::json operator()(const NestedListValue &v) const
    {
        return v.value ? v.value->rows.size() : 0U;
    }
};

static nlohmann::json SerializeRuntimeValue(const RuntimeValue &value)
{
    return std::visit(RuntimeValueToJson{}, value);
}

static nlohmann::json SerializeListRows(const ir::CompiledPackageIR &ir,
                                        std::uint32_t struct_layout, const ListValue &list,
                                        int depth = 0)
{
    nlohmann::json rows = nlohmann::json::array();
    const std::size_t limit = std::min(list.rows.size(), kMaxPreviewRows);

    const bool has_layout = struct_layout < ir.struct_layouts.size();
    const auto fields_range =
        has_layout ? ir.struct_layouts[struct_layout].fields : ir::IndexRange{};

    for (std::size_t i = 0; i < limit; ++i) {
        const auto &row = list.rows[i];
        nlohmann::json item = nlohmann::json::object();

        for (std::uint32_t f = 0; f < fields_range.count && f < row.fields.size(); ++f) {
            const std::uint32_t field_idx = fields_range.offset + f;
            if (field_idx >= ir.struct_fields.size()) {
                break;
            }

            const auto &fdesc = ir.struct_fields[field_idx];
            const std::string fname(ir.String(fdesc.name));
            if (fdesc.type == ir::ValueType::List && depth < 4) {
                if (const auto *nested = std::get_if<NestedListValue>(&row.fields[f]);
                    nested && nested->value) {
                    item[fname] =
                        SerializeListRows(ir, fdesc.nested_struct, *nested->value, depth + 1);
                    continue;
                }
            }
            item[fname] = SerializeRuntimeValue(row.fields[f]);
        }

        rows.push_back(std::move(item));
    }

    return rows;
}

} // namespace

std::optional<HostInspectOp> ParseHostInspectOp(std::string_view op) noexcept
{
    for (const auto &entry : kOpTable) {
        if (entry.name == op) {
            return entry.op;
        }
    }

    return std::nullopt;
}

std::string_view HostInspectOpName(HostInspectOp op) noexcept
{
    for (const auto &entry : kOpTable) {
        if (entry.op == op) {
            return entry.name;
        }
    }

    return PRISM_HOST_INSPECT_OP_INSPECT;
}

std::optional<HostArgKind> ParseHostArgKind(std::string_view kind) noexcept
{
    for (const auto &entry : kArgKindTable) {
        if (entry.name == kind) {
            return entry.kind;
        }
    }

    return std::nullopt;
}

std::string_view HostArgKindName(HostArgKind kind) noexcept
{
    for (const auto &entry : kArgKindTable) {
        if (entry.kind == kind) {
            return entry.name;
        }
    }

    return PRISM_HOST_ARG_KIND_STRING;
}

std::string_view IrValueTypeName(ir::ValueType type) noexcept
{
    for (const auto &entry : kValueTypeTable) {
        if (entry.type == type) {
            return entry.name;
        }
    }

    return "void";
}

std::string_view IrA11yRoleName(ir::A11yRole role) noexcept
{
    for (const auto &entry : kRoleNameTable) {
        if (entry.role == role) {
            return entry.name;
        }
    }

    return "none";
}

std::filesystem::path ResolveHostInspectDir(const std::filesystem::path &override_dir)
{
    if (!override_dir.empty()) {
        return override_dir;
    }

    if (const char *runtime_dir = std::getenv(PRISM_HOST_INSPECT_ENV_XDG_RUNTIME_DIR);
        runtime_dir && runtime_dir[0] != '\0') {
        return std::filesystem::path(runtime_dir) / PRISM_HOST_INSPECT_SUBDIR;
    }

    return std::filesystem::path("/tmp") / ("prism-inspect-" + std::to_string(::getuid()));
}

std::filesystem::path HostInspectSocketPath(std::uint64_t instance_id,
                                            const std::filesystem::path &override_dir)
{
    const std::string filename = std::string(PRISM_HOST_INSPECT_SOCK_PREFIX) +
                                 std::to_string(instance_id) + PRISM_HOST_INSPECT_SOCK_SUFFIX;
    return ResolveHostInspectDir(override_dir) / filename;
}

std::vector<HostActionMetaDto> ExtractIrActions(const ir::CompiledPackageIR &ir)
{
    std::vector<HostActionMetaDto> out;
    out.reserve(ir.actions.size());

    for (const auto &act : ir.actions) {
        HostActionMetaDto meta;
        meta.name = std::string(ir.String(act.name));
        meta.params.reserve(act.params.count);

        for (std::uint32_t i = 0; i < act.params.count; ++i) {
            const std::uint32_t idx = act.params.offset + i;
            if (idx >= ir.action_params.size()) {
                break;
            }

            const auto &p = ir.action_params[idx];
            meta.params.push_back(
                {std::string(ir.String(p.name)), std::string(IrValueTypeName(p.type))});
        }

        out.push_back(std::move(meta));
    }

    return out;
}

std::vector<HostSlotSnapshotDto> ExtractIrSlotSpecs(const ir::CompiledPackageIR &ir)
{
    std::vector<HostSlotSnapshotDto> out;
    out.reserve(ir.slots.size());

    for (const auto &slot : ir.slots) {
        HostSlotSnapshotDto item;
        item.name = std::string(ir.String(slot.name));
        item.type = std::string(IrValueTypeName(slot.type));
        item.is_local = slot.is_local;
        out.push_back(std::move(item));
    }

    return out;
}

HostInspectReplyDto BuildHostInspectSnapshot(const LumenSession &session, std::string_view app_id,
                                             std::uint64_t instance_id, std::uint32_t pid)
{
    HostInspectReplyDto reply;
    reply.app_id = std::string(app_id);
    reply.instance_id = instance_id;
    reply.pid = pid;

    const auto &ir = session.ActiveIR();
    if (!ir) {
        reply.error = "No active Lumen IR installed in host";
        return reply;
    }

    const SemanticSnapshot snap = session.CaptureSemanticSnapshot();
    reply.ok = true;
    reply.app_name = snap.app_name;
    reply.state_revision = snap.state_revision;
    reply.ir_generation = session.IrGeneration();
    reply.actions = ExtractIrActions(*ir);

    reply.slots.reserve(ir->slots.size());
    for (std::uint32_t i = 0; i < ir->slots.size(); ++i) {
        const auto &slot = ir->slots[i];
        HostSlotSnapshotDto entry;
        entry.name = std::string(ir->String(slot.name));
        entry.type = std::string(IrValueTypeName(slot.type));
        entry.is_local = slot.is_local;

        if (slot.type == ir::ValueType::List) {
            const auto &list = session.State().List(i);
            entry.list_count = list.rows.size();
            entry.value = SerializeListRows(*ir, slot.struct_layout, list);
        } else {
            entry.value = SerializeRuntimeValue(session.State().Scalar(i));
        }

        reply.slots.push_back(std::move(entry));
    }

    reply.semantic_nodes.reserve(snap.nodes.size());
    for (const auto &node : snap.nodes) {
        reply.semantic_nodes.push_back({node.template_node, std::string(IrA11yRoleName(node.role)),
                                        TruncateUtf8Preview(node.label), node.action_name,
                                        node.selected});
    }

    return reply;
}

bool ConvertHostActionArgs(const std::vector<HostActionArgDto> &wire_args,
                           std::vector<RuntimeValue> &out, std::string *diagnostic)
{
    out.clear();
    out.reserve(wire_args.size());

    for (std::size_t i = 0; i < wire_args.size(); ++i) {
        const auto kind = ParseHostArgKind(wire_args[i].kind);
        if (!kind) {
            if (diagnostic) {
                *diagnostic = "Unsupported action arg kind '" + wire_args[i].kind + "'";
            }
            return false;
        }

        switch (*kind) {
        case HostArgKind::String:
            out.emplace_back(wire_args[i].string_value);
            break;
        case HostArgKind::Number:
            out.emplace_back(wire_args[i].number_value);
            break;
        case HostArgKind::Bool:
            out.emplace_back(wire_args[i].bool_value);
            break;
        }
    }

    return true;
}

} // namespace prism::lumen
