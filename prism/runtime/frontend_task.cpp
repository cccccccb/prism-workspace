#include "prism/runtime/frontend_task.hpp"
#include "retained_bytes_p.hpp"
#include <chrono>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace prism::runtime {
namespace {
constexpr std::uint64_t mib = 1024 * 1024;
constexpr std::uint64_t max_request_bytes = 64 * 1024;
using namespace retained_detail;

struct RegistrationBytes {
    std::uint64_t operator()(const FrontendDirectorySource &source) const noexcept
    {
        return Text(source.id.value) + Text(source.root);
    }

    std::uint64_t operator()(const FrontendPackSource &source) const noexcept
    {
        return Text(source.id.value) + Text(source.file);
    }
};

std::uint64_t RequestBytes(const FrontendTaskRequest &request) noexcept
{
    const auto &frontend = request.frontend;
    const auto &application = frontend.application;
    auto bytes = sizeof(FrontendTaskRequest) + shared_bytes + Storage(request.sources.providers) +
                 Storage(request.sources.modules) + Text(application.id.value) +
                 Text(application.provider.value) + Text(application.root) +
                 Storage(application.dependencies) + Storage(application.resources) +
                 Text(frontend.entry.role) + Text(frontend.entry.path) +
                 Texts(frontend.capabilities) + Text(request.sources.package_root);
    for (const auto &source : request.sources.providers) {
        bytes += std::visit(RegistrationBytes{}, source);
    }
    for (const auto &module : request.sources.modules) {
        bytes += Text(module.provider.value) + Text(module.manifest);
    }
    for (const auto &module : application.dependencies) {
        bytes += Text(module.value);
    }
    for (const auto &mount : application.resources) {
        bytes += Text(mount.authority) + Text(mount.source);
    }
    if (frontend.expected_lock) {
        bytes += frontend.expected_lock->RetainedBytes();
    }
    return bytes;
}

struct ProviderFactory {
    std::stop_token stop;
    ResourcePackLimits limits;

    std::shared_ptr<const SourceProvider> operator()(const FrontendDirectorySource &source) const
    {
        CheckSourceCancellation(stop);
        return std::make_shared<const DirectorySourceProvider>(source.id, source.root);
    }

    std::shared_ptr<const SourceProvider> operator()(const FrontendPackSource &source) const
    {
        return ResourcePackProvider::OpenFile(source.id, source.file, stop, limits);
    }
};

struct ProviderContext {
    FrontendProviderContext operator()(const FrontendDirectorySource &source) const
    {
        return {source.id, DigestContent("directory\n" + source.root)};
    }

    FrontendProviderContext operator()(const FrontendPackSource &source) const
    {
        return {source.id, DigestContent("file-pack\n" + source.file)};
    }
};

struct PackageSourceResolver {
    const std::filesystem::path &root;

    void Resolve(std::string &location) const
    {
        const auto path = std::filesystem::canonical(location);
        auto a = root.begin(), b = path.begin();
        for (; a != root.end() && b != path.end() && *a == *b; ++a, ++b) {
        }
        if (a != root.end()) {
            throw SourceError(SourceErrorCode::InvalidPath, "Frontend source escapes package root");
        }
        location = path.string();
    }

    void operator()(FrontendDirectorySource &value) const
    {
        Resolve(value.root);
    }

    void operator()(FrontendPackSource &value) const
    {
        Resolve(value.file);
    }
};

void SourceBudget(std::uint64_t bytes, std::uint64_t limit)
{
    if (bytes > limit) {
        throw BudgetFailure(BudgetError::ReservationTooLarge,
                            "Frontend source context exceeds its retained budget");
    }
}

void Validate(const FrontendTaskRequest &request)
{
    const auto &boundary = request.sources.package_root;
    if (!boundary.empty() &&
        (boundary.front() != '/' || boundary.size() > 4096 || !ValidSourceUtf8(boundary))) {
        throw std::invalid_argument("Invalid trusted package boundary");
    }
    const auto &limits = request.limits;
    if (!request.id || !request.catalog || request.sources.providers.empty() ||
        request.sources.providers.size() > 16 || request.sources.modules.size() > 64 ||
        static_cast<unsigned>(request.priority) > static_cast<unsigned>(TaskPriority::Deferred) ||
        !limits.sources_bytes || limits.sources_bytes > 16 * mib || !limits.result_bytes ||
        limits.result_bytes > 32 * mib || limits.workspace_bytes < 64 * mib ||
        limits.workspace_bytes > 128 * mib || RequestBytes(request) > max_request_bytes) {
        throw std::invalid_argument("Invalid frontend task input or budget");
    }
    std::set<SourceProviderId> providers;
    for (const auto &source : request.sources.providers) {
        const auto id = std::visit([](const auto &value) { return value.id; }, source);
        const auto path = std::visit(
            [](const auto &value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, FrontendPackSource>) {
                    return value.file;
                } else {
                    return value.root;
                }
            },
            source);
        if (id.value.empty() || id.value.size() > 128 || !ValidSourceUtf8(id.value) ||
            path.empty() || path.front() != '/' || path.size() > 4096 || !ValidSourceUtf8(path) ||
            !providers.insert(id).second) {
            throw std::invalid_argument("Invalid frontend source registration");
        }
    }
    std::set<std::pair<SourceProviderId, std::string>> modules;
    for (const auto &module : request.sources.modules) {
        if (!providers.contains(module.provider) ||
            NormalizeSourcePath(module.manifest) != module.manifest ||
            !modules.emplace(module.provider, module.manifest).second) {
            throw std::invalid_argument("Invalid frontend module registration");
        }
    }
    if (!providers.contains(request.frontend.application.provider)) {
        throw std::invalid_argument("Missing application source provider");
    }
}
} // namespace

