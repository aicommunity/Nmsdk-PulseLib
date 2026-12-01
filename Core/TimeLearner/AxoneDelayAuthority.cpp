#include "AxoneDelayAuthority.h"
#include <algorithm>
#include <functional>
#include <map>
#include <mutex>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
struct Slot {
    const void* token=nullptr;
    UModuleIdentityObservation ownerIdentity,delayIdentity;
    bool Current() const{return ownerIdentity.IsCurrent() && delayIdentity.IsCurrent();}
};
std::mutex authorityMutex;
std::map<const NAxoneDelay*,Slot> authorities;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
}

struct AxoneDelayAuthority::Impl {
    RDK::UModuleIdentityObservation ownerIdentity;
    std::vector<const NAxoneDelay*> held;
    explicit Impl(RDK::UContainer* owner){
        Need(owner!=nullptr,"axone_authority_null_owner");ownerIdentity=owner->ObserveIdentity();
    }
    bool CurrentLocked() const {
        if(held.empty() || !ownerIdentity.IsCurrent())return false;
        for(const auto* delay:held){
            const auto found=authorities.find(delay);
            if(found==authorities.end() || found->second.token!=this || !found->second.Current())return false;
        }
        return true;
    }
};

AxoneDelayAuthority::AxoneDelayAuthority(RDK::UContainer* owner):implementation(std::make_unique<Impl>(owner)){}
AxoneDelayAuthority::~AxoneDelayAuthority(){Release();}
bool AxoneDelayAuthority::TryAcquire(const std::vector<RDK::UEPtr<NAxoneDelay>>& delays){
    Need(!delays.empty() && delays.size()<=4096,"axone_authority_invalid_scope_size");
    std::vector<const NAxoneDelay*> wanted;wanted.reserve(delays.size());
    for(const auto& delay:delays){Need(bool(delay),"axone_authority_null_delay");wanted.push_back(delay.Get());}
    std::sort(wanted.begin(),wanted.end(),std::less<const NAxoneDelay*>{});
    Need(std::adjacent_find(wanted.begin(),wanted.end())==wanted.end(),"axone_authority_duplicate_delay");
    auto& state=*implementation;std::lock_guard<std::mutex> guard(authorityMutex);
    if(!state.held.empty())return wanted==state.held && state.CurrentLocked();
    if(!state.ownerIdentity.IsCurrent())return false;
    // Allocate and validate the entire next registry before publishing it.
    // Failure, including allocation failure, leaves every existing claim intact.
    auto next=authorities;
    for(auto at=next.begin();at!=next.end();)if(!at->second.Current())at=next.erase(at);else ++at;
    for(const auto* delay:wanted)if(next.count(delay))return false;
    for(const auto& delay:delays){
        const auto identity=delay->ObserveIdentity();if(!identity.IsCurrent())return false;
        next.emplace(delay.Get(),Slot{&state,state.ownerIdentity,identity});
    }
    authorities.swap(next);state.held.swap(wanted);return true;
}
bool AxoneDelayAuthority::IsCurrent() const{
    std::lock_guard<std::mutex> guard(authorityMutex);return implementation->CurrentLocked();
}
bool AxoneDelayAuthority::Owns(const NAxoneDelay* delay) const{
    std::lock_guard<std::mutex> guard(authorityMutex);const auto& state=*implementation;
    return state.CurrentLocked() && std::find(state.held.begin(),state.held.end(),delay)!=state.held.end();
}
std::size_t AxoneDelayAuthority::Size() const{
    std::lock_guard<std::mutex> guard(authorityMutex);return implementation->held.size();
}
void AxoneDelayAuthority::Release() noexcept{
    std::lock_guard<std::mutex> guard(authorityMutex);auto& state=*implementation;
    for(const auto* delay:state.held){const auto at=authorities.find(delay);
        if(at!=authorities.end() && at->second.token==&state)authorities.erase(at);}
    state.held.clear();
}
}
