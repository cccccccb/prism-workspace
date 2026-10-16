#pragma once
#include "prism/contracts/types.hpp"
#include <memory>
#include <vector>

namespace prism::runtime {
// Topology records contain identities only. Copies share the record; writers
// detach before changing it, and callers never receive mutable record access.
class NodeTopology {
public:
    contracts::NodeId Parent() const noexcept
    {
        return data_->parent;
    }

    const std::vector<contracts::NodeId> &Children() const noexcept
    {
        return data_->children;
    }

    void SetParent(contracts::NodeId parent)
    {
        if (parent != data_->parent) {
            Write().parent = parent;
        }
    }

    void AppendChild(contracts::NodeId child)
    {
        Write().children.push_back(child);
    }

    void ReserveChildren(std::size_t size)
    {
        if (size > data_->children.capacity()) {
            Write().children.reserve(size);
        }
    }

    void ClearChildren()
    {
        if (!data_->children.empty()) {
            data_ = std::make_shared<Data>(Data{data_->parent, {}});
        }
    }

    bool SharesRecordWith(const NodeTopology &other) const noexcept
    {
        return data_ == other.data_;
    }

    void Swap(NodeTopology &other) noexcept
    {
        data_.swap(other.data_);
    }

private:
    struct Data {
        contracts::NodeId parent;
        std::vector<contracts::NodeId> children;
    };

    Data &Write()
    {
        if (!data_.unique()) {
            data_ = std::make_shared<Data>(*data_);
        }
        return *data_;
    }

    static const std::shared_ptr<Data> &Empty()
    {
        static const auto empty = std::make_shared<Data>();
        return empty;
    }

    std::shared_ptr<Data> data_{Empty()};
};
} // namespace prism::runtime
