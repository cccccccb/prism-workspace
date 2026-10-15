#pragma once
#include "prism/runtime/scene.hpp"
#include <chrono>

namespace prism::runtime {
// Framework-owned preparation. Callers can project bindings and inspect layout,
// but cannot forge retained topology, descriptors, theme or resource ownership.
class PreparedRegionTransaction {
public:
    ~PreparedRegionTransaction();
    PreparedRegionTransaction(const PreparedRegionTransaction &) = delete;
    PreparedRegionTransaction &operator=(const PreparedRegionTransaction &) = delete;
    bool Advance(std::size_t max_nodes, std::chrono::steady_clock::time_point deadline);
    bool Ready() const noexcept;
    std::size_t ConstructedNodes() const noexcept;
    bool PrepareLayout(const BindingValues &, std::string *diagnostic = nullptr);
    const Scene &Preview() const;
    bool SetBinding(std::string_view, const PropertyValue &);
    void ResolveLayout();
    std::optional<TextLayoutInfo> TextLayoutInRegion(std::string_view) const;
    std::shared_ptr<const InputSnapshot> CaptureInputSnapshot();
    void ImageReady(contracts::ResourceId, contracts::LogicalSize);
    bool Consumed() const noexcept;
    std::set<std::uint64_t> ReferencedImages() const;

private:
    friend class Scene;
    PreparedRegionTransaction();
    struct Pending;
    void Complete();
    std::vector<Pending> pending_;
    Scene *source_{};
    std::weak_ptr<const unsigned char> lifetime_;
    bool ready_{}, failed_{};
    std::unique_ptr<Scene> candidate_;
    std::vector<RegionUpdate> updates_;
    std::uint64_t owner_{}, revision_{};
};
} // namespace prism::runtime
