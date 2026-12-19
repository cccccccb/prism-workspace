#pragma once

#include "prism/ir/compiled_package_ir.hpp"
#include "prism/lumen/runtime.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#define PRISM_HOST_INSPECT_ENV_XDG_RUNTIME_DIR "XDG_RUNTIME_DIR"
#define PRISM_HOST_INSPECT_SUBDIR "prism/inspect"
#define PRISM_HOST_INSPECT_SOCK_PREFIX "instance-"
#define PRISM_HOST_INSPECT_SOCK_SUFFIX ".sock"

#define PRISM_HOST_INSPECT_OP_INSPECT "inspect"
#define PRISM_HOST_INSPECT_OP_INVOKE_ACTION "invoke_action"
#define PRISM_HOST_INSPECT_OP_HOT_RELOAD "hot_reload"

#define PRISM_HOST_ARG_KIND_STRING "string"
#define PRISM_HOST_ARG_KIND_NUMBER "number"
#define PRISM_HOST_ARG_KIND_BOOL "bool"

#define PRISM_HOST_INSPECT_TRUNCATED_SUFFIX "... [truncated]"

namespace prism::lumen {

enum class HostInspectOp : std::uint8_t {
    Inspect,
    InvokeAction,
    HotReload,
};

enum class HostArgKind : std::uint8_t {
    String,
    Number,
    Bool,
};

struct HostActionParamMetaDto {
    std::string name;
    std::string type;
};

struct HostActionMetaDto {
    std::string name;
    std::vector<HostActionParamMetaDto> params;
};

struct HostSlotSnapshotDto {
    std::string name;
    std::string type;
    bool is_local{false};
    nlohmann::json value;
    std::size_t list_count{0};
};

struct HostSemanticNodeDto {
    std::uint32_t node_id{0};
    std::string role;
    std::string label;
    std::string action_name;
    bool selected{false};
};

struct HostActionArgDto {
    std::string kind;
    std::string string_value;
    double number_value{0.0};
    bool bool_value{false};
};

struct HostInspectRequestDto {
    std::string op;
    std::string action_name;
    std::vector<HostActionArgDto> args;
    std::string source;
    std::string uri;
    std::string file_path;
};

struct HostInspectReplyDto {
    bool ok{false};
    std::string error;
    std::string app_id;
    std::string app_name;
    std::uint64_t instance_id{0};
    std::uint32_t pid{0};
    std::uint64_t state_revision{0};
    std::uint64_t ir_generation{0};
    std::vector<HostActionMetaDto> actions;
    std::vector<HostSlotSnapshotDto> slots;
    std::vector<HostSemanticNodeDto> semantic_nodes;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HostActionParamMetaDto, name, type)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HostActionMetaDto, name, params)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HostSlotSnapshotDto, name, type, is_local, value,
                                                list_count)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HostSemanticNodeDto, node_id, role, label,
                                                action_name, selected)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HostActionArgDto, kind, string_value, number_value,
                                                bool_value)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HostInspectRequestDto, op, action_name, args,
                                                source, uri, file_path)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HostInspectReplyDto, ok, error, app_id, app_name,
                                                instance_id, pid, state_revision, ir_generation,
                                                actions, slots, semantic_nodes)

std::optional<HostInspectOp> ParseHostInspectOp(std::string_view op) noexcept;
std::string_view HostInspectOpName(HostInspectOp op) noexcept;

std::optional<HostArgKind> ParseHostArgKind(std::string_view kind) noexcept;
std::string_view HostArgKindName(HostArgKind kind) noexcept;

std::string_view IrValueTypeName(ir::ValueType type) noexcept;
std::string_view IrA11yRoleName(ir::A11yRole role) noexcept;

std::filesystem::path ResolveHostInspectDir(const std::filesystem::path &override_dir = {});
std::filesystem::path HostInspectSocketPath(std::uint64_t instance_id,
                                            const std::filesystem::path &override_dir = {});

std::vector<HostActionMetaDto> ExtractIrActions(const ir::CompiledPackageIR &ir);
std::vector<HostSlotSnapshotDto> ExtractIrSlotSpecs(const ir::CompiledPackageIR &ir);

HostInspectReplyDto BuildHostInspectSnapshot(const LumenSession &session, std::string_view app_id,
                                             std::uint64_t instance_id, std::uint32_t pid);

bool ConvertHostActionArgs(const std::vector<HostActionArgDto> &wire_args,
                           std::vector<RuntimeValue> &out, std::string *diagnostic = nullptr);

} // namespace prism::lumen
