#pragma once
#include "NativeProbe.h"
#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>

namespace NMSDK::TimeLearner {
// Value-semantic history of callbacks. Common fixed-width traces retain only
// time/stimulus/potentials per frame; revisions and sparse events are shared.
// A caller requesting mutable frame references receives a detached rich copy.
// No sample, event, invalid revision or variable-width diagnostic is discarded.
class NativeCompositeSamples {
    struct Frame {double time,stimulus;};
    struct Data {
        std::vector<Frame> frames;
        std::vector<double> potentials;
        std::size_t width=0,reserved=0;
        std::vector<std::size_t> offsets,revisionIndices;
        std::vector<std::string> revisions;
        std::map<std::size_t,std::vector<StimulusObservation>> events;
        std::optional<std::vector<NativeProbeSample>> rich;
        std::size_t Size() const {return rich?rich->size():frames.size();}
        NativeProbeSample Value(std::size_t i) const {
            if(rich)return rich->at(i);
            const auto& f=frames.at(i);NativeProbeSample sample;sample.time=f.time;sample.stimulus=f.stimulus;
            const auto first=offsets.empty()?i*width:offsets.at(i);
            const auto last=offsets.empty()?first+width:offsets.at(i+1);
            sample.potentials.assign(potentials.begin()+first,potentials.begin()+last);
            sample.effectiveModelRevision=revisions.at(revisionIndices.empty()?0:revisionIndices.at(i));
            const auto found=events.find(i);if(found!=events.end())sample.newStimuli=found->second;
            return sample;
        }
    };
    std::shared_ptr<Data> data;
    Data& Writable() {
        if(!data)data=std::make_shared<Data>();
        else if(data.use_count() != 1)data=std::make_shared<Data>(*data);
        return *data;
    }
    std::vector<NativeProbeSample>& Rich() {
        auto& d=Writable();
        if(!d.rich) {
            std::vector<NativeProbeSample> values;values.reserve(d.frames.size());
            for(std::size_t i=0;i<d.frames.size();++i)values.push_back(d.Value(i));
            d=Data{};d.rich=std::move(values);
        }
        return *d.rich;
    }
public:
    using value_type=NativeProbeSample;
    class const_iterator {
        const NativeCompositeSamples* owner=nullptr;std::size_t index=0;
    public:
        using iterator_category=std::input_iterator_tag;
        using value_type=NativeProbeSample;using difference_type=std::ptrdiff_t;
        using reference=NativeProbeSample;using pointer=void;
        const_iterator()=default;
        const_iterator(const NativeCompositeSamples* owner,std::size_t index):owner(owner),index(index){}
        NativeProbeSample operator*() const {return owner->Value(index);}
        const_iterator& operator++(){++index;return *this;}
        const_iterator operator++(int){auto old=*this;++*this;return old;}
        bool operator==(const const_iterator&) const=default;
    };
    NativeCompositeSamples()=default;
    NativeCompositeSamples(std::initializer_list<NativeProbeSample> values){for(const auto& v:values)push_back(v);}
    std::size_t size() const {return data?data->Size():0;}
    bool empty() const {return !size();}
    double TimeAt(std::size_t i) const {
        if(!data)throw std::out_of_range("native_composite_sample_index");
        return data->rich?data->rich->at(i).time:data->frames.at(i).time;
    }
    void clear(){data.reset();}
    NativeProbeSample Value(std::size_t i) const {
        if(!data)throw std::out_of_range("native_composite_sample_index");return data->Value(i);
    }
    NativeProbeSample operator[](std::size_t i) const {return Value(i);}
    NativeProbeSample at(std::size_t i) const {return Value(i);}
    NativeProbeSample front() const {return Value(0);}
    NativeProbeSample back() const {return Value(size()-1);}
    NativeProbeSample& operator[](std::size_t i){return Rich().at(i);}
    NativeProbeSample& at(std::size_t i){return Rich().at(i);}
    NativeProbeSample& front(){return Rich().front();}
    NativeProbeSample& back(){return Rich().back();}
    const_iterator begin() const {return {this,0};}
    const_iterator end() const {return {this,size()};}
    auto begin(){return Rich().begin();}
    auto end(){return Rich().end();}
    void pop_back(){Rich().pop_back();}
    void resize(std::size_t n){Rich().resize(n);}
    void reserve(std::size_t n) {
        auto& d=Writable();if(d.rich){d.rich->reserve(n);return;}
        d.reserved=n;d.frames.reserve(n);if(d.width)d.potentials.reserve(n*d.width);
    }
    void push_back(const NativeProbeSample& sample) {
        auto& d=Writable();if(d.rich){d.rich->push_back(sample);return;}
        const auto i=d.frames.size();const auto width=sample.potentials.size();
        if(!i){d.width=width;if(d.reserved && width)d.potentials.reserve(d.reserved*width);}
        if(d.offsets.empty() && width!=d.width) {
            d.offsets.reserve(i+2);for(std::size_t n=0;n<=i;++n)d.offsets.push_back(n*d.width);
        }
        d.frames.push_back({sample.time,sample.stimulus});
        d.potentials.insert(d.potentials.end(),sample.potentials.begin(),sample.potentials.end());
        if(!d.offsets.empty())d.offsets.push_back(d.potentials.size());
        auto found=std::find(d.revisions.begin(),d.revisions.end(),sample.effectiveModelRevision);
        if(found==d.revisions.end()){d.revisions.push_back(sample.effectiveModelRevision);found=d.revisions.end()-1;}
        const auto revision=std::size_t(found-d.revisions.begin());
        if(d.revisionIndices.empty() && revision)d.revisionIndices.assign(i,0);
        if(!d.revisionIndices.empty() || revision)d.revisionIndices.push_back(revision);
        if(!sample.newStimuli.empty())d.events.emplace(i,sample.newStimuli);
    }
    void AddStimulus(std::size_t i,StimulusObservation event) {
        if(i>=size())throw std::out_of_range("native_composite_event_index");
        auto& d=Writable();if(d.rich)d.rich->at(i).newStimuli.push_back(std::move(event));
        else d.events[i].push_back(std::move(event));
    }
    template<class Sink> void ForEachStimulus(Sink sink) const {
        if(!data)return;
        if(data->rich) {
            for(std::size_t i=0;i<data->rich->size();++i)for(const auto& e:data->rich->at(i).newStimuli)sink(i,e);
        } else for(const auto& [i,events]:data->events)for(const auto& e:events)sink(i,e);
    }
    bool SharesStorageWith(const NativeCompositeSamples& other) const {return data && data==other.data;}
    std::size_t StorageBytes() const {
        if(!data)return 0;const auto& d=*data;
        std::size_t bytes=sizeof(Data)+d.frames.capacity()*sizeof(Frame)+d.potentials.capacity()*sizeof(double)+
            (d.offsets.capacity()+d.revisionIndices.capacity())*sizeof(std::size_t)+d.revisions.capacity()*sizeof(std::string);
        for(const auto& r:d.revisions)bytes+=r.capacity()+1;
        for(const auto& [i,events]:d.events){bytes+=sizeof(i)+sizeof(events)+events.capacity()*sizeof(StimulusObservation);
            for(const auto& e:events)bytes+=e.id.capacity()+1;}
        if(d.rich){bytes+=d.rich->capacity()*sizeof(NativeProbeSample);for(const auto& s:*d.rich){
            bytes+=s.effectiveModelRevision.capacity()+1+s.potentials.capacity()*sizeof(double)+s.newStimuli.capacity()*sizeof(StimulusObservation);
            for(const auto& e:s.newStimuli)bytes+=e.id.capacity()+1;}}
        return bytes;
    }
};
}
