#pragma once

#include <map>
#include <set>
#include <string>
#include <cmath>

#include "../../../Rdk/Core/Engine/UContainer.h"

namespace NMSDK {

// Snapshot before AddMissingComponent can reuse or replace a named block.
// Explicit coordinates (including the origin) must survive a rebuild.
class PulseChildLayout
{
    std::map<std::string, RDK::MVector<double,3>> previous;
    std::map<double, std::set<double>> positions;

public:
    explicit PulseChildLayout(const RDK::UContainer& owner)
    {
        for (int i = 0; i < owner.GetNumComponents(); ++i)
        {
            auto child = owner.GetComponentByIndex(i);
            if (!child) continue;
            const auto& p = child->GetCoord();
            previous.emplace(child->GetName(), p);
            if (std::isfinite(p(0)) && std::isfinite(p(1)))
                positions[p(0)].insert(p(1));
        }
    }

    void place(RDK::UContainer& child, double x, double y)
    {
        auto old = previous.find(child.GetName());
        if (old != previous.end())
        {
            child.SetCoord(old->second);
            return;
        }
        // Keep a free row when adding a synapse next to an existing group.
        for (;;)
        {
            const double start = y;
            for (auto col = positions.upper_bound(x - 7); col != positions.end() && col->first < x + 7; ++col)
            {
                auto row = col->second.upper_bound(y - 2);
                if (row != col->second.end() && *row < y + 2)
                    y = *row + 3.5;
            }
            if (y == start) break;
        }
        positions[x].insert(y);
        child.SetCoord(RDK::MVector<double,3>(x,y,0));
    }
};

} // namespace NMSDK
