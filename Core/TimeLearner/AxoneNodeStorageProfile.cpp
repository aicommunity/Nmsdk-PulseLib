#include "AxoneNodeStorageProfile.h"
#include "../NPulseChannel.h"
#include "../NPulseMembrane.h"
#include "../NPulseLTZone.h"
#include <cmath>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const std::string& reason){if(!value)throw ClassImageError("axone_node_profile",reason);}
bool Positive(double value){return std::isfinite(value) && value>0.;}
struct Lease {
    UEPtr<UStorage> storage;UEPtr<UContainer> object;
    ~Lease(){if(object)storage->ReturnObject(object);}
};
template<class T> UEPtr<T> Take(UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,const std::string& image,unsigned frequency){
    Need(storage->CheckClass(image),"missing_template:"+image);
    auto base=dynamic_pointer_cast<UContainer>(storage->TakeObject(image));auto typed=dynamic_pointer_cast<T>(base);
    if(!typed){if(base)storage->ReturnObject(base);throw ClassImageError("axone_node_profile","wrong_template_type:"+image);}
    typed->SetEnvironment(environment);typed->UnInit();typed->SetGlobalTimeStep(frequency);return typed;
}
void Rate(UEPtr<UContainer> node,unsigned frequency){
    Need(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==frequency,"effective_clock_or_lifecycle");
    for(int i=0;i<node->GetNumComponents();++i)Rate(node->GetComponentByIndex(i),frequency);
}
void Prepare(UEPtr<UContainer> node,unsigned frequency){
    const auto marker=node->OperationFailureSequence();node->Build();node->SetGlobalTimeStep(frequency);node->Init();node->Reset();
    Need(!node->HasOperationFailureSince(marker),"native_preparation_failed");Rate(node,frequency);
}
UEPtr<NPulseChannel> Channel(UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,NPulseChannelCommon* original,
                            unsigned frequency,double capacity){
    Need(original!=nullptr,"missing_channel");
    auto base=original->Alloc(storage,false);auto copy=dynamic_pointer_cast<NPulseChannel>(base);
    if(!copy){if(base)storage->ReturnObject(base);throw ClassImageError("axone_node_profile","unsupported_channel_copy");}
    try{
        Need(!copy->GetOwner(),"owned_channel_copy");copy->SetEnvironment(environment);
        // The source membrane is a private construction prototype. Standalone
        // channel images retain no links to its synapses or other components.
        copy->BreakLinks();copy->UnInit();copy->SetGlobalTimeStep(frequency);copy->Capacity=capacity;
        Prepare(copy,frequency);Need(copy->Capacity.GetData()==capacity,"channel_capacity_not_applied");return copy;
    }catch(...){storage->ReturnObject(base);throw;}
}
}
RegisteredAxoneNodeStorageProfile RegisterAxoneNodeStorageProfile(
    RDK::UEPtr<RDK::UStorage> storage,RDK::UEPtr<RDK::UEnvironment> environment,const AxoneNodeStorageProfileSpec& s){
    Need(storage && environment && !s.name.empty() && s.frequencyHz>0 && Positive(s.capacity) && Positive(s.ltTimeConstant) &&
         Positive(s.threshold) && std::isfinite(s.thresholdOff) && s.thresholdOff>=0. && s.thresholdOff<s.threshold &&
         Positive(s.pulseAmplitude),"invalid_specification");
    auto membrane=Take<NPulseMembrane>(storage,environment,s.membraneBaseClass,s.frequencyHz);Lease membraneLease{storage,membrane};
    auto zone=Take<NPulseLTZone>(storage,environment,s.ltZoneBaseClass,s.frequencyHz);Lease zoneLease{storage,zone};
    Prepare(membrane,s.frequencyHz);
    auto positive=dynamic_cast<NPulseChannel*>(membrane->GetPosChannel(0));
    auto negative=dynamic_cast<NPulseChannel*>(membrane->GetNegChannel(0));Need(positive && negative,"missing_native_channel_roles");
    RegisteredAxoneNodeStorageProfile result;
    result.membraneBaseClass=s.membraneBaseClass;result.ltZoneBaseClass=s.ltZoneBaseClass;
    result.excChannelBaseClass=positive->GetCompClassName();result.inhChannelBaseClass=negative->GetCompClassName();
    result.excChannelClass=s.name+"_ExcChannel";result.inhChannelClass=s.name+"_InhChannel";
    result.membraneClass=s.name+"_Membrane";result.ltZoneClass=s.name+"_LTZone";
    auto exc=Channel(storage,environment,positive,s.frequencyHz,s.capacity);Lease excLease{storage,exc};
    auto inh=Channel(storage,environment,negative,s.frequencyHz,s.capacity);Lease inhLease{storage,inh};
    zone->Threshold=s.threshold;zone->ThresholdOff=s.thresholdOff;zone->TimeConstant=s.ltTimeConstant;
    zone->PulseAmplitude=s.pulseAmplitude;zone->UseLTZIntegtation=s.integrate;zone->UseSpikeStabilizer=s.stabilizeSpike;
    Prepare(zone,s.frequencyHz);
    Need(zone->Threshold.GetData()==s.threshold && zone->ThresholdOff.GetData()==s.thresholdOff &&
         zone->TimeConstant.GetData()==s.ltTimeConstant && zone->PulseAmplitude.GetData()==s.pulseAmplitude &&
         zone->UseLTZIntegtation.GetData()==s.integrate && zone->UseSpikeStabilizer.GetData()==s.stabilizeSpike,"lt_parameters_not_applied");
    RegisterClassImage(storage,result.excChannelClass,exc);result.classNames.push_back(result.excChannelClass);
    RegisterClassImage(storage,result.inhChannelClass,inh);result.classNames.push_back(result.inhChannelClass);
    membrane->ExcChannelClassName=result.excChannelClass;membrane->InhChannelClassName=result.inhChannelClass;
    Prepare(membrane,s.frequencyHz);
    positive=dynamic_cast<NPulseChannel*>(membrane->GetPosChannel(0));negative=dynamic_cast<NPulseChannel*>(membrane->GetNegChannel(0));
    Need(positive && negative && positive->Capacity.GetData()==s.capacity && negative->Capacity.GetData()==s.capacity,"membrane_channel_readback");
    RegisterClassImage(storage,result.membraneClass,membrane);result.classNames.push_back(result.membraneClass);
    RegisterClassImage(storage,result.ltZoneClass,zone);result.classNames.push_back(result.ltZoneClass);return result;
}
}