class FrontendTaskWork {
public:
    explicit FrontendTaskWork(FrontendTaskRequest request) : request_(std::move(request))
    {
    }

    std::shared_ptr<const TaskOutput> operator()(std::stop_token stop) const
    {
        auto output = std::make_shared<FrontendTaskOutput>();
        output->result_limit_ = request_.limits.result_bytes;
        const ComponentSource source{
            request_.frontend.entry.role, request_.frontend.entry.path, {}};
        try {
            const auto read_started = std::chrono::steady_clock::now();
            output->index_ = Sources(stop, output->provider_contexts_);
            output->timings_.read_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                           std::chrono::steady_clock::now() - read_started)
                                           .count();
            output->source_context_bytes_ = output->index_->RetainedBytes();
            const auto compile_started = std::chrono::steady_clock::now();
            output->candidate_ = PrepareFrontend(output->index_, request_.frontend, stop,
                                                 request_.limits.compilation);
            output->timings_.prepare_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                              std::chrono::steady_clock::now() - compile_started)
                                              .count();
            CheckSourceCancellation(stop);
        } catch (const BudgetFailure &) {
            throw;
        } catch (const LoadFailure &error) {
            output->candidate_.reset();
            output->index_.reset();
            output->diagnostic_ = error.Diagnostic();
        } catch (const compiler::CompilerError &error) {
            output->candidate_.reset();
            output->index_.reset();
            auto origin = source;
            if (!error.Origin().uri.empty()) {
                origin.source_path = error.Origin().uri;
            }
            output->diagnostic_ = LoadDiagnostic{LoadStage::Semantic, origin, error.Line(),
                                                 error.Message(), error.Span()};
        } catch (const SourceError &error) {
            if (error.Code() == SourceErrorCode::Cancelled) {
                throw;
            }
            output->candidate_.reset();
            output->index_.reset();
            output->diagnostic_ = LoadDiagnostic{LoadStage::Read, source, 0, error.what()};
        }
        const auto context_bytes = output->index_ ? output->index_->RetainedBytes() : 0;
        if (output->RetainedBytes() - context_bytes > request_.limits.result_bytes) {
            throw BudgetFailure(BudgetError::ReservationTooLarge,
                                "Frontend result/diagnostic exceeds its retained budget");
        }
        return output;
    }

private:
    FrontendTaskRequest request_;

    FrontendSourceRegistration Resolve(FrontendSourceRegistration source) const
    {
        if (request_.sources.package_root.empty()) {
            return source;
        }
        try {
            const auto root = std::filesystem::canonical(request_.sources.package_root);
            std::visit(PackageSourceResolver{root}, source);
            return source;
        } catch (const std::filesystem::filesystem_error &error) {
            throw SourceError(SourceErrorCode::Io, error.what());
        }
    }

    ModuleIndexLease Sources(std::stop_token stop,
                             std::vector<FrontendProviderContext> &contexts) const
    {
        CheckSourceCancellation(stop);
        ModuleIndexBuilder builder(request_.catalog);
        std::uint64_t provider_bytes{};
        for (const auto &registration : request_.sources.providers) {
            CheckSourceCancellation(stop);
            const auto source = Resolve(registration);
            contexts.push_back(std::visit(ProviderContext{}, source));
            auto provider = std::visit(ProviderFactory{stop, request_.limits.pack}, source);
            provider_bytes += provider->RetainedBytes();
            SourceBudget(provider_bytes, request_.limits.sources_bytes);
            builder.AddProvider(std::move(provider));
        }
        for (const auto &module : request_.sources.modules) {
            CheckSourceCancellation(stop);
            builder.AddSourceModule(module.provider, module.manifest, stop);
            SourceBudget(builder.RetainedBytes(), request_.limits.sources_bytes);
        }

        const auto index = builder.Freeze();
        SourceBudget(index->RetainedBytes(), request_.limits.sources_bytes);
        CheckSourceCancellation(stop);
        return index;
    }
};

class FrontendPublicationWork {
public:
    explicit FrontendPublicationWork(std::shared_ptr<const FrontendTaskOutput> prepared)
        : prepared_(std::move(prepared))
    {
    }

