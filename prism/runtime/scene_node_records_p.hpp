#pragma once
#include "prism/contracts/types.hpp"
#include <array>
#include <cassert>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace prism::runtime {
// A view owns frozen pages plus its own writable pages, never another view.
// Page size is a storage granularity, independent of renderer or target device.
template <typename Record> class NodeRecordTable {
public:
    NodeRecordTable() = default;
    NodeRecordTable(const NodeRecordTable &) = delete;
    NodeRecordTable &operator=(const NodeRecordTable &) = delete;

    static constexpr std::size_t PageSize = 32;
    static constexpr std::size_t MaxSlots = 8192;

    const Record *Find(contracts::NodeId id) const noexcept
    {
        const auto *slot = FindSlot(id);
        return slot ? slot->record.get() : nullptr;
    }

    std::unique_ptr<NodeRecordTable> Fork() const
    {
        auto result = std::make_unique<NodeRecordTable>();
        result->base_ = base_;
        result->overlay_.resize(base_.size());
        for (std::size_t page = 0; page < overlay_.size(); ++page) {
            if (overlay_[page]) {
                result->base_[page] = overlay_[page];
            }
        }
        return result;
    }

    void Create(contracts::NodeId id)
    {
        if (Find(id)) {
            throw std::logic_error("Duplicate node record identity");
        }
        auto &slot = MutableSlot(id);
        slot.record = Empty();
        slot.id = id;
    }

    Record &Edit(contracts::NodeId id)
    {
        if (!Find(id)) {
            throw std::logic_error("Missing node record identity");
        }
        auto &slot = MutableSlot(id);
        if (!slot.record.unique()) {
            slot.record = std::make_shared<Record>(*slot.record);
        }
        return *slot.record;
    }

    // Prepare every publication page before making any visible changes. This
    // does not change slot identities or record values, and may throw.
    void Reserve(contracts::NodeId id)
    {
        (void)MutableSlot(id);
    }

    bool IsReserved(contracts::NodeId id) const noexcept
    {
        const auto page = id.index / PageSize;
        return id && page < overlay_.size() && overlay_[page] && overlay_[page].unique();
    }

    void SwapPrepared(contracts::NodeId id, NodeRecordTable &other,
                      contracts::NodeId other_id) noexcept
    {
        auto &slot = PreparedSlot(id);
        auto &other_slot = other.PreparedSlot(other_id);
        assert(slot.id == id && other_slot.id == other_id);
        slot.record.swap(other_slot.record);
    }

    void PublishPrepared(contracts::NodeId id, const NodeRecordTable &source,
                         contracts::NodeId source_id) noexcept
    {
        const auto *source_slot = source.FindSlot(source_id);
        assert(source_slot);
        auto &slot = PreparedSlot(id);
        slot.record = source_slot->record;
        slot.id = id;
    }

    void RemovePrepared(contracts::NodeId id) noexcept
    {
        auto &slot = PreparedSlot(id);
        // A replacement can already occupy this index with a new generation.
        if (slot.id == id) {
            slot.record.reset();
            slot.id = {};
        }
    }

    // Destructive retirement only: callers must stop resolving this table.
    bool ReleaseLastPage() noexcept
    {
        if (base_.empty()) {
            return false;
        }
        overlay_.pop_back();
        base_.pop_back();
        return true;
    }

    void Seal() noexcept
    {
        for (std::size_t page = 0; page < overlay_.size(); ++page) {
            if (overlay_[page]) {
                base_[page] = overlay_[page];
                overlay_[page].reset();
            }
        }
    }

private:
    struct Slot {
        contracts::NodeId id;
        std::shared_ptr<Record> record;
    };

    using Page = std::array<Slot, PageSize>;

    const Slot *FindSlot(contracts::NodeId id) const noexcept
    {
        const auto index = id.index / PageSize;
        if (!id || index >= base_.size()) {
            return nullptr;
        }
        const auto *page = overlay_[index] ? overlay_[index].get() : base_[index].get();
        if (!page) {
            return nullptr;
        }
        const auto &slot = (*page)[id.index % PageSize];
        return slot.id == id ? &slot : nullptr;
    }

    Slot &MutableSlot(contracts::NodeId id)
    {
        if (!id || id.index >= MaxSlots) {
            throw std::length_error("Invalid node record slot");
        }
        const auto index = id.index / PageSize;
        if (index >= base_.size()) {
            // Reserve both arrays first so allocation failure cannot leave
            // different logical lengths visible to readers.
            base_.reserve(index + 1);
            overlay_.reserve(index + 1);
            base_.resize(index + 1);
            overlay_.resize(index + 1);
        }
        auto &page = overlay_[index];
        if (!page) {
            if (base_[index] && base_[index].unique()) {
                // Every page originates as mutable storage in this class. A
                // sole-owned sealed page has no frozen readers, so reclaim it
                // rather than copying a page and record for ordinary live edits.
                page = std::const_pointer_cast<Page>(std::move(base_[index]));
            } else {
                page =
                    base_[index] ? std::make_shared<Page>(*base_[index]) : std::make_shared<Page>();
            }
        } else if (!page.unique()) {
            page = std::make_shared<Page>(*page);
        }
        return (*page)[id.index % PageSize];
    }

    Slot &PreparedSlot(contracts::NodeId id) noexcept
    {
        const auto index = id.index / PageSize;
        assert(id && index < overlay_.size() && overlay_[index] && overlay_[index].unique());
        return (*overlay_[index])[id.index % PageSize];
    }

    static const std::shared_ptr<Record> &Empty()
    {
        static const auto empty = std::make_shared<Record>();
        return empty;
    }

    std::vector<std::shared_ptr<const Page>> base_;
    std::vector<std::shared_ptr<Page>> overlay_;
};
} // namespace prism::runtime
