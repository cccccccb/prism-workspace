#pragma once

#include "prism/app/module_support.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace prism::app {

template <typename T>
concept HasRecover = requires(T &obj) { obj.Recover(); };

template <typename T>
concept HasOnAction = requires(T &obj, std::string_view a) { obj.Action(a); };

template <typename T>
concept HasOnTypedAction = requires(T &obj, std::uint32_t id, std::span<const PrismValueV1> args) {
    obj.OnTypedAction(id, args);
};

template <typename T>
concept HasOnTextEdit =
    requires(T &obj, std::string_view a, std::string_view t) { obj.Edit(a, t); };

template <typename T>
concept HasOnTick = requires(T &obj, std::uint64_t ns) { obj.Tick(ns); };

template <typename T>
concept HasOnLaunchEvent = requires(T &obj, const PrismLaunchEventV1 &e) { obj.LaunchEvent(e); };

template <typename T>
concept HasOnInstanceEvent =
    requires(T &obj, const PrismInstanceEventV1 &e) { obj.InstanceEvent(e); };

template <typename T>
concept HasOnGesture = requires(T &obj, const PrismGestureEventV1 &e) { obj.Gesture(e); };

template <typename T>
concept HasOnLayoutState = requires(T &obj, const PrismLayoutStateV1 &s) { obj.LayoutState(s); };

template <typename T>
concept HasOnLayoutControlResult =
    requires(T &obj, const PrismLayoutControlResultV1 &r) { obj.ControlResult(r); };

template <typename T>
concept HasOnWorkCompleted = requires(T &obj, const PrismWorkCompletionV1 &c) { obj.Complete(c); };

template <typename T>
concept HasOnTaskCompleted = requires(T &obj, const PrismTaskResultV1 &r) { obj.TaskComplete(r); };

template <typename T>
concept HasOnCloseRequest = requires(T &obj, const PrismCloseRequestV1 &r) {
    { obj.RequestClose(r) } -> std::convertible_to<std::int32_t>;
};

template <typename T>
concept HasOnLegacyClose = requires(T &obj) {
    { obj.RequestLegacyClose() } -> std::convertible_to<bool>;
};

template <typename T>
concept HasOnFeedbackAction =
    requires(T &obj, const PrismFeedbackActionEventV1 &e) { obj.FeedbackAction(e); };

template <typename T>
concept HasOnFeedbackResult =
    requires(T &obj, const PrismFeedbackResultV1 &r) { obj.FeedbackResult(r); };

template <typename T>
concept HasOnThemeEvent = requires(T &obj, const PrismThemeEventV1 &e) { obj.ThemeEvent(e); };

template <typename T>
concept HasOnControlValue =
    requires(T &obj, const PrismControlValueEventV1 &e) { obj.ControlValue(e); };

template <typename T>
concept HasOnServiceReply =
    requires(T &obj, const PrismServiceReplyV1 &r) { obj.OnServiceReply(r); };

template <typename T>
concept HasOnServiceEvent =
    requires(T &obj, const PrismServiceEventV1 &e) { obj.OnServiceEvent(e); };

