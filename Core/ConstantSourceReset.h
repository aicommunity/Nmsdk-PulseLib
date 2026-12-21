#pragma once

#include "NSource.h"

namespace NMSDK {

// Initial conditions are selected by the simulation protocol, never by
// model names, input values or the observed response.
enum class ConstantSourceStart { Amplitude, ZeroUntilCalculation };

// A reset is synchronous. Limit the choice to the calling thread and
// restore its previous policy even when a nested reset fails.
class RDK_LIB_TYPE ConstantSourceResetScope final {
public:
 explicit ConstantSourceResetScope(ConstantSourceStart start) noexcept;
 ~ConstantSourceResetScope() noexcept;
 ConstantSourceResetScope(const ConstantSourceResetScope&) = delete;
 ConstantSourceResetScope& operator=(const ConstantSourceResetScope&) = delete;
private:
 ConstantSourceStart previous_;
};
}
