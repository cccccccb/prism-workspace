#pragma once
#include "prism/runtime/blueprint.hpp"
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

namespace prism::runtime {
// Copies share read-only authored values. Mutation is confined to these methods;
// no mutable reference can escape and later modify another candidate's values.
class NodeProperties {
public:
    const std::map<DslProperty, PropertyValue> &Values() const
    {
        return data_->values;
    }

    const std::set<DslProperty> &Explicit() const
    {
        return data_->explicit_properties;
    }

    const std::vector<ThemeRef> &ThemeRefs() const
    {
        return data_->theme_refs;
    }

    void SetResolved(DslProperty property, const PropertyValue &value)
    {
        Write().values[property] = value;
    }

    void MarkExplicit(DslProperty property)
    {
        Write().explicit_properties.insert(property);
    }

    void AddThemeRef(const ThemeRef &ref)
    {
        Write().theme_refs.push_back(ref);
    }

    void SetThemeRef(const ThemeRef &ref)
    {
        auto &data = Write();
        data.explicit_properties.insert(ref.target);
        std::erase_if(data.theme_refs, [target = ref.target](const ThemeRef &item) {
            return item.target == target;
        });
        data.theme_refs.push_back(ref);
    }

    void ClearThemeRef(DslProperty property)
    {
        auto &data = Write();
        std::erase_if(data.theme_refs,
                      [property](const ThemeRef &item) { return item.target == property; });
    }

    void SetAuthored(DslProperty property, const PropertyValue &value)
    {
        auto &data = Write();
        data.values[property] = value;
        data.explicit_properties.insert(property);
        std::erase_if(data.theme_refs,
                      [property](const ThemeRef &ref) { return ref.target == property; });
    }

private:
    struct Data {
        std::map<DslProperty, PropertyValue> values;
        std::set<DslProperty> explicit_properties;
        std::vector<ThemeRef> theme_refs;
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
