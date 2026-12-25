#include "prism/sdk/module_session.hpp"

#include "prism/lumen/runtime.hpp"

#include <cstddef>
#include <vector>

namespace prism::sdk {

namespace {

static lumen::RuntimeValue FromCValue(const PrismValueV1 &value)
{
    if (value.kind == PRISM_VALUE_STRING_V1) {
        return value.as.string.data ? std::string(value.as.string.data, value.as.string.size)
                                    : std::string{};
    }

    if (value.kind == PRISM_VALUE_NUMBER_V1) {
        return value.as.number;
    }

    if (value.kind == PRISM_VALUE_BOOL_V1) {
        return value.as.boolean != 0U;
    }

    if (value.kind == PRISM_VALUE_COLOR_V1) {
        return value.as.rgba;
    }

    return {};
}

class RuntimeValueToCConverter {
public:
    PrismValueV1 operator()(std::monostate) const noexcept
    {
        return {};
    }

    PrismValueV1 operator()(const std::string &s) const noexcept
    {
        PrismValueV1 out{};
        out.kind = PRISM_VALUE_STRING_V1;
        out.as.string = {s.data(), s.size()};
        return out;
    }

    PrismValueV1 operator()(double n) const noexcept
    {
        PrismValueV1 out{};
        out.kind = PRISM_VALUE_NUMBER_V1;
        out.as.number = n;
        return out;
    }

    PrismValueV1 operator()(bool b) const noexcept
    {
        PrismValueV1 out{};
        out.kind = PRISM_VALUE_BOOL_V1;
        out.as.boolean = b ? 1U : 0U;
        return out;
    }

    PrismValueV1 operator()(std::uint32_t rgba) const noexcept
    {
        PrismValueV1 out{};
        out.kind = PRISM_VALUE_COLOR_V1;
        out.as.rgba = rgba;
        return out;
    }

    PrismValueV1 operator()(lumen::GradientId) const noexcept
    {
        return {};
    }
};

static PrismValueV1 ToCValue(const lumen::RuntimeValue &value) noexcept
{
    return std::visit(RuntimeValueToCConverter{}, value);
}

} // namespace

void ModuleSession::AttachLumenSession(lumen::LumenSession *session,
                                       std::function<void(const lumen::BatchDelta &)> on_batch)
{
    lumen_session_ = session;
    lumen_batch_sink_ = std::move(on_batch);
}

void ModuleSession::DeliverTypedAction(const lumen::TypedActionEvent &event)
{
    if (!OnOwnerThread() || closed_ || !instance_) {
        return;
    }

    if (event.module_action_index == ir::kInvalidIndex) {
        return;
    }

    const auto &api = module_.Api();
    if (api.struct_size <
            offsetof(PrismAppModuleV1, on_typed_action) + sizeof(api.on_typed_action) ||
        !api.on_typed_action) {
        return;
    }

    std::vector<PrismValueV1> c_args;
    c_args.reserve(event.args.size());
    for (const auto &arg : event.args) {
        c_args.push_back(ToCValue(arg));
    }

    api.on_typed_action(instance_, event.module_action_index, c_args.data(), c_args.size());
}

int32_t ModuleSession::BindContract(void *context, const PrismContractSchemaV1 *schema) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !schema ||
        schema->struct_size < sizeof(PrismContractSchemaV1)) {
        return -1;
    }

    if (!self->lumen_session_) {
        return 0;
    }

    try {
        std::vector<lumen::ContractSlotSpec> slots;
        slots.reserve(schema->slot_count);
        for (std::size_t i = 0; i < schema->slot_count; ++i) {
            const auto &s = schema->slots[i];
            slots.push_back({s.name.data ? std::string(s.name.data, s.name.size) : std::string{},
                             static_cast<ir::ValueType>(s.value_type),
                             s.struct_name.data
                                 ? std::string(s.struct_name.data, s.struct_name.size)
                                 : std::string{}});
        }

        std::vector<lumen::ContractActionSpec> actions;
        actions.reserve(schema->action_count);
        for (std::size_t i = 0; i < schema->action_count; ++i) {
            const auto &a = schema->actions[i];
            actions.push_back({a.name.data ? std::string(a.name.data, a.name.size) : std::string{},
                               a.param_count});
        }

        self->lumen_session_->RegisterModuleSchema(std::move(slots), std::move(actions));
        return 0;
    } catch (...) {
        return -1;
    }
}

int32_t ModuleSession::BeginStateBatch(void *context) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->lumen_session_) {
        return -1;
    }
    self->lumen_session_->BeginStateBatch();
    return 0;
}

int32_t ModuleSession::CommitStateBatch(void *context) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->lumen_session_) {
        return -1;
    }
    try {
        const auto delta = self->lumen_session_->CommitStateBatch();
        if (self->lumen_batch_sink_) {
            self->lumen_batch_sink_(delta);
        }
        return 0;
    } catch (...) {
        return -1;
    }
}

int32_t ModuleSession::SetSlotScalar(void *context, uint32_t local_slot,
                                     PrismValueV1 value) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->lumen_session_) {
        return -1;
    }
    try {
        self->lumen_session_->SetModuleScalar(local_slot, FromCValue(value));
        return 0;
    } catch (...) {
        return -1;
    }
}

int32_t ModuleSession::SetSlotList(void *context, uint32_t local_slot,
                                   const PrismListSliceV1 *slice) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->lumen_session_ || !slice ||
        slice->struct_size < sizeof(PrismListSliceV1)) {
        return -1;
    }
    try {
        lumen::ListValue list;
        list.rows.reserve(slice->row_count);
        for (std::size_t r = 0; r < slice->row_count; ++r) {
            const auto &src = slice->rows[r];
            lumen::StructRow row;
            row.key = src.key;
            row.fields.reserve(src.field_count);
            for (std::size_t f = 0; f < src.field_count; ++f) {
                row.fields.push_back(FromCValue(src.fields[f]));
            }
            list.rows.push_back(std::move(row));
        }
        self->lumen_session_->SetModuleList(local_slot, std::move(list));
        return 0;
    } catch (...) {
        return -1;
    }
}

} // namespace prism::sdk
