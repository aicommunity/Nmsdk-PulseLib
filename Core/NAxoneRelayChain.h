#pragma once
#include "NAxoneDelay.h"

namespace NMSDK {
// Persist the number of one-tick relays separately from DelayTime. Legacy
// NAxoneDelay and its archived parameter lists are deliberately unchanged.
class RDK_LIB_TYPE NAxoneRelayChain final:public NAxoneDelay {
public:
    UProperty<int,NAxoneRelayChain,ptPubParameter> RelayCount;
    NAxoneRelayChain():RelayCount("RelayCount",this,&NAxoneRelayChain::SetCount){}
    NAxoneRelayChain* New() override {return new NAxoneRelayChain;}
protected:
    bool SetCount(const int& n) {
        if(n<1 || n>1024)return false;
        BuildUnitChain(n);
        return true;
    }
    bool ADefault() override {
        if(!NAxoneDelay::ADefault())return false;
        RelayCount=1;
        return true;
    }
    bool ABuild() override {
        BuildUnitChain(RelayCount.GetData());
        return NAxoneDelay::ABuild();
    }
    bool AReset() override {
        if(UnitLinkCount()!=RelayCount.GetData())BuildUnitChain(RelayCount.GetData());
        return NAxoneDelay::AReset();
    }
    bool ACalculate() override {
        if(UnitLinkCount()!=RelayCount.GetData())
            throw std::runtime_error("NAxoneRelayChain: rebuild after changed settings");
        return NAxoneDelay::ACalculate();
    }
};
}
