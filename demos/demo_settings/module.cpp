#include "settings_contract.hpp"

#include "prism/app/message_bus.hpp"
#include "prism/app/module_adapter.hpp"
#include "prism/protocols/dialog.hpp"
#include "prism/protocols/settings.hpp"
#include "prism/protocols/system.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace prism::settings {

namespace {

static std::string_view View(PrismStringViewV1 value) noexcept
{
    return value.data ? std::string_view(value.data, value.size) : std::string_view{};
}

static std::string Fixed(double value, unsigned precision = 0)
{
    std::ostringstream text;
    text << std::fixed << std::setprecision(precision) << value;
    return text.str();
}

} // namespace

class SettingsModule {
public:
    explicit SettingsModule(const PrismHostApiV1 *host) : host_(host), writer_(host), bus_(host)
    {
        PublishStatic();
        PublishMetrics();
        RequestMetrics();
        Schedule();

        theme_request_ = prism::app::SelectTheme(host_, {});
        if (!theme_request_) {
            SetError("Theme unavailable");
        }
    }

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
    {
        static constexpr std::array<std::pair<LocalAction, ActionHandler>, 8> kHandlers = {{
            {LocalAction::SelectPage, &SettingsModule::HandleSelectPage},
            {LocalAction::RefreshMetrics, &SettingsModule::HandleRefresh},
            {LocalAction::ToggleMonitoring, &SettingsModule::HandleToggleMonitoring},
            {LocalAction::ResetMonitoring, &SettingsModule::HandleResetMonitoring},
            {LocalAction::SetInterval, &SettingsModule::HandleSetInterval},
            {LocalAction::SelectTheme, &SettingsModule::HandleSelectTheme},
            {LocalAction::SelectScheme, &SettingsModule::HandleSelectScheme},
            {LocalAction::DismissError, &SettingsModule::HandleDismissError},
        }};

        const auto action = static_cast<LocalAction>(action_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == action) {
                (this->*handler)(args);
                return;
            }
        }
    }

    void Tick(std::uint64_t)
    {
        if (monitoring_) {
            RequestMetrics();
            Schedule();
        }
    }

    void ThemeEvent(const PrismThemeEventV1 &event)
    {
        constexpr auto base_size = offsetof(PrismThemeEventV1, color_scheme);
        if (event.status == 2) {
            if (event.request_id == theme_request_) {
                const auto detail = View(event.detail);
                SetError(detail.empty() ? "Appearance change rejected" : detail);
            }
            return;
        }

        if (event.status > 1 || event.generation < theme_generation_) {
            return;
        }

        theme_generation_ = event.generation;
        selected_theme_ = std::string(View(event.id));
        selected_scheme_ = event.struct_size >= base_size + sizeof(event.color_scheme)
                               ? std::string(View(event.color_scheme))
                               : std::string("dark");
        theme_status_.clear();
        PublishStatic();
    }

    void OnServiceReply(const PrismServiceReplyV1 &reply)
    {
        bus_.OnServiceReply(reply);
    }

    void OnServiceEvent(const PrismServiceEventV1 &event)
    {
        bus_.OnServiceEvent(event);
    }

