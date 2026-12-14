#pragma once
#include "AxoneArborIndependentEvaluation.h"

namespace NMSDK::TimeLearner {
struct AxoneArborEvaluationSinks {
    AxoneArborRecognitionCapture::Sink onSample;
    std::function<void(const std::string&,unsigned,
        const std::vector<AxoneArborRecognitionRecipient>&)> declareWindow;
    std::function<std::string(const std::string&,unsigned,
        const AxoneArborRecognitionResult&)> storeWindow;
};
// Pure strict decoder. No model creation, fingerprint capture, file reads,
// Reset, Calculate or threshold changes. The scientific case runner must bind
// this request to its admitted source panel/corpus and actual frozen export/Cal
// records BEFORE constructing the physical IndependentEvaluation component.
// A syntactically valid freeze hash is not a verified archive or admission.
RDK_LIB_TYPE AxoneArborEvaluationConfig DecodeAxoneArborEvaluation(
    const QJsonObject& request,AxoneArborEvaluationSinks sinks);
}
