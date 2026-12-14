// Included in AxoneArborTrainingBinding.cpp, inside NMSDK::TimeLearner.
// No public constructor, callback or hash can manufacture this admission.
struct AxoneFeedbackCohortState {
    struct Row {
        AxoneArborTrainingFeedbackSpec spec;
        AxoneNativeProbeBindings physical;
        UEPtr<NNeuronAxoneTimeLearner> controller;
        AxoneLocalFeedbackBindings feedback;
        UIPropertyOutput* origin=nullptr;
        std::vector<std::unique_ptr<NmsdkTools::ModelRevisionObserver>> routeObservers;
        std::vector<QString> routeRevisions;
        NmsdkTools::ModelRevisionObserver teacherObserver;
        QString teacherRawRevision;
        QJsonObject teacherNormalized;
        NmsdkTools::ModelRevisionObserver controllerObserver;
        QString controllerRevision;
        explicit Row(const AxoneNativeProbeBindings& value):physical(value){}
    };
    bool valid=false;
    UEPtr<UNet> network;
    UModuleIdentityObservation ownerIdentity;
    unsigned frequency=0;
    std::vector<NameT> order;
    struct Participant {UEPtr<UContainer> node;UModuleIdentityObservation identity;std::vector<NameT> children;UContainer* receivingRoot=nullptr;};
    std::vector<Participant> identities;
    std::vector<std::unique_ptr<Row>> rows;
    void WatchAll(UContainer* node,UContainer* receivingRoot=nullptr){
        if(dynamic_cast<NPulseNeuron*>(node)&&node->GetOwner()==network)receivingRoot=node;
        Participant value;value.node=node;value.identity=node->ObserveIdentity();value.receivingRoot=receivingRoot;
        node->GetComponentsList(value.children);identities.push_back(std::move(value));
        for(int i=0;i<node->GetNumComponents();++i)WatchAll(node->GetComponentByIndex(i).Get(),receivingRoot);
    }
    void RefreshValidatedBank(UContainer* receiver){
        Need(valid&&ownerIdentity.IsCurrent(),"arbor_feedback_private_bank_owner_changed");
        bool root=false;
        for(const auto& item:identities){
            if(item.node.Get()==receiver){Need(item.identity.IsCurrent(),"arbor_feedback_private_receiver_replaced");root=true;}
            else if(item.receivingRoot!=receiver)Need(item.identity.IsCurrent(),"arbor_feedback_unowned_identity_changed");
        }
        Need(root,"arbor_feedback_private_receiver_not_watched");
        // UEPtr supports copy construction but not move assignment by remove_if.
        std::vector<Participant> retained;
        retained.reserve(identities.size());
        for(const auto& item:identities)
            if(item.receivingRoot!=receiver)retained.push_back(item);
        identities.swap(retained);
        retained.clear();
        WatchAll(receiver,receiver);Check();
    }
    static bool SamePhysical(const AxoneNativeProbeBindings& a,const AxoneNativeProbeBindings& b){
        if(a.network.Get()!=b.network.Get()||a.dataset.Get()!=b.dataset.Get()||a.tree.Get()!=b.tree.Get()||
            a.receiver.Get()!=b.receiver.Get()||a.paths.size()!=b.paths.size())return false;
        for(std::size_t i=0;i<a.paths.size();++i){const auto& x=a.paths[i];const auto& y=b.paths[i];
            if(x.id!=y.id||x.port!=y.port||x.membranePath!=y.membranePath||x.somaPath!=y.somaPath)return false;}
        return true;
    }
    static QJsonObject NormalizeTeacher(const QJsonObject& identity){
        Need(identity["valid"].toBool(),"arbor_feedback_invalid_teacher_identity");auto model=identity["model"].toObject();
        auto nodes=model["nodes"].toArray();unsigned found=0;
        for(int i=0;i<nodes.size();++i){auto node=nodes[i].toObject();if(node["path"]!=QJsonValue("$.Generator1"))continue;
            auto parameters=node["parameters"].toObject();parameters.remove("Frequency");parameters.remove("Delay");
            node["parameters"]=parameters;nodes[i]=node;++found;}
        Need(found==1,"arbor_feedback_teacher_generator_identity");model["nodes"]=nodes;return model;
    }
    void Capture(){
        Need(network&&network->GetEnvironment()&&network->GetEnvironment()->GetModel()==network,"arbor_feedback_original_root_required");
        ownerIdentity=network->ObserveIdentity();frequency=network->GetTimeStep();network->GetComponentsList(order);WatchAll(network.Get());
        for(auto& row:rows){
            row->controllerRevision=row->controllerObserver.Read(row->controller.Get(),{},true);
            Need(!row->controllerRevision.isEmpty(),"arbor_feedback_invalid_controller_identity");
            for(const auto& route:row->feedback.routes){
                auto observer=std::make_unique<NmsdkTools::ModelRevisionObserver>();const auto revision=observer->Read(route.Get(),{{row->origin,"feedback_origin"}},true);
                Need(!revision.isEmpty(),"arbor_feedback_invalid_route_identity");row->routeRevisions.push_back(revision);row->routeObservers.push_back(std::move(observer));}
            if(row->feedback.teacherDataset){
                row->teacherNormalized=NormalizeTeacher(NmsdkTools::IdentifyModel(row->feedback.teacherDataset.Get()));
                row->teacherRawRevision=row->teacherObserver.Read(row->feedback.teacherDataset.Get(),{},true);
                Need(!row->teacherRawRevision.isEmpty(),"arbor_feedback_invalid_initial_teacher_revision");}
        }
        valid=true;try{Check();}catch(...){valid=false;throw;}
    }
    void Check(){try{CheckPhysical();}catch(...){valid=false;throw;}}
    void CheckPhysical(){
        Need(valid&&ownerIdentity.IsCurrent(),"arbor_feedback_roster_expired_or_owner_replaced");
        Need(network->GetEnvironment()&&network->GetEnvironment()->GetModel()==network&&network->GetTimeStep()==frequency,"arbor_feedback_root_context_changed");
        for(const auto& watched:identities)Need(watched.identity.IsCurrent(),"arbor_feedback_roster_object_replaced");
        for(const auto& watched:identities){std::vector<NameT> children;watched.node->GetComponentsList(children);
            Need(children==watched.children,"arbor_feedback_nested_membership_or_order_changed");}
        for(const auto& watched:identities){Need(watched.node->IsReady()&&watched.node->IsInit()&&watched.node->GetTimeStep()==frequency,
                "arbor_feedback_roster_readiness_or_clock_changed");
            if(watched.node.Get()!=network.Get())RequireNativeCalculationScheduleNode(*watched.node);}
        std::vector<NameT> actual;network->GetComponentsList(actual);Need(actual==order,"arbor_feedback_root_membership_or_order_changed");
        for(auto& row:rows){
            Need(row->controller->GetOwner()==network&&row->controller->ControllerVersion.GetData()==3&&
                row->controllerObserver.Read(row->controller.Get(),{},false)==row->controllerRevision,"arbor_feedback_controller_configuration_changed");
            Need(row->routeObservers.size()==row->feedback.routes.size(),"arbor_feedback_route_inventory");
            for(std::size_t i=0;i<row->feedback.routes.size();++i){const auto route=row->feedback.routes[i];const auto sources=route->Input.GetDataSources();
                Need(route->GetOwner()==network&&sources.size()==1&&sources[0]==row->origin&&!route->Input.UsesExternalDataSource()&&
                    route->DelayTime.GetData()==row->spec.delaySeconds[i]&&row->routeObservers[i]->Read(route.Get(),{{row->origin,"feedback_origin"}},false)==row->routeRevisions[i],
                    "arbor_feedback_route_changed_or_rebound");}
            if(row->feedback.teacherDataset){
                const auto data=row->feedback.teacherDataset;const auto generator=data->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
                Need(generator&&row->origin==&generator->Output&&data->NumFeatures.GetData()==1&&data->NumSamples.GetData()==1&&
                    data->MaxSpikesPerFeature.GetData()==1&&data->Iteration.GetData()==0&&data->MatrixData.GetRows()==1&&data->MatrixData.GetCols()==1&&
                    data->MatrixData(0,0)==row->spec.teacherFirstIsi&&data->StateGeneration.GetData()==2&&!data->LoopSamples.GetData()&&
                    !data->AdvanceSampleAfterBurst.GetData()&&data->Delay.GetData()>double(row->spec.endTick+2)/frequency&&
                    generator->Amplitude.GetData()==1.&&generator->Delay.GetData()==0.&&generator->PulseLength.GetData()>=1./frequency&&
                    generator->FrequencyDeviation.GetData()==0.&&!generator->UseTransitSignal.GetData()&&!generator->UsePatternOutput.GetData(),
                    "arbor_feedback_teacher_controls_changed");
                const double expected=!data->ResetDelay.GetData()&&data->GetOneShotEndTime(0)>0.?1./generator->PulseLength.GetData():0.;
                Need(generator->Frequency.GetData()==expected,"arbor_feedback_teacher_one_shot_control_changed");
                const auto raw=row->teacherObserver.Read(data.Get(),{},false);Need(!raw.isEmpty(),"arbor_feedback_invalid_teacher_revision");
                if(raw!=row->teacherRawRevision){Need(NormalizeTeacher(NmsdkTools::IdentifyModel(data.Get()))==row->teacherNormalized,"arbor_feedback_teacher_profile_changed");row->teacherRawRevision=raw;}
            }else Need(row->origin==&row->physical.receiver->Output,"arbor_feedback_selected_receiver_origin_changed");
        }
    }
};
struct AxoneLocalFeedbackCohortAdmission::Impl {
    std::weak_ptr<AxoneFeedbackCohortState> state;
    std::size_t selected=0;
    Impl(const std::shared_ptr<AxoneFeedbackCohortState>& value,std::size_t index):state(value),selected(index){}
    std::shared_ptr<AxoneFeedbackCohortState> Current()const{
        const auto value=state.lock();Need(value&&selected<value->rows.size(),"arbor_feedback_owner_no_longer_exists");value->Check();return value;
    }
};
AxoneLocalFeedbackCohortAdmission::AxoneLocalFeedbackCohortAdmission(std::unique_ptr<Impl> value):implementation(std::move(value)){}
AxoneLocalFeedbackCohortAdmission::~AxoneLocalFeedbackCohortAdmission()=default;
void AxoneLocalFeedbackCohortAdmission::CheckController(const UContainer* controller)const{
    const auto state=implementation->Current();Need(state->rows[implementation->selected]->controller.Get()==controller,"arbor_feedback_admission_for_another_controller");
}
void AxoneLocalFeedbackCohortAdmission::Check(const AxoneNativeProbeBindings& physical,const AxoneLocalFeedbackBindings& feedback)const{
    const auto state=implementation->Current();const auto& expected=*state->rows[implementation->selected];
    Need(AxoneFeedbackCohortState::SamePhysical(physical,expected.physical)&&feedback.teacherDataset.Get()==expected.feedback.teacherDataset.Get()&&
        feedback.routes.size()==expected.feedback.routes.size()&&feedback.retainedReceivers.size()==expected.feedback.retainedReceivers.size(),"arbor_feedback_admission_different_bindings");
    for(std::size_t i=0;i<feedback.routes.size();++i)Need(feedback.routes[i].Get()==expected.feedback.routes[i].Get(),"arbor_feedback_admission_different_route");
    for(std::size_t i=0;i<feedback.retainedReceivers.size();++i)
        Need(AxoneFeedbackCohortState::SamePhysical(feedback.retainedReceivers[i],expected.feedback.retainedReceivers[i]),"arbor_feedback_admission_different_retained_receiver");
}