private:
    using ActionHandler = void (SettingsModule::*)(std::span<const PrismValueV1>);

    struct HostInfoReceiver {
        SettingsModule *self{nullptr};

        void operator()(prism::app::ServiceResult<prism::proto::system::InfoReply> res) const
        {
            if (self) {
                self->OnHostInfo(std::move(res));
            }
        }
    };

    struct TelemetryReceiver {
        SettingsModule *self{nullptr};

        void operator()(prism::app::ServiceResult<prism::proto::system::TelemetryReply> res) const
        {
            if (self) {
                self->OnTelemetry(std::move(res));
            }
        }
    };

    struct ResetDialogReceiver {
        SettingsModule *self{nullptr};

        void operator()(prism::app::ServiceResult<prism::proto::dialog::ShowReply> res) const
        {
            if (self) {
                self->OnResetDialogReply(std::move(res));
            }
        }
    };

    void OnHostInfo(prism::app::ServiceResult<prism::proto::system::InfoReply> res)
    {
        if (!res.Ok()) {
            return;
        }

        cpu_cores_ = std::max<std::uint32_t>(1U, res.value.cpu_cores);
        host_summary_ = res.value.hostname + " · " + res.value.architecture + " · " +
                        std::to_string(res.value.cpu_cores) + " cores · " +
                        res.value.kernel_release;

        if (res.value.memory_total_kb > 0ULL) {
            const std::uint64_t avail =
                std::min(res.value.memory_available_kb, res.value.memory_total_kb);
            const std::uint64_t used = res.value.memory_total_kb - avail;
            memory_usage_ =
                static_cast<double>(used) / static_cast<double>(res.value.memory_total_kb);
            mem_usage_text_ = Fixed(static_cast<double>(used) / 1048576.0, 1) + " / " +
                              Fixed(static_cast<double>(res.value.memory_total_kb) / 1048576.0, 1) +
                              " GiB";
        }

        PublishStatic();
        PublishMetrics();
    }

    void OnTelemetry(prism::app::ServiceResult<prism::proto::system::TelemetryReply> res)
    {
        if (!res.Ok()) {
            return;
        }

        const double ratio =
            std::clamp(res.value.load_avg_1m / static_cast<double>(cpu_cores_), 0.0, 1.0);
        cpu_usage_ = ratio;
        cpu_usage_text_ = Fixed(ratio * 100.0) + "% · load " + Fixed(res.value.load_avg_1m, 2);

        if (res.value.temp_available) {
            gpu_usage_text_ = Fixed(res.value.cpu_temp_c, 1) + "°C" +
                              (res.value.under_voltage_now ? " · Low Power" : "");
        } else {
            gpu_usage_text_ = "5m load " + Fixed(res.value.load_avg_5m, 2);
        }

        PublishMetrics();
    }

    void HandleSelectPage(std::span<const PrismValueV1> args)
    {
        SelectPagePayload payload{};
        if (Contract::Decoder::DecodeSelectPage(args, payload)) {
            page_ = payload.page;
            PublishStatic();
        }
    }

    void HandleRefresh(std::span<const PrismValueV1>)
    {
        RequestMetrics();
    }

    void HandleToggleMonitoring(std::span<const PrismValueV1>)
    {
        monitoring_ = !monitoring_;
        PublishStatic();
        if (monitoring_) {
            RequestMetrics();
            Schedule();
        }
    }

    void HandleResetMonitoring(std::span<const PrismValueV1>)
    {
        if (static_cast<bool>(dialog_call_)) {
            return;
        }
        if (!bus_.Available()) {
            ApplyResetMonitoring();
            return;
        }

        prism::proto::dialog::Show req;
        req.parent_window = bus_.ExportParentWindow();
        req.tone = static_cast<std::uint8_t>(prism::proto::dialog::Tone::Warning);
        req.title = "Reset monitoring defaults?";
        req.message = "Live system monitoring will resume with a 1000 ms sampling interval.";
        req.dismiss_on_escape = true;
        req.actions = {
            {.id = "cancel",
             .label = "Cancel",
             .role = static_cast<std::uint8_t>(prism::proto::dialog::ActionRole::Secondary),
             .is_default = false,
             .is_cancel = true},
            {.id = "reset",
             .label = "Reset",
             .role = static_cast<std::uint8_t>(prism::proto::dialog::ActionRole::Primary),
             .is_default = true,
             .is_cancel = false},
        };

        dialog_call_ = bus_.Send(req, ResetDialogReceiver{this});
        if (!dialog_call_) {
            SetError("Confirmation dialog unavailable");
        }
    }

    void OnResetDialogReply(prism::app::ServiceResult<prism::proto::dialog::ShowReply> res)
    {
        dialog_call_.Release();
        if (!res.Ok()) {
            SetError(res.diagnostic.empty() ? "Confirmation dialog failed" : res.diagnostic);
            return;
        }
        if (res.value.dismissed || res.value.action_id != "reset") {
            return;
        }
        ApplyResetMonitoring();
    }

    void ApplyResetMonitoring()
    {
        monitoring_ = true;
        interval_ms_ = 1000;
        theme_status_.clear();
        PublishStatic();
        RequestMetrics();
        Schedule();

        if (bus_.Available()) {
            persist_call_ = bus_.Send(
                prism::proto::settings::Set{
                    .key = "app.demo_settings.sampling_ms",
                    .value_json = std::to_string(interval_ms_),
                },
                {});
        }
    }

    void HandleSetInterval(std::span<const PrismValueV1> args)
    {
        SetIntervalPayload payload{};
        if (!Contract::Decoder::DecodeSetInterval(args, payload)) {
            return;
        }

        interval_ms_ = static_cast<std::uint64_t>(payload.ms);
        PublishStatic();
        Schedule();

        if (bus_.Available()) {
            persist_call_ = bus_.Send(
                prism::proto::settings::Set{
                    .key = "app.demo_settings.sampling_ms",
                    .value_json = std::to_string(interval_ms_),
                },
                {});
        }
    }

    void HandleSelectTheme(std::span<const PrismValueV1> args)
    {
        SelectThemePayload payload{};
        if (!Contract::Decoder::DecodeSelectTheme(args, payload)) {
            return;
        }

        theme_status_.clear();
        theme_request_ = prism::app::SelectTheme(host_, payload.id);
        if (!theme_request_) {
            SetError("Theme unavailable");
        }
    }

    void HandleSelectScheme(std::span<const PrismValueV1> args)
    {
        SelectSchemePayload payload{};
        if (!Contract::Decoder::DecodeSelectScheme(args, payload)) {
            return;
        }

        theme_status_.clear();
        theme_request_ = prism::app::SelectColorScheme(host_, payload.scheme);
        if (!theme_request_) {
            SetError("Color scheme unavailable");
        }
    }

    void HandleDismissError(std::span<const PrismValueV1>)
    {
        SetError({});
    }

    void SetError(std::string_view detail)
    {
        theme_status_ = std::string(detail);
        PublishStatic();
    }

    void Schedule()
    {
        if (monitoring_) {
            prism::app::Tick(host_, interval_ms_ * 1000000ULL);
        }
    }

    void RequestMetrics()
    {
        if (!bus_.Available()) {
            return;
        }
        info_call_ = bus_.Send(prism::proto::system::GetInfo{}, HostInfoReceiver{this});
        telemetry_call_ = bus_.Send(prism::proto::system::GetTelemetry{}, TelemetryReceiver{this});
    }

    void PublishStatic()
    {
        const auto batch = writer_.Batch();
        writer_.SetPage(page_);
        writer_.SetMonitoringActive(monitoring_);
        writer_.SetSamplingMs(static_cast<double>(interval_ms_));
        writer_.SetSelectedTheme(selected_theme_);
        writer_.SetSelectedScheme(selected_scheme_);
        writer_.SetThemeStatus(theme_status_);
        writer_.SetHostSummary(host_summary_);
    }

    void PublishMetrics()
    {
        const auto batch = writer_.Batch();
        writer_.SetCpuUsage(cpu_usage_);
        writer_.SetMemoryUsage(memory_usage_);
        writer_.SetCpuUsageText(cpu_usage_text_);
        writer_.SetMemUsageText(mem_usage_text_);
        writer_.SetGpuUsageText(gpu_usage_text_);
    }

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    prism::app::MessageBus bus_;
    prism::app::CallGuard info_call_;
    prism::app::CallGuard telemetry_call_;
    prism::app::CallGuard persist_call_;
    prism::app::CallGuard dialog_call_;
    std::uint32_t cpu_cores_{1};
    double cpu_usage_{0.0};
    double memory_usage_{0.0};
    std::string cpu_usage_text_{"—"};
    std::string mem_usage_text_{"—"};
    std::string gpu_usage_text_{"—"};
    double page_{0.0};
    std::uint64_t theme_request_{0};
    std::uint64_t theme_generation_{0};
    std::uint64_t interval_ms_{1000};
    bool monitoring_{true};
    std::string selected_theme_{"glass"};
    std::string selected_scheme_{"dark"};
    std::string theme_status_;
    std::string host_summary_{"Prism Desktop · Linux"};
};

} // namespace prism::settings

PRISM_REGISTER_MODULE(prism::settings::SettingsModule, prism::settings::Contract)
