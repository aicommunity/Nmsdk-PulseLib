#pragma once
#include "AxoneArborArchive.h"
#include <memory>

namespace NMSDK::TimeLearner {
// Private environment/clock and a complete physical model. Only immutable
// already-matching storage images are shared with the working model. Loading
// requires an archive of that exact quiescent working model. No active engine
// environment is switched and no live owner is replaced.
class RDK_LIB_TYPE AxoneArborSandbox {
public:
    AxoneArborSandbox();
    ~AxoneArborSandbox();
    AxoneArborSandbox(const AxoneArborSandbox&)=delete;
    AxoneArborSandbox& operator=(const AxoneArborSandbox&)=delete;
    void Load(const QJsonObject& archive,const AxoneArborBindings& working);
    // Explicit donor path for structural preparation. The archive may describe
    // a DIFFERENT, single-recipient model at the same clock. The working model
    // is still guarded and never replaced. Matching existing images are reused;
    // unused new donor images may remain registered after cleanup.
    void LoadPreparedBranch(const QJsonObject& archive,const AxoneArborBindings& working);
    bool Loaded() const;
    const AxoneArborBindings& Bindings() const;
    // Checks physical parameters/connections, all working lifetimes, images,
    // current working root and its time. Not a hash of hidden dynamic state.
    bool WorkingUnchanged() const;
    // Explicitly resets ONLY the private model to time zero. All its edited
    // nodes must already be built/initialized; no Default or whole-root rebuild.
    void BeginWindow(unsigned maximumSamples);
    void Calculate();
    void AdvanceTime();
    // A partial window is false. No selectivity or training decision is made.
    QJsonObject FinishWindow();
    // Invalidates all borrowed candidate bindings. Failure is explicit and
    // requires worker recovery, never a new model attempt in the same scope.
    bool Clear() noexcept;
private:
    void LoadArchive(const QJsonObject&,const AxoneArborBindings&,bool requireSamePhysics);
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
