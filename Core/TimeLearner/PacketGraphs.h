#pragma once
#include "PacketFit.h"
#include "AxoneArborArchive.h"
#include "AxoneNativeModelBuilder.h"
#include "NPulseSynapseCommon.h"
#include "NPulseLTZone.h"

namespace NMSDK::TimeLearner::PacketGraphs {
struct Line {
    RDK::UEPtr<NAxoneSegment> first;
    RDK::UEPtr<NAxoneDelay> delay1,delay2;
    RDK::UEPtr<NPulseSynapseCommon> contact;
    // All synapses of the branch. The first one is contact.
    std::vector<RDK::UEPtr<NPulseSynapseCommon>> contacts;
    RDK::UEPtr<NPulseMembrane> soma;
};
using Visitor=std::function<void(AxoneArborBindings&,RDK::UEPtr<NAxoneSegment>,
    const std::vector<Line>&,const std::function<void()>&)>;
using Recorder=std::function<void(const QString&,const QJsonObject&)>;
QByteArray Profile(const QString& name);
QJsonObject InitialBranch(const QJsonArray& ticks);
void WithStem(RDK::UEPtr<RDK::UNet> model,const QByteArray& raw,const QJsonObject& request,
              double threshold,const Visitor& visit);
QJsonObject BuildBranch(const QJsonObject& document,ConfiguredNativeTraining config,
    const QJsonObject& proposal,RDK::UEPtr<RDK::UStorage> storage,
    RDK::UEPtr<RDK::UEnvironment> environment,RDK::UEPtr<RDK::UNet> model,
    const Recorder& record={});
}
