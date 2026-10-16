#pragma once

#include "prism/contracts/display_list.hpp"
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace prism::contracts {

class PaintCommandView;

// Published through shared_ptr<const>. Identity belongs to one producer pool;
// revision changes only when actual commands, child identities/revisions,
// instance scopes or the declared local ink change. Published values and their
// child references must remain immutable; reusing an identity/revision for
// different content violates the producer contract. Resource IDs describe the
// transitive dependency set; resource registration/version validity remains
// the resource owner's responsibility.
struct PaintContent {
    PaintContentId id{};
    std::uint64_t revision{};
    std::optional<LogicalRect> local_ink;
    std::vector<DrawCommand> commands;
    std::vector<ResourceId> images;
    std::vector<ResourceId> fonts;

    // Only pool-published immutable objects have trusted preparation. A value
    // copy must not inherit preparation borrowing the original command storage.
    const PaintCommandView *PreparedView() const noexcept;

private:
    friend class PaintContentPool;
    friend class PaintPublicationWork;
    const PaintContent *prepared_owner_{};
    std::shared_ptr<const PaintCommandView> prepared_;
};

class PaintContentPool {
public:
    PaintContentPool();
    ~PaintContentPool();
    PaintContentPool(const PaintContentPool &) = delete;
    PaintContentPool &operator=(const PaintContentPool &) = delete;

    PaintContentId Reserve();
    std::shared_ptr<const PaintContent> Publish(PaintContentId id,
                                                std::vector<DrawCommand> commands,
                                                std::optional<LogicalRect> local_ink = {});
    // Existing immutable references remain valid. Retired IDs cannot be reused.
    void Retire(PaintContentId id);

private:
    friend class PaintPublicationWork;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Pool and immutable child references must outlive this owner-thread work.
// Cancellation leaves the previous published revision intact.
class PaintPublicationWork {
public:
    PaintPublicationWork(PaintContentPool &, PaintContentId, std::vector<DrawCommand>,
                         std::optional<LogicalRect> local_ink = {});
    ~PaintPublicationWork();
    bool Advance(std::size_t, std::chrono::steady_clock::time_point);
    bool Ready() const noexcept;
    std::size_t CompletedWork() const noexcept;
    std::shared_ptr<const PaintContent> Result() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Half-open indices into PaintCommandView::Commands(). External instance
// pushes occupy [begin, content_begin), its expanded content occupies
// [content_begin, content_end), and reverse pops occupy [content_end, end).
// The instance pointer refers to the original immutable graph command.
struct PaintInstanceRange {
    const PaintInstance *instance{};
    std::size_t begin{}, content_begin{}, content_end{}, end{};
};

// One bounded painter-order view for every consumer. Leaves are referenced,
// including glyph arrays; only external instance scope pushes/pops are owned.
// The input frame/content must outlive the view. Repeated shared children are
// expanded at every occurrence. Invalid identities, cycles, unbalanced local
// scopes, instance depth >1024, graphics scope depth >256, or more than 100000
// expanded primitives throw. These two depth budgets are independent; Scene
// composition can use several content references per supported Scene level.
class PaintCommandView {
public:
    explicit PaintCommandView(std::span<const DrawCommand> commands);
    explicit PaintCommandView(const DisplayList &list);
    ~PaintCommandView();
    PaintCommandView(PaintCommandView &&) noexcept;
    PaintCommandView &operator=(PaintCommandView &&) noexcept;
    PaintCommandView(const PaintCommandView &) = delete;
    PaintCommandView &operator=(const PaintCommandView &) = delete;

    std::span<const DrawCommand *const> Commands() const noexcept;
    // One record per occurrence in preorder, including empty/shared content.
    // Record indices and storage remain stable for this view, including moves.
    std::span<const PaintInstanceRange> Instances() const noexcept;
    std::size_t InstanceDepth() const noexcept;
    std::size_t ScopeDepth() const noexcept;

private:
    friend class PaintExpansionWork;
    PaintCommandView();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Borrows an immutable graph until completion/cancellation. No partial view is
// exposed. One work unit processes a command, scope, instance range or boundary.
class PaintExpansionWork {
public:
    explicit PaintExpansionWork(std::span<const DrawCommand> commands);
    bool Advance(std::size_t max_work, std::chrono::steady_clock::time_point deadline);
    bool Ready() const noexcept;
    std::size_t CompletedWork() const noexcept;
    PaintCommandView Take();

private:
    PaintCommandView view_;
};

// Pixel-content equality across independent producer namespaces. Identities,
// revisions and frame metadata alone neither establish nor prevent equality.
bool SamePaintCommands(std::span<const DrawCommand> lhs, std::span<const DrawCommand> rhs);

} // namespace prism::contracts