template <typename ModuleT, typename ContractT> class ModuleAdapter {
public:
    static void RecoverIfSupported(ModuleT *instance) noexcept
    {
        if constexpr (HasRecover<ModuleT>) {
            try {
                instance->Recover();
            } catch (...) {
            }
        }
    }

    static bool BindContractIfSupported(const PrismHostApiV1 *host) noexcept
    {
        if (host->struct_size <
                offsetof(PrismHostApiV1, bind_contract) + sizeof(host->bind_contract) ||
            !host->bind_contract) {
            return true;
        }

        const auto slots = ContractT::Slots();
        const auto actions = ContractT::Actions();

        std::vector<PrismSlotSchemaV1> c_slots;
        c_slots.reserve(slots.size());
        for (const auto &s : slots) {
            c_slots.push_back({{s.name.data(), s.name.size()},
                               static_cast<std::uint32_t>(s.type),
                               {s.struct_name.data(), s.struct_name.size()}});
        }

        std::vector<PrismActionSchemaV1> c_actions;
        c_actions.reserve(actions.size());
        for (const auto &a : actions) {
            c_actions.push_back({{a.name.data(), a.name.size()}, a.param_count});
        }

        const PrismContractSchemaV1 schema{sizeof(PrismContractSchemaV1), c_slots.data(),
                                           c_slots.size(), c_actions.data(), c_actions.size()};
        return host->bind_contract(host->context, &schema) == 0;
    }

    static void *Create(const PrismAppInitV1 *init) noexcept
    {
        if (!ValidHost(init)) {
            return nullptr;
        }

        try {
            if (!BindContractIfSupported(init->host)) {
                return nullptr;
            }

            std::unique_ptr<ModuleT> instance;
            if constexpr (std::is_constructible_v<ModuleT, const PrismHostApiV1 *,
                                                  std::string_view>) {
                const bool has_assets = init->struct_size >= offsetof(PrismAppInitV1, assets_root) +
                                                                 sizeof(init->assets_root) &&
                                        init->assets_root.data != nullptr;
                const std::string_view assets =
                    has_assets ? std::string_view(init->assets_root.data, init->assets_root.size)
                               : std::string_view{};
                instance = std::make_unique<ModuleT>(init->host, assets);
            } else {
                instance = std::make_unique<ModuleT>(init->host);
            }

            Ready(init->host);
            return instance.release();
        } catch (...) {
            return nullptr;
        }
    }

    static void Destroy(void *raw) noexcept
    {
        delete static_cast<ModuleT *>(raw);
    }

    static void OnAction(void *raw, PrismStringViewV1 action) noexcept
    {
        if constexpr (HasOnAction<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                self->Action({action.data, action.size});
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnTypedAction(void *raw, std::uint32_t action_id, const PrismValueV1 *args,
                              std::size_t count) noexcept
    {
        if constexpr (HasOnTypedAction<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                self->OnTypedAction(action_id, {args, count});
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnTextEdit(void *raw, PrismStringViewV1 action, PrismStringViewV1 text) noexcept
    {
        if constexpr (HasOnTextEdit<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                self->Edit({action.data, action.size}, {text.data, text.size});
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnTick(void *raw, std::uint64_t now_ns) noexcept
    {
        if constexpr (HasOnTick<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                self->Tick(now_ns);
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnLaunchEvent(void *raw, const PrismLaunchEventV1 *event) noexcept
    {
        if constexpr (HasOnLaunchEvent<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (event && event->struct_size >= sizeof(*event)) {
                    self->LaunchEvent(*event);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnInstanceEvent(void *raw, const PrismInstanceEventV1 *event) noexcept
    {
        if constexpr (HasOnInstanceEvent<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (event && event->struct_size >= sizeof(*event)) {
                    self->InstanceEvent(*event);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnGesture(void *raw, const PrismGestureEventV1 *event) noexcept
    {
        if constexpr (HasOnGesture<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (event && event->struct_size >= sizeof(*event)) {
                    self->Gesture(*event);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnLayoutState(void *raw, const PrismLayoutStateV1 *state) noexcept
    {
        if constexpr (HasOnLayoutState<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (state && state->struct_size >= offsetof(PrismLayoutStateV1, boundaries_size)) {
                    self->LayoutState(*state);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnLayoutControlResult(void *raw, const PrismLayoutControlResultV1 *result) noexcept
    {
        if constexpr (HasOnLayoutControlResult<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (result && result->struct_size >= sizeof(*result)) {
                    self->ControlResult(*result);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnWorkCompleted(void *raw, const PrismWorkCompletionV1 *completion) noexcept
    {
        if constexpr (HasOnWorkCompleted<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (completion && completion->struct_size >= sizeof(*completion)) {
                    self->Complete(*completion);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnTaskCompleted(void *raw, const PrismTaskResultV1 *result) noexcept
    {
        if constexpr (HasOnTaskCompleted<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (result && result->struct_size >= offsetof(PrismTaskResultV1, diagnostic) +
                                                         sizeof(result->diagnostic)) {
                    self->TaskComplete(*result);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static std::int32_t OnLegacyClose(void *raw) noexcept
    {
        if constexpr (HasOnLegacyClose<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                return self->RequestLegacyClose() ? 1 : 0;
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
        return 1;
    }

    static std::int32_t OnCloseRequest(void *raw, const PrismCloseRequestV1 *request) noexcept
    {
        if constexpr (HasOnCloseRequest<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (request && request->struct_size >= sizeof(*request)) {
                    return self->RequestClose(*request);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
        return PRISM_CLOSE_ACCEPT_V1;
    }

    static void OnFeedbackAction(void *raw, const PrismFeedbackActionEventV1 *event) noexcept
    {
        if constexpr (HasOnFeedbackAction<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (event && event->struct_size >= sizeof(*event)) {
                    self->FeedbackAction(*event);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnFeedbackResult(void *raw, const PrismFeedbackResultV1 *result) noexcept
    {
        if constexpr (HasOnFeedbackResult<ModuleT>) {
            if (result && result->struct_size >= sizeof(*result)) {
                static_cast<ModuleT *>(raw)->FeedbackResult(*result);
            }
        }
    }

    static void OnThemeEvent(void *raw, const PrismThemeEventV1 *event) noexcept
    {
        if constexpr (HasOnThemeEvent<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (event && event->struct_size >= offsetof(PrismThemeEventV1, color_scheme)) {
                    self->ThemeEvent(*event);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnControlValue(void *raw, const PrismControlValueEventV1 *event) noexcept
    {
        if constexpr (HasOnControlValue<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (event && event->struct_size >= sizeof(*event)) {
                    self->ControlValue(*event);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnServiceReply(void *raw, const PrismServiceReplyV1 *reply) noexcept
    {
        if constexpr (HasOnServiceReply<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (reply && reply->struct_size >= sizeof(*reply)) {
                    self->OnServiceReply(*reply);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static void OnServiceEvent(void *raw, const PrismServiceEventV1 *event) noexcept
    {
        if constexpr (HasOnServiceEvent<ModuleT>) {
            auto *self = static_cast<ModuleT *>(raw);
            try {
                if (event && event->struct_size >= sizeof(*event)) {
                    self->OnServiceEvent(*event);
                }
            } catch (...) {
                RecoverIfSupported(self);
            }
        }
    }

    static const PrismAppModuleV1 *Descriptor() noexcept
    {
        static const PrismAppModuleV1 kModule{
            .struct_size = sizeof(PrismAppModuleV1),
            .abi_version = PRISM_APP_ABI_V1,
            .create = &Create,
            .destroy = &Destroy,
            .on_action = HasOnAction<ModuleT> ? &OnAction : nullptr,
            .on_tick = HasOnTick<ModuleT> ? &OnTick : nullptr,
            .on_launch_event = HasOnLaunchEvent<ModuleT> ? &OnLaunchEvent : nullptr,
            .on_instance_event = HasOnInstanceEvent<ModuleT> ? &OnInstanceEvent : nullptr,
            .on_theme_event = HasOnThemeEvent<ModuleT> ? &OnThemeEvent : nullptr,
            .on_work_completed = HasOnWorkCompleted<ModuleT> ? &OnWorkCompleted : nullptr,
            .on_gesture = HasOnGesture<ModuleT> ? &OnGesture : nullptr,
            .on_layout_state = HasOnLayoutState<ModuleT> ? &OnLayoutState : nullptr,
            .on_layout_control_result =
                HasOnLayoutControlResult<ModuleT> ? &OnLayoutControlResult : nullptr,
            .on_text_edit = HasOnTextEdit<ModuleT> ? &OnTextEdit : nullptr,
            .on_close_requested = HasOnLegacyClose<ModuleT> ? &OnLegacyClose : nullptr,
            .on_control_value = HasOnControlValue<ModuleT> ? &OnControlValue : nullptr,
            .on_task_completed = HasOnTaskCompleted<ModuleT> ? &OnTaskCompleted : nullptr,
            .on_close_request = HasOnCloseRequest<ModuleT> ? &OnCloseRequest : nullptr,
            .on_feedback_action = HasOnFeedbackAction<ModuleT> ? &OnFeedbackAction : nullptr,
            .on_feedback_result = HasOnFeedbackResult<ModuleT> ? &OnFeedbackResult : nullptr,
            .on_typed_action = HasOnTypedAction<ModuleT> ? &OnTypedAction : nullptr,
            .on_service_reply = HasOnServiceReply<ModuleT> ? &OnServiceReply : nullptr,
            .on_service_event = HasOnServiceEvent<ModuleT> ? &OnServiceEvent : nullptr,
        };
        return &kModule;
    }
};

} // namespace prism::app

#define PRISM_REGISTER_MODULE(ModuleClass, ContractClass)                                          \
    extern "C" PRISM_APP_EXPORT const PrismAppModuleV1 *prism_app_module_v1()                      \
    {                                                                                              \
        return ::prism::app::ModuleAdapter<ModuleClass, ContractClass>::Descriptor();              \
    }
