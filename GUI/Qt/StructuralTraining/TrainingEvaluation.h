#pragma once
#include "TrainingUi.h"
#include <algorithm>
#include <map>

namespace NMSDK::structural::ui
{
inline QStringList decisionRules()
{
    return {trText("Все сработавшие классы","All active classes"),
            trText("Первый импульс","First spike"),trText("Больше импульсов","Most spikes"),
            trText("Максимум потенциала","Peak potential")};
}

struct TestEvaluation
{
    struct Row {
        int expected, predicted;
        bool counted;
    };
    bool single=false;
    Rule rule=Rule::Native;
    int correct=0, total=0, silent=0, ambiguous=0;
    std::vector<Row> rows;

    QString name() const {
        return single?trText("Наличие импульса","Spike detected"):decisionRules().at(int(rule));
    }
    QString score() const {
        return total?QString("%1/%2 (%3%)").arg(correct).arg(total).arg(num(100.*correct/total,3)):QStringLiteral("—");
    }
    QString summary() const {
        return trText("Тест • последний ответ каждого ID • %1 • верно %2",
                      "Test • latest response per ID • %1 • correct %2").arg(name(),score());
    }
};

// Keep all presentations in the journal. Only the last test presentation of
// each ID contributes to the matrix, the run comparison and the exported score.
inline TestEvaluation evaluateTest(const ExperimentResult& data,Rule requested)
{
    TestEvaluation result;
    result.single=data.prototypeIds.size()<=1 && data.labels.size()<=1;
    result.rule=result.single?Rule::Native:requested;
    const int n=int(data.labels.size());
    std::map<std::string,int> latest;
    for(int i=0;i<int(data.responses.size());++i){
        const auto& pattern=data.responses[i].pattern;
        if(pattern.split==Split::Test) latest[pattern.id]=i;
    }
    result.rows.reserve(data.responses.size());
    for(int i=0;i<int(data.responses.size());++i){
        const auto& response=data.responses[i];
        const auto& pattern=response.pattern;
        const auto winners=response.decision(result.rule);
        const auto label=std::find(data.labels.begin(),data.labels.end(),pattern.label);
        const bool background=pattern.role==Role::Distractor;
        // For a network with n outputs, row n is background and column n is silence.
        int expected=result.single?int(background || (n && label==data.labels.end())):
            background?n:int(label-data.labels.begin());
        int predicted=result.single?int(winners.empty()):winners.empty()?n:winners.size()>1?n+1:winners.front();
        const bool counted=pattern.split==Split::Test && latest.at(pattern.id)==i;
        result.rows.push_back({expected,predicted,counted});
        if(!counted)continue;
        ++result.total;
        result.correct+=expected==predicted;
        result.silent+=winners.empty();
        result.ambiguous+=winners.size()>1;
    }
    return result;
}
}
