#pragma once
#include "prism/runtime/scene.hpp"
#include <chrono>

namespace prism::runtime {
enum class RegionPreparationState { Preparing, Ready, Failed, Consumed };

struct RegionTransactionIdentity {
    std::uint64_t scene{}, revision{};
    std::uint32_t node_generation{};
    bool operator==(const RegionTransactionIdentity &) const = default;
};

// Owner-thread transaction. Queued work holds IDs, never live Scene/Node pointers.
// Only Scene::AdvanceRegions constructs nodes. Projection and submission require
// Ready and a matching owner; neither operation implicitly finishes preparation.
class PreparedRegionTransaction {
public:
    ~PreparedRegionTransaction();
    PreparedRegionTransaction(const PreparedRegionTransaction &) = delete;
    PreparedRegionTransaction &operator=(const PreparedRegionTransaction &) = delete;
    RegionTransactionIdentity Identity() const noexcept;
    RegionPreparationState State() const noexcept;
    bool Ready() const noexcept;
    // Construction count can stay constant while validation is advancing.
    std::size_t ConstructedNodes() const noexcept;
    void BeginValidation(Scene &owner, const BindingValues &);
    bool AdvanceValidation(Scene &owner, std::size_t max_work,
                           std::chrono::steady_clock::time_point deadline);
    bool ValidationStarted(const BindingValues &) const noexcept;
    bool ValidationReady(const Scene &owner, const BindingValues &) const;
    void BeginLayout(const Scene &owner, const BindingValues &);
    bool AdvanceLayout(const Scene &owner, std::size_t max_work,
                       std::chrono::steady_clock::time_point deadline);
    bool LayoutPending() const noexcept;
    bool LayoutReady() const noexcept;
    std::size_t CompletedWork() const noexcept;
    bool SetBinding(const Scene &owner, std::string_view, const PropertyValue &);
    std::optional<TextLayoutInfo> TextLayoutInRegion(std::string_view) const;
    contracts::NodeId RegionId(std::string_view) const;
    bool RegionMounted(std::string_view) const;
    Dirty PendingDirty() const;
    std::shared_ptr<const InputSnapshot> CaptureInputSnapshot(const Scene &owner);
    std::shared_ptr<const InputSnapshot> CaptureLayoutGeometrySnapshot(const Scene &owner);
    bool ScrollTo(const Scene &owner, contracts::NodeId, double offset);
    void ImageReady(const Scene &owner, contracts::ResourceId, contracts::LogicalSize);
    bool Consumed() const noexcept;
    std::set<std::uint64_t> ReferencedImages() const;

private:
    friend class Scene;
    PreparedRegionTransaction();
    struct Pending;
    struct LayoutPreparation;
    struct PublicationValidation;
    void RequireMutable() const;
    bool AdvanceValidationCapture(Scene &owner);
    void PreparePublicationNode(Scene &owner);
    void PreparePublicationSlots(Scene &owner);
    class ShapingScope;
    const Scene &PreparedScene() const;
    void RequireOwner(const Scene &) const;
    contracts::NodeId AllocateNodeId();
    enum class ValidationPhase { Global, Scroll, Slider, Choice, Interaction, Binding, State };
    ValidationPhase validation_phase_{ValidationPhase::Global};
    std::vector<contracts::NodeId> validation_order_;
    std::size_t validation_cursor_{};
    std::uint64_t validation_time_{};
    std::unique_ptr<Scene::GlobalValidation> global_validation_;
    std::unique_ptr<LayoutPreparation> layout_preparation_;
    std::unique_ptr<PublicationValidation> publication_validation_;
    std::size_t completed_work_{};
    std::vector<Pending> pending_;
    std::vector<std::uint32_t> available_slots_;
    std::size_t next_available_{};
    std::uint32_t next_slot_{};
    RegionPreparationState state_{RegionPreparationState::Preparing};
    std::unique_ptr<Scene> candidate_;
    std::vector<RegionUpdate> updates_;
    std::vector<contracts::NodeId> projected_scroll_;
    RegionTransactionIdentity identity_;
};
} // namespace prism::runtime