    std::shared_ptr<const TaskOutput> operator()(std::stop_token stop) const
    {
        auto output = std::make_shared<FrontendTaskOutput>();
        output->result_limit_ = prepared_->result_limit_;
        output->source_context_bytes_ = prepared_->source_context_bytes_;
        output->provider_contexts_ = prepared_->provider_contexts_;
        output->timings_ = prepared_->timings_;
        try {
            prepared_->candidate_->VerifySources(prepared_->index_, stop);
            output->candidate_ = prepared_->candidate_;
            output->published_ = true;
        } catch (const compiler::CompilerError &error) {
            auto source = prepared_->candidate_->Source();
            if (!error.Origin().uri.empty()) {
                source.source_path = error.Origin().uri;
            }
            output->diagnostic_ = LoadDiagnostic{LoadStage::Read, source, error.Line(),
                                                 error.Message(), error.Span()};
        }
        CheckSourceCancellation(stop);
        if (output->RetainedBytes() > output->result_limit_) {
            throw BudgetFailure(BudgetError::ReservationTooLarge,
                                "Published frontend exceeds its retained budget");
        }
        return output;
    }

private:
    std::shared_ptr<const FrontendTaskOutput> prepared_;
};

FrontendTaskLimits SmallFrontendTaskLimits()
{
    FrontendTaskLimits limits;
    limits.sources_bytes = 4 * mib;
    limits.result_bytes = 16 * mib;
    limits.compilation.snapshot_bytes = 16 * mib;
    return limits;
}

TaskRequest MakeFrontendTask(FrontendTaskRequest request)
{
    Validate(request);
    const auto bytes = RequestBytes(request) + request.limits.sources_bytes +
                       request.limits.result_bytes + request.limits.workspace_bytes;
    const auto id = request.id;
    const auto priority = request.priority;
    return {id, priority, bytes, FrontendTaskWork(std::move(request))};
}

TaskRequest MakeFrontendPublicationTask(std::uint64_t id,
                                        std::shared_ptr<const FrontendTaskOutput> prepared,
                                        TaskPriority priority)
{
    if (!id || !prepared || !prepared->candidate_ || !prepared->index_ || prepared->published_ ||
        static_cast<unsigned>(priority) > static_cast<unsigned>(TaskPriority::Deferred)) {
        throw std::invalid_argument("Invalid frontend publication request");
    }
    // The input context/candidate remains charged to its original scheduler lease.
    // Verification rereads one bounded source at a time; no parser or provider is created.
    return {id, priority, prepared->result_limit_ + 32 * mib,
            FrontendPublicationWork(std::move(prepared))};
}

const std::optional<FrontendCandidate> &FrontendTaskOutput::Candidate() const noexcept
{
    return candidate_;
}

const std::optional<LoadDiagnostic> &FrontendTaskOutput::Diagnostic() const noexcept
{
    return diagnostic_;
}

FrontendTimings FrontendTaskOutput::Timings() const noexcept
{
    return timings_;
}

bool FrontendTaskOutput::IsPublished() const noexcept
{
    return published_;
}

PreparedComponent FrontendTaskOutput::View() const
{
    if (diagnostic_) {
        throw LoadFailure(*diagnostic_);
    }
    if (!published_ || !candidate_ || candidate_->Kind() != FrontendKind::View) {
        throw std::logic_error("Frontend task has no published View");
    }
    return std::get<PreparedComponent>(candidate_->Payload()).WithRetention(shared_from_this());
}

std::uint64_t FrontendTaskOutput::SourceContextBytes() const noexcept
{
    return source_context_bytes_;
}

PreparedLayout FrontendTaskOutput::Layout() const
{
    if (diagnostic_) {
        throw LoadFailure(*diagnostic_);
    }
    if (!published_ || !candidate_ || candidate_->Kind() != FrontendKind::Layout) {
        throw std::logic_error("Frontend task has no published Layout");
    }
    return std::get<PreparedLayout>(candidate_->Payload()).WithRetention(shared_from_this());
}

std::span<const FrontendProviderContext> FrontendTaskOutput::ProviderContexts() const noexcept
{
    return provider_contexts_;
}

std::uint64_t FrontendTaskOutput::RetainedBytes() const noexcept
{
    auto bytes = sizeof(FrontendTaskOutput) + shared_bytes +
                 (candidate_ ? candidate_->RetainedBytes() : 0) +
                 (index_ ? index_->RetainedBytes() : 0) + Storage(provider_contexts_);
    for (const auto &context : provider_contexts_) {
        bytes += Text(context.provider.value);
    }
    if (diagnostic_) {
        bytes += Text(diagnostic_->message) + Text(diagnostic_->source.component_id) +
                 Text(diagnostic_->source.source_path) + Text(diagnostic_->source.source_version);
    }
    return bytes;
}
} // namespace prism::runtime
