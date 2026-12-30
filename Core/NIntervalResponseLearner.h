#pragma once
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace NMSDK {
// One temporal output of a class. A row is a population of separate
// output cells, one per ordered sensory contact. No observed tick is used
// as an address. At inference only the frozen path table is required.
class NIntervalResponseLearner {
public:
    using Row=std::vector<int>;
    static constexpr int limit=641, bound=32, maxRounds=32;
    explicit NIntervalResponseLearner(int contacts): width_(contacts) {
        if (contacts<2 || contacts>641) throw std::invalid_argument("contact count");
        row_.assign(width_,1);
    }
    const Row& Paths() const { return row_; }
    int Rounds() const { return rounds_; }
    bool Done() const { return status_==1; }
    bool Rejected() const { return status_==-1; }

    // One batch of demonstrations for the next event. Supply the actual
    // discharges, relative to the teaching trigger, in contact order.
    int Observe(const Row& contacts,const Row& desired,const Row& observed) {
        if (status_) throw std::logic_error("finished row");
        if (contacts.size()<2 || contacts.size()!=desired.size() || observed.size()!=contacts.size())
            throw std::invalid_argument("batch");
        int prev=-1;
        Row errors;
        for (std::size_t i=0;i<contacts.size();++i) {
            if (contacts[i]<=prev || contacts[i]>=width_ || desired[i]<0 || desired[i]>=1600 ||
                observed[i]<-1 || observed[i]>=1600) throw std::invalid_argument("event");
            prev=contacts[i];
            errors.push_back(desired[i]-observed[i]);
        }
        ++rounds_;
        if (std::find(observed.begin(),observed.end(),-1)!=observed.end()) return status_=-1;
        if (std::all_of(errors.begin(),errors.end(),[](int v){return v==0;})) return status_=1;
        if (rounds_>=maxRounds) return status_=-1;
        // Adapt spacing by one link per adjacent contact, then translate
        // the entire row when the end errors agree. The rule only represents
        // integer affine gradients. Intermediate contacts are checked too.
        int direction=(errors.back()>errors.front())-(errors.back()<errors.front());
        int shift=direction?0:std::clamp(errors.front(),-bound,bound);
        Row next=row_;
        int change=shift;
        for (int& length:next) {
            length+=change;
            if (length<1 || length>limit) return status_=-1;
            change+=direction;
        }
        if (next==row_) return status_=-1;
        row_.swap(next);
        return 0;
    }
private:
    int width_,rounds_=0,status_=0;
    Row row_;
};
} // namespace NMSDK
