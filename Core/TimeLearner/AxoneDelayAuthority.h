#pragma once
#include "../NAxoneDelay.h"
#include <cstddef>
#include <memory>
#include <vector>

namespace NMSDK::TimeLearner {
// One process-local registry for private trainers and shared-edit coordinators.
// A lease owns permission only, never the physical owner, delay or graph.
// Use one scheduler thread for native objects. The registry mutex serializes
// permission acquisition; it does not make model edits or clocks thread-safe.
class RDK_LIB_TYPE AxoneDelayAuthority {
public:
    explicit AxoneDelayAuthority(RDK::UContainer* owner);
    ~AxoneDelayAuthority();
    AxoneDelayAuthority(const AxoneDelayAuthority&)=delete;
    AxoneDelayAuthority& operator=(const AxoneDelayAuthority&)=delete;
    // All or none. False means a conflicting/stale lease or an attempted scope
    // replacement without Release. Invalid, null and duplicate scopes throw.
    // Reacquiring the identical current scope on this SAME object is harmless.
    bool TryAcquire(const std::vector<RDK::UEPtr<NAxoneDelay>>& delays);
    bool IsCurrent() const;
    bool Owns(const NAxoneDelay* delay) const;
    std::size_t Size() const;
    void Release() noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
