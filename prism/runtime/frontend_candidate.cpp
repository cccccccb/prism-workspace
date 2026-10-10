#include "frontend_compilation_p.hpp"
#include "retained_bytes_p.hpp"
#include <algorithm>
#include <utility>

namespace prism::runtime {
FrontendCandidate::FrontendCandidate(std::shared_ptr<const Data> data) : data_(std::move(data))
{
}

FrontendKind FrontendCandidate::Kind() const noexcept
{
    return data_->kind;
}

const FrontendPayload &FrontendCandidate::Payload() const noexcept
{
    return data_->payload;
}

const ComponentSource &FrontendCandidate::Source() const noexcept
{
    return data_->source;
}

const ModuleContentLock &FrontendCandidate::ContentLock() const noexcept
{
    return data_->lock;
}

ContentDigest FrontendCandidate::Digest() const noexcept
{
    return data_->digest;
}

std::size_t FrontendCandidate::SourceBytes() const noexcept
{
    return data_->source_bytes;
}

std::size_t FrontendCandidate::DslSourceBytes() const noexcept
{
    return data_->dsl_source_bytes;
}

namespace {
struct PayloadBytes {
    template <typename T> std::uint64_t operator()(const T &value) const noexcept
    {
        return value.RetainedBytes();
    }

    std::uint64_t operator()(const LoadDefinition &value) const noexcept
    {
        using namespace retained_detail;
        auto bytes = sizeof(LoadDefinition) + Text(value.layout_path.native()) +
                     Storage(value.components) + Storage(value.bindings);
        for (const auto &unit : value.components) {
            bytes += Text(unit.id) + Text(unit.source_path.native()) + Texts(unit.after);
        }
        for (const auto &binding : value.bindings) {
            bytes += Text(binding.name);
            if (const auto *text = std::get_if<std::string>(&binding.initial)) {
                bytes += Text(*text);
            }
        }
        return bytes;
    }
};
} // namespace

std::uint64_t FrontendCandidate::RetainedBytes() const noexcept
{
    using namespace retained_detail;
    auto bytes = sizeof(Data) + shared_bytes + Text(data_->source.component_id) +
                 Text(data_->source.source_path) + Text(data_->source.source_version) +
                 data_->lock.RetainedBytes() + Storage(data_->receipts) +
                 std::visit(PayloadBytes{}, data_->payload);
    for (const auto &receipt : data_->receipts) {
        bytes += receipt.source->RetainedBytes();
    }
    // A resource shared by the payload and receipts may be charged twice, conservatively.
    return bytes;
}

void FrontendCandidate::VerifySources(const ModuleIndexLease &index, std::stop_token stop) const
{
    CheckSourceCancellation(stop);
    if (!index || index->CatalogDigest() != data_->lock.catalog) {
        throw ModuleError(ModuleErrorCode::SourceChanged, "Frontend catalog changed");
    }

    for (const auto &receipt : data_->receipts) {
        CheckSourceCancellation(stop);
        const auto &expected = *receipt.source;
        const SourceOrigin origin{receipt.id, expected.uri};
        try {
            const auto provider = index->Provider(expected.provider);
            if (provider->Instance() != expected.provider_instance) {
                throw ModuleError(ModuleErrorCode::SourceChanged,
                                  "Frontend source provider instance changed", origin);
            }
            const auto actual = provider->ReadBinary(
                expected.path, std::max<std::size_t>(1, expected.bytes.size()), stop);
            if (actual->digest != expected.digest || actual->metadata != expected.metadata ||
                actual->bytes.size() != expected.bytes.size()) {
                throw ModuleError(ModuleErrorCode::SourceChanged,
                                  "Frontend source content or declaration changed", origin);
            }
        } catch (const SourceError &error) {
            if (error.Code() == SourceErrorCode::Cancelled) {
                throw;
            }
            throw ModuleError(ModuleErrorCode::SourceChanged, error.what(), origin);
        } catch (const ModuleError &error) {
            if (error.Code() == ModuleErrorCode::SourceChanged) {
                throw;
            }
            throw ModuleError(ModuleErrorCode::SourceChanged, error.Message(), origin);
        }
    }
    CheckSourceCancellation(stop);
}
} // namespace prism::runtime
