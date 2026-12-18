#pragma once
#include "../../../Rdk/Deploy/Include/rdk_init.h"
#include "../../../Rdk/Deploy/Include/rdk_cpp_init.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>
#include <string>
#include <functional>
#include <set>

namespace NMSDK::lab {
using namespace RDK;
struct NeuronExperimentDefinition {
    int channel=0;
    std::set<std::string> requested;
};
struct NeuronExperimentResult {
    std::vector<std::string> names;
    std::vector<double> row;
    long long ticks=0;
};
struct NeuronModelAdapter {
    using Matrix=MDMatrix<double>;
    struct Field {
        std::string name;
        const Matrix* matrix=nullptr;
        const double* number=nullptr;
        const int* integer=nullptr;
        int width=1;
        double get(int i) const {
            if(matrix)return i<matrix->GetSize()?(*matrix)(i/matrix->GetCols(),i%matrix->GetCols()):NAN;
            return number?*number:*integer;
        }
    };
    static bool standard(const std::string& port,int depth,const std::string& name){
        if(port=="Output")return depth<=1 || name.find("Channel")!=std::string::npos ||
            name.find("Synapse")!=std::string::npos || name.find("Zone")!=std::string::npos;
        static const std::set<std::string> ports={"SumPotential","OutputPotential","SwitchOffset","Signal",
            "EventCount","GeneratorTrace","Transmitter","Channels","Conductance","PreOutput","SumSynapticInput"};
        return ports.count(port)!=0;
    }
};
struct NeuronObservationPlan {
    std::vector<NeuronModelAdapter::Field> fields;
    std::vector<std::pair<std::string,std::string>> components;
    std::vector<std::pair<std::string,const bool*>> validity;
    void bind(UContainer& item,const std::string& path,int depth,const NeuronExperimentDefinition& def,
              NeuronExperimentResult& out) {
        if(depth>0){
            components.emplace_back(path,item.GetCompClassName());
            if(auto* valid=item.AccessPropertyData<bool>("ConfigurationValid"))
                validity.emplace_back(path,valid);
            for(const auto& prop:item.GetPropertiesList()){
                const auto& port=prop.first;
                std::string key=path+"."+port;
                if(!def.requested.count(key) && !NeuronModelAdapter::standard(port,depth,path))continue;
                NeuronModelAdapter::Field f;
                f.name=key;
                if((f.matrix=item.AccessPropertyData<MDMatrix<double>>(port))){
                    f.width=f.matrix->GetSize();
                    if(f.width<=0)continue;
                }else if(!(f.number=item.AccessPropertyData<double>(port)) &&
                         !(f.integer=item.AccessPropertyData<int>(port)))continue;
                if(out.names.size()+f.width>65536)throw std::runtime_error("Too many signals");
                fields.push_back(f);
                for(int i=0;i<f.width;++i)
                    out.names.push_back(key+(f.width==1?"":"["+std::to_string(i)+"]"));
            }
        }
        for(int i=0;i<item.GetNumComponents();++i){
            auto child=item.GetComponentByIndex(i);
            if(child)bind(*child.Get(),path.empty()?child->GetName():path+"."+child->GetName(),depth+1,def,out);
        }
    }
    void validate() const {
        for(auto& c:validity)if(!*c.second)throw std::runtime_error("ConfigurationValid=false: "+c.first);
    }
};
// Only the private worker owns this channel. All borrowed fields are read
// under the model lock and discarded before rebuilding the project.
class NeuronExperimentSession {
    NeuronExperimentDefinition def;
public:
    NeuronExperimentResult result;
    NeuronObservationPlan plan;
    double hz=0;
    explicit NeuronExperimentSession(NeuronExperimentDefinition input):def(std::move(input)){}
    void reset(){
        result={};plan={};
        if(MEnv_Reset(def.channel,nullptr)!=RDK_SUCCESS)throw std::runtime_error("Reset failed");
        auto model=GetModelLock<UNet>(def.channel);
        if(!model)throw std::runtime_error("No model");
        hz=model->GetTimeStep();
        if(!(hz>0))throw std::runtime_error("Invalid model frequency");
        result.names={"t0","t1"};
        plan.bind(*model.Get(),"",0,def,result);
        plan.validate();
    }
    void step(){
        const double start=MModel_GetDoubleTime(def.channel);
        if(MEnv_Calculate(def.channel,nullptr)!=RDK_SUCCESS)throw std::runtime_error("Calculation failed");
        auto model=GetModelLock<UNet>(def.channel);
        double end=model->GetTime().GetDoubleTime();
        if(!(end>start))throw std::runtime_error("Model clock stopped");
        plan.validate();
        // Some components only size their output on the first calculation.
        if(!result.ticks){
            plan={};result.names.resize(2);
            plan.bind(*model.Get(),"",0,def,result);
            plan.validate();
            if(result.names.size()<=2)throw std::runtime_error("No observable signals in the loaded model");
        }
        auto& row=result.row;
        row.clear();row.reserve(result.names.size());
        row.push_back(start);row.push_back(end);
        for(auto& field:plan.fields)
            for(int i=0;i<field.width;++i)row.push_back(field.get(i));
        ++result.ticks;
    }
};
}
