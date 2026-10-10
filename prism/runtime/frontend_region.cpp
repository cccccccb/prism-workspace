#include "frontend_composition_p.hpp"
#include <stdexcept>

namespace prism::runtime {
class FrontendRegionWork {
public:
    explicit FrontendRegionWork(FrontendRegionRequest request) : request_(std::move(request))
    {
    }

    std::shared_ptr<const TaskOutput> operator()(std::stop_token stop) const
    {
        auto output = std::make_shared<FrontendRegionOutput>();
        output->input_ = request_;
        try {
            const auto &master = *request_.master;
            ValidateFrontendRegionSources(*master.loading_, master.provenance_, request_, stop);
            const auto view = request_.view->View();
            ValidateUnitBindings(master.Plan(), view.Root(), view.Source());
        } catch (const LoadFailure &error) {
            output->diagnostic_ = error.Diagnostic();
        }
        CheckSourceCancellation(stop);
        return output;
    }

private:
    FrontendRegionRequest request_;
};

TaskRequest MakeFrontendRegionTask(FrontendRegionRequest request)
{
    if (!request.id || !request.master || request.master->Diagnostic() || !request.view ||
        !request.view->IsPublished() || request.view->Diagnostic() || !request.view->Candidate() ||
        request.view->Candidate()->Kind() != FrontendKind::View || request.component.empty() ||
        request.component.size() > 128) {
        throw std::invalid_argument("Invalid frontend region request");
    }
    return {request.id, TaskPriority::Deferred, 32ULL * 1024 * 1024,
            FrontendRegionWork(std::move(request))};
}

const std::optional<LoadDiagnostic> &FrontendRegionOutput::Diagnostic() const noexcept
{
    return diagnostic_;
}

PreparedComponent FrontendRegionOutput::View() const
{
    if (diagnostic_) {
        throw LoadFailure(*diagnostic_);
    }
    return input_.view->View().WithRetention(shared_from_this());
}

std::uint64_t FrontendRegionOutput::RetainedBytes() const noexcept
{
    return sizeof(*this) + input_.component.capacity() +
           (diagnostic_
                ? diagnostic_->message.capacity() + diagnostic_->source.component_id.capacity() +
                      diagnostic_->source.source_path.capacity() +
                      diagnostic_->source.source_version.capacity()
                : 0);
}
} // namespace prism::runtime
