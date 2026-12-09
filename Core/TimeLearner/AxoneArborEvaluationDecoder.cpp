#include "AxoneArborEvaluationDecoder.h"
#include <QJsonArray>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace NMSDK::TimeLearner {
namespace {
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
void Keys(const QJsonObject& value,std::initializer_list<const char*> names){
    std::set<QString> expected;for(const auto* name:names)expected.insert(QString::fromLatin1(name));
    Need(value.size()==int(expected.size()),"arbor_eval_decode_fields");
    for(auto at=value.begin();at!=value.end();++at)Need(expected.count(at.key())!=0,"arbor_eval_decode_unknown_field");
}
std::string Text(const QJsonValue& value){
    Need(value.isString(),"arbor_eval_decode_string");const auto s=value.toString();
    Need(!s.isEmpty() && s.size()<=512 && !s.contains(QChar(0)),"arbor_eval_decode_string_extent");
    return s.toStdString();
}
double Number(const QJsonValue& value){
    Need(value.isDouble() && std::isfinite(value.toDouble()),"arbor_eval_decode_finite_number");return value.toDouble();
}
unsigned Integer(const QJsonValue& value,unsigned maximum){
    const double n=Number(value);Need(n>=0. && n<=maximum && std::floor(n)==n,"arbor_eval_decode_integer");return unsigned(n);
}
QJsonObject Object(const QJsonValue& value){Need(value.isObject(),"arbor_eval_decode_object");return value.toObject();}
QJsonArray Array(const QJsonValue& value,unsigned maximum){
    Need(value.isArray(),"arbor_eval_decode_array");const auto a=value.toArray();
    Need(unsigned(a.size())<=maximum,"arbor_eval_decode_array_extent");return a;
}
std::vector<AxoneArborEvaluationTrial> Trials(const QJsonValue& value,unsigned maximum){
    std::vector<AxoneArborEvaluationTrial> out;
    for(const auto& item:Array(value,maximum)){
        const auto row=Object(item);Keys(row,{"sample_id","isi_s","source_ticks","end_tick"});
        AxoneArborEvaluationTrial t;t.sampleId=Text(row["sample_id"]);t.endTick=Integer(row["end_tick"],1000000);
        for(const auto& gap:Array(row["isi_s"],4096))t.isi.push_back(Number(gap));
        for(const auto& tick:Array(row["source_ticks"],4096))t.sourceTicks.push_back(Integer(tick,1000000));
        out.push_back(std::move(t));
    }return out;
}
}
AxoneArborEvaluationConfig DecodeAxoneArborEvaluation(const QJsonObject& r,AxoneArborEvaluationSinks sinks){
    Keys(r,{"kind","schema_version","run_id","frequency_hz","phase","first_ordinal",
        "targets","trials","calibration_foils","test_foil_sample_ids","recipients","freeze","limits"});
    Need(r["kind"]==QJsonValue("axone_arbor_independent_evaluation_request") &&
        Integer(r["schema_version"],1)==1,"arbor_eval_decode_schema");
    AxoneArborEvaluationConfig c;c.runId=Text(r["run_id"]);c.frequency=Integer(r["frequency_hz"],1000000);
    c.firstOrdinal=Integer(r["first_ordinal"],999999);const auto phase=Text(r["phase"]);
    if(phase=="IndependentTest")c.phase=AxoneArborEvaluationPhase::IndependentTest;
    else if(phase=="HistoricalReadout")c.phase=AxoneArborEvaluationPhase::HistoricalReadout;
    else if(phase=="ColdTargetReplay")c.phase=AxoneArborEvaluationPhase::ColdTargetReplay;
    else throw std::invalid_argument("arbor_eval_decode_unknown_phase");
    c.targets=Trials(r["targets"],16);c.trials=Trials(r["trials"],280);c.calibrationFoils=Trials(r["calibration_foils"],63);
    for(const auto& value:Array(r["test_foil_sample_ids"],256))c.testFoilSampleIds.push_back(Text(value));
    for(const auto& value:Array(r["recipients"],16)){
        const auto row=Object(value);Keys(row,{"receiver_id","target_sample_id","model_sha256","threshold","calibration_state"});
        c.recipients.push_back({Text(row["receiver_id"]),Text(row["target_sample_id"]),Text(row["model_sha256"]),
            Number(row["threshold"]),Text(row["calibration_state"])});
    }
    const auto frozen=Object(r["freeze"]);
    Keys(frozen,{"export_manifest_sha256","calibration_report_sha256","tree_sha256","source_model_sha256","bindings_sha256"});
    c.exportManifestSha256=Text(frozen["export_manifest_sha256"]);c.calibrationReportSha256=Text(frozen["calibration_report_sha256"]);
    c.expectedTreeSha256=Text(frozen["tree_sha256"]);c.expectedSourceModelSha256=Text(frozen["source_model_sha256"]);
    c.expectedBindingsSha256=Text(frozen["bindings_sha256"]);
    const auto limits=Object(r["limits"]);Keys(limits,{"maximum_window_scalars","maximum_window_events"});
    c.maximumWindowScalars=Integer(limits["maximum_window_scalars"],16000000);
    c.maximumWindowEvents=Integer(limits["maximum_window_events"],1000000);
    c.onSample=std::move(sinks.onSample);c.declareWindow=std::move(sinks.declareWindow);c.storeWindow=std::move(sinks.storeWindow);
    ProjectAxoneArborEvaluation(c);return c;
}
}
