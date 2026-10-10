#include "frontend_composition_p.hpp"
#include "retained_bytes_p.hpp"
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
constexpr std::uint64_t mib = 1024 * 1024;
using namespace retained_detail;

bool Published(const std::shared_ptr<const FrontendTaskOutput> &output, FrontendKind kind)
{
    return output && output->IsPublished() && !output->Diagnostic() && output->Candidate() &&
           output->Candidate()->Kind() == kind;
}

std::uint64_t InputBytes(const FrontendCompositionRequest &request)
{
    auto bytes = sizeof(request) + Storage(request.critical) + Text(request.package_root.native());
    for (const auto &unit : request.critical) {
        bytes += Text(unit.id);
    }
    return bytes;
}

std::uint64_t PlanBytes(const LoadPlan &plan)
{
    auto bytes = sizeof(plan) + Text(plan.source.component_id) + Text(plan.source.source_path) +
                 Text(plan.source.source_version) + Text(plan.package_root.native()) +
                 Text(plan.layout_path.native()) + Storage(plan.components) +
                 Storage(plan.bindings);
    for (const auto &unit : plan.components) {
        bytes += Text(unit.id) + Text(unit.source_path.native()) + Texts(unit.after);
    }
    for (const auto &binding : plan.bindings) {
        bytes += Text(binding.name);
        if (const auto *value = std::get_if<std::string>(&binding.initial)) {
            bytes += Text(*value);
        }
    }
    return bytes;
}
} // namespace

class FrontendCompositionWork {
public:
    explicit FrontendCompositionWork(FrontendCompositionRequest request)
        : request_(std::move(request))
    {
    }

    std::shared_ptr<const TaskOutput> operator()(std::stop_token stop) const
    {
        auto output = std::make_shared<FrontendCompositionOutput>();
        try {
            ValidateFrontendCompositionSources(request_, stop);
            const auto &loading = *request_.loading->Candidate();
            const auto &definition = std::get<LoadDefinition>(loading.Payload());
            LoadPlan plan;
            plan.version = 2;
            plan.legacy = false;
            plan.source = loading.Source();
            plan.package_root = request_.package_root;
            plan.layout_path = definition.layout_path;
            plan.components = definition.components;
            plan.bindings = definition.bindings;
            plan.source_bytes = loading.DslSourceBytes();

            std::vector<PreparedUnit> units;
            units.reserve(request_.critical.size());
            for (const auto &unit : request_.critical) {
                CheckSourceCancellation(stop);
                units.push_back({unit.id, unit.view->View()});
            }
            output->view_ = ComposeModuleCritical(plan, request_.layout->Layout(), units, stop);
            output->plan_ = std::move(plan);
            output->loading_ = request_.loading;
            output->provenance_.push_back(request_.layout);
            for (const auto &unit : request_.critical) {
                output->provenance_.push_back(unit.view);
            }
        } catch (const LoadFailure &error) {
            output->diagnostic_ = error.Diagnostic();
        } catch (const SourceError &error) {
            if (error.Code() == SourceErrorCode::Cancelled) {
                throw;
            }
            output->diagnostic_ = LoadDiagnostic{
                LoadStage::Semantic, request_.loading->Candidate()->Source(), 0, error.what()};
        }
        CheckSourceCancellation(stop);
        if (output->RetainedBytes() > request_.result_bytes) {
            throw BudgetFailure(BudgetError::ReservationTooLarge,
                                "Frontend composition exceeds result budget");
        }
        return output;
    }

private:
    FrontendCompositionRequest request_;
};

TaskRequest MakeFrontendCompositionTask(FrontendCompositionRequest request)
{
    if (!request.id || !Published(request.loading, FrontendKind::Loading) ||
        !Published(request.layout, FrontendKind::Layout) ||
        request.critical.size() > kMaxLoadComponents || !request.package_root.is_absolute() ||
        request.package_root.native().size() > 4096 ||
        !ValidSourceUtf8(request.package_root.native()) || !request.result_bytes ||
        request.result_bytes > 32 * mib || InputBytes(request) > 64 * 1024) {
        throw std::invalid_argument("Invalid frontend composition input/budget");
    }
    for (const auto &unit : request.critical) {
        if (unit.id.empty() || unit.id.size() > 128 || !ValidSourceUtf8(unit.id) ||
            !Published(unit.view, FrontendKind::View)) {
            throw std::invalid_argument("Invalid frontend composition unit");
        }
    }
    const auto bytes = InputBytes(request) + request.result_bytes + 64 * mib;
    const auto id = request.id;
    return {id, TaskPriority::Critical, bytes, FrontendCompositionWork(std::move(request))};
}

const std::optional<LoadDiagnostic> &FrontendCompositionOutput::Diagnostic() const noexcept
{
    return diagnostic_;
}

const LoadPlan &FrontendCompositionOutput::Plan() const
{
    if (diagnostic_) {
        throw LoadFailure(*diagnostic_);
    }
    if (!plan_) {
        throw std::logic_error("Frontend composition has no plan");
    }
    return *plan_;
}

PreparedComponent FrontendCompositionOutput::View() const
{
    if (diagnostic_) {
        throw LoadFailure(*diagnostic_);
    }
    if (!view_) {
        throw std::logic_error("Frontend composition has no View");
    }
    return view_->WithRetention(shared_from_this());
}

std::uint64_t FrontendCompositionOutput::RetainedBytes() const noexcept
{
    auto bytes = sizeof(*this) + shared_bytes + (view_ ? view_->RetainedBytes() : 0) +
                 (plan_ ? PlanBytes(*plan_) : 0) + Storage(provenance_);
    if (diagnostic_) {
        bytes += Text(diagnostic_->message) + Text(diagnostic_->source.component_id) +
                 Text(diagnostic_->source.source_path) + Text(diagnostic_->source.source_version);
    }
    return bytes;
}
} // namespace prism::runtime
