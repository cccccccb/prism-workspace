#include "prism/runtime/dsl_module.hpp"
#include <array>
#include <barrier>
#include <cassert>
#include <cstddef>
#include <exception>
#include <string>
#include <string_view>
#include <thread>

using namespace prism::runtime;

namespace {
constexpr std::size_t thread_count = 8;

void AddField(CatalogBuilder &builder, unsigned number, double default_value = 1)
{
    PropertyDescriptor property;
    property.key = {{{"Example"}}, {number}};
    property.name = "field" + std::to_string(number);
    property.default_value = default_value;
    builder.AddProperty(property);

    TypeDescriptor type;
    type.key = {{{"Example"}}, {number}};
    type.name = "Type" + std::to_string(number);
    type.properties.push_back(property.key);
    builder.AddType(type);
}

CatalogBuilder MakeBuilder(bool reverse = false, double default_value = 1)
{
    CatalogBuilder builder;
    builder.AddModule({{"Example"}, {}});
    builder.AddPrimitive({Kind::Box, false});

    for (unsigned n = 0; n < 2; ++n) {
        AddField(builder, reverse ? 2 - n : n + 1, default_value);
    }
    return builder;
}

ContentDigest IndexDigest(const CatalogLease &catalog)
{
    ModuleIndexBuilder builder(catalog);
    const auto index = builder.Freeze();
    assert(index->Catalog() == catalog);
    return index->CatalogDigest();
}

void CheckCanonicalEmptyDigest()
{
    const auto catalog = CatalogBuilder().Freeze();
    constexpr std::string_view canonical =
        R"({"domains":[],"extensions":[],"geometries":[],"modules":[],"primitives":[],"properties":[],"types":[],"values":[]})";
    const auto expected = DigestContent(canonical);
    assert(CatalogContentDigest(*catalog) == expected);
    assert(IndexDigest(catalog) == expected);
}

struct DigestResult {
    ContentDigest value;
    std::exception_ptr error;
};

struct DigestRead {
    CatalogLease catalog;
    std::barrier<> &start;
    DigestResult &result;
    bool through_index{};

    void operator()() const
    {
        start.arrive_and_wait();

        try {
            result.value = through_index ? IndexDigest(catalog) : CatalogContentDigest(*catalog);
            for (unsigned repeat = 0; repeat < 4; ++repeat) {
                assert(CatalogContentDigest(*catalog) == result.value);
                assert(IndexDigest(catalog) == result.value);
            }
        } catch (...) {
            result.error = std::current_exception();
        }
    }
};

void CheckConcurrentColdRead()
{
    // Neither digest nor ModuleIndexBuilder has accessed this frozen instance yet.
    const auto catalog = MakeBuilder().Freeze();
    std::barrier start(static_cast<std::ptrdiff_t>(thread_count + 1));
    std::array<DigestResult, thread_count> results;
    std::array<std::jthread, thread_count> workers;

    for (std::size_t i = 0; i < thread_count; ++i) {
        workers[i] = std::jthread(DigestRead{catalog, start, results[i], i % 2 == 0});
    }
    start.arrive_and_wait();
    for (auto &worker : workers) {
        worker.join();
    }

    const auto expected = CatalogContentDigest(*MakeBuilder(true).Freeze());
    for (const auto &result : results) {
        assert(!result.error);
        assert(result.value == expected);
    }
    assert(IndexDigest(catalog) == expected);
    assert(CatalogContentDigest(*MakeBuilder(false, 2).Freeze()) != expected);
}

void CheckFrozenSnapshotIsolation()
{
    auto builder = MakeBuilder();
    const auto original = builder.Freeze();
    const auto original_digest = CatalogContentDigest(*original);

    AddField(builder, 3);
    const auto changed = builder.Freeze();
    assert(CatalogContentDigest(*changed) != original_digest);
    assert(IndexDigest(changed) != original_digest);

    assert(original->Properties().size() == 2);
    assert(original->Types().size() == 2);
    assert(CatalogContentDigest(*original) == original_digest);
    assert(IndexDigest(original) == original_digest);

    const auto standard = StandardDslCatalog();
    const auto standard_digest = CatalogContentDigest(*standard);
    for (unsigned repeat = 0; repeat < 4; ++repeat) {
        assert(CatalogContentDigest(*standard) == standard_digest);
        assert(IndexDigest(standard) == standard_digest);
    }
}

CatalogLease InvalidResourceDefaults()
{
    CatalogBuilder builder;
    builder.AddModule({{"Example"}, {}});

    PropertyDescriptor property;
    property.key = {{{"Example"}}, {1}};
    property.name = "image";
    property.stored_type = StoredValueType::Resource;
    property.type = DslValueType::String;
    property.resource = ResourceContract{};
    property.default_value = prism::contracts::ResourceId{1};
    builder.AddProperty(property);
    return builder.Freeze();
}

std::string ReadInvalidDigest(const CatalogLease &catalog, bool through_index)
{
    try {
        if (through_index) {
            ModuleIndexBuilder builder(catalog);
        } else {
            CatalogContentDigest(*catalog);
        }
    } catch (const ModuleError &error) {
        assert(error.Code() == ModuleErrorCode::InvalidManifest);
        return error.Message();
    }
    assert(false);
    return {};
}

struct FailureResult {
    std::string message;
    std::exception_ptr error;
};

struct InvalidDigestRead {
    CatalogLease catalog;
    std::barrier<> &start;
    FailureResult &result;
    bool through_index{};

    void operator()() const
    {
        start.arrive_and_wait();

        try {
            result.message = ReadInvalidDigest(catalog, through_index);
        } catch (...) {
            result.error = std::current_exception();
        }
    }
};

void CheckFailedInitializationRetries()
{
    const auto catalog = InvalidResourceDefaults();
    std::barrier start(static_cast<std::ptrdiff_t>(thread_count + 1));
    std::array<FailureResult, thread_count> results;
    std::array<std::jthread, thread_count> workers;

    for (std::size_t i = 0; i < thread_count; ++i) {
        workers[i] = std::jthread(InvalidDigestRead{catalog, start, results[i], i % 2 == 0});
    }
    start.arrive_and_wait();
    for (auto &worker : workers) {
        worker.join();
    }

    const std::string expected =
        "Catalog resource defaults require stable resource references (D6)";
    for (const auto &result : results) {
        assert(!result.error);
        assert(result.message == expected);
    }
    for (unsigned repeat = 0; repeat < 8; ++repeat) {
        assert(ReadInvalidDigest(catalog, repeat % 2 == 0) == expected);
    }
}
} // namespace

int main()
{
    CheckCanonicalEmptyDigest();
    CheckConcurrentColdRead();
    CheckFrozenSnapshotIsolation();
    CheckFailedInitializationRetries();
}
