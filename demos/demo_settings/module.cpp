#include "metrics.hpp"
#include "settings_contract.hpp"

#include "prism/app/backend_sdk.hpp"
#include "prism/app/module_adapter.hpp"

#include <array>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace prism::settings {

namespace {

constexpr std::uint32_t kResetMonitoringChoice = 1;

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
    explicit SettingsModule(const PrismHostApiV1 *host)
        : host_(host), writer_(host), services_(host), settings_svc_(services_),
          system_svc_(services_)
    {
        PublishStatic();
        SampleAndPublish();
        Schedule();

        theme_request_ = prism::app::SelectTheme(host_, {});
        if (!theme_request_) {
            SetError("Theme unavailable");
        }

        if (services_.Available()) {
            info_call_ = system_svc_.GetInfo(HostInfoReceiver{this});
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
            SampleAndPublish();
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

    void TaskComplete(const PrismTaskResultV1 &result)
    {
        if (!reset_request_ || result.request_id != reset_request_ ||
            result.outcome > PRISM_TASK_FAILED_V1 ||
            (result.outcome == PRISM_TASK_SUCCEEDED_V1 &&
             result.choice_id != kResetMonitoringChoice)) {
            return;
        }

        reset_request_ = 0;
        if (result.outcome == PRISM_TASK_SUCCEEDED_V1) {
            monitoring_ = true;
            interval_ms_ = 1000;
            sampler_.ResetCpu();
            theme_status_.clear();
            PublishStatic();
            SampleAndPublish();
            Schedule();
        } else if (result.outcome == PRISM_TASK_FAILED_V1) {
            SetError("Monitoring reset could not open. Please try again");
        }
    }

    void OnServiceReply(const PrismServiceReplyV1 &reply)
    {
        services_.OnServiceReply(reply);
    }

    void OnServiceEvent(const PrismServiceEventV1 &event)
    {
        services_.OnServiceEvent(event);
    }

private:
    using ActionHandler = void (SettingsModule::*)(std::span<const PrismValueV1>);

    struct HostInfoReceiver {
        SettingsModule *self{nullptr};

        void operator()(prism::app::ServiceResult<prism::svc::SystemInfoReplyDto> res) const
        {
            if (!self || !res.Ok()) {
                return;
            }
            self->host_summary_ = res.value.hostname + " · " + res.value.architecture + " · " +
                                  std::to_string(res.value.cpu_cores) + " cores · " +
                                  res.value.kernel_release;
            self->PublishStatic();
        }
    };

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
        SampleAndPublish();
    }

    void HandleToggleMonitoring(std::span<const PrismValueV1>)
    {
        monitoring_ = !monitoring_;
        sampler_.ResetCpu();
        PublishStatic();
        if (monitoring_) {
            SampleAndPublish();
            Schedule();
        }
    }

    void HandleResetMonitoring(std::span<const PrismValueV1>)
    {
        if (reset_request_) {
            return;
        }

        if (!host_ ||
            host_->struct_size <
                offsetof(PrismHostApiV1, cancel_task) + sizeof(host_->cancel_task) ||
            !host_->task_capabilities || !host_->request_task ||
            !(host_->task_capabilities(host_->context) & PRISM_TASK_CAP_CONFIRMATION_V1)) {
            SetError("Confirmation is unavailable in this session");
            return;
        }

        const PrismTaskChoiceV1 choice{sizeof(choice),
                                       kResetMonitoringChoice,
                                       {"Reset", sizeof("Reset") - 1},
                                       PRISM_TASK_CHOICE_PRIMARY_V1};
        const PrismTaskRequestV1 request{
            sizeof(request),
            PRISM_TASK_CONFIRMATION_V1,
            {"Reset monitoring?", sizeof("Reset monitoring?") - 1},
            {"Turn monitoring on and restore a 1-second sampling interval.",
             sizeof("Turn monitoring on and restore a 1-second sampling interval.") - 1},
            &choice,
            1,
            nullptr};
        reset_request_ = host_->request_task(host_->context, &request);
        if (!reset_request_) {
            SetError("Unable to open confirmation. Please try again");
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

        if (services_.Available()) {
            persist_call_ = settings_svc_.Set("app.demo_settings.sampling_ms",
                                              std::to_string(interval_ms_), {});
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

    void SampleAndPublish()
    {
        const auto sample = sampler_.Sample();
        const std::string cpu = sample.cpu_usage ? Fixed(*sample.cpu_usage * 100.0) + "%" : "—";

        std::string memory = "—";
        std::string gpu = "—";
        double memory_usage = 0.0;
        if (sample.memory) {
            memory_usage = static_cast<double>(sample.memory->used_kib) / sample.memory->total_kib;
            memory = Fixed(sample.memory->used_kib / 1048576.0, 1) + " / " +
                     Fixed(sample.memory->total_kib / 1048576.0, 1) + " GiB";
        }

        if (sample.gpu_busy) {
            gpu = Fixed(*sample.gpu_busy * 100.0) + "%";
        }

        if (sample.gpu_frequency_hz) {
            gpu = (gpu == "—" ? std::string{} : gpu + " · ") +
                  Fixed(*sample.gpu_frequency_hz / 1000000.0) + " MHz";
        }

        if (sample.gpu_temperature_c) {
            gpu = (gpu == "—" ? std::string{} : gpu + " · ") + Fixed(*sample.gpu_temperature_c) +
                  "°C";
        }

        const auto batch = writer_.Batch();
        writer_.SetCpuUsage(sample.cpu_usage.value_or(0.0));
        writer_.SetMemoryUsage(memory_usage);
        writer_.SetCpuUsageText(cpu);
        writer_.SetMemUsageText(memory);
        writer_.SetGpuUsageText(gpu);
    }

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    prism::app::ServiceClient services_;
    prism::app::SettingsClient settings_svc_;
    prism::app::SystemClient system_svc_;
    prism::app::CallGuard info_call_;
    prism::app::CallGuard persist_call_;
    LinuxMetrics sampler_;
    double page_{0.0};
    std::uint64_t theme_request_{0};
    std::uint64_t theme_generation_{0};
    std::uint64_t interval_ms_{1000};
    std::uint64_t reset_request_{0};
    bool monitoring_{true};
    std::string selected_theme_{"glass"};
    std::string selected_scheme_{"dark"};
    std::string theme_status_;
    std::string host_summary_{"Prism Desktop · Linux"};
};

} // namespace prism::settings

PRISM_REGISTER_MODULE(prism::settings::SettingsModule, prism::settings::Contract)
