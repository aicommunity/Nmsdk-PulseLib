// Standalone C++17 test of the refined training on one temporal pattern.
// The network is replaced by the equations of the 25 pF receiver at 20 kHz.
// Expected structures and thresholds come from the independent program
// described in report R3 (structures of the tables final.csv and axonF.csv).
#include "../Core/TimeLearner/PacketRefined.h"
#include <iostream>
using namespace NMSDK::TimeLearner::ShortPacket;
namespace N=Refined;
using Limits::Label;

static void require(bool ok,const std::string& label) {
    if(!ok)throw std::runtime_error(label);
}
struct Peaks { double early=0,late=0,tail=0; };

// One soma section per dendrite, the output is their mean.
struct Receiver {
    N::Kind kind;
    N::Structure s;
    double gain;              // 0: branches without the common segment
    Peaks present(const Packet& input) const {
        auto starts=input;
        if(kind==N::Kind::Axon && gain!=0) {
            Axon common;
            common.gain=gain;
            starts=stem(input,common).rise;
        }
        const int dendrites=kind==N::Kind::Common ? 1 : 4;
        std::vector<double> sum(DevelopmentSamples);
        for(int d=0;d<dendrites;++d) {
            const int length=kind==N::Kind::Axon ? s.section : s.place[d];
            const int delay=kind==N::Kind::Axon ? s.place[d]+40 : 0;
            std::vector<double> v(length+1),load(length+1);
            if(kind==N::Kind::Axon)load[length]=s.synapses[d];
            else for(int i=0;i<4;++i)if(kind==N::Kind::Common || i==d)load[s.place[i]]+=s.synapses[i];
            double transmitter=0;
            for(int k=0;k<DevelopmentSamples;++k) {
                bool pulse=false;
                for(int t:starts)pulse|=t+delay<=k && k<t+delay+20;
                transmitter+=(pulse-transmitter)/20.;
                double upper=0;
                for(int j=length;j>=0;--j) {
                    const double z=load[j]*transmitter*(1e7/86e6);
                    v[j]+=.2*(1+z)*(upper+z-(1+z)*v[j]);
                    upper=v[j];
                }
                sum[k]+=upper/dendrites;
            }
        }
        Peaks p;
        for(int k=0;k<DevelopmentSamples;++k) {
            double& peak=k<input[3] ? p.early : k<=input[3]+Limits::ResponseWindow ? p.late : p.tail;
            peak=std::max(peak,sum[k]);
        }
        return p;
    }
};

struct Case {
    const char* name;
    N::Kind kind;
    int second,third,transfers,trim;
    double gain;
    N::Numbers start;          // axon: lengths after the arrival alignment
    std::vector<std::pair<Packet,Label>> calibration;
    N::Numbers place,synapses;
    int passes,presentations,variants,rows;
    double threshold;
};

static void train(const Case& c) {
    const Packet goal{20,c.second,c.third,520};
    auto panel=N::hardPanel(goal).rows;
    int passes=0,shown=0;
    N::Trainer trainer;
    trainer.kind=c.kind;
    trainer.settings.scheme=c.kind==N::Kind::Common ? N::Common : c.kind==N::Kind::Independent ? N::Independent : N::Previous;
    trainer.settings.hardPanel=true;
    trainer.settings.transfers=c.transfers;
    trainer.settings.trim=c.trim;
    trainer.settings.gain=c.kind==N::Kind::Axon && c.gain<2 ? c.gain : 0;
    trainer.settings.validate(c.kind==N::Kind::Axon);
    auto measure=[&](const N::Structure& s) {
        N::Pass pass;
        pass.structure=s;
        const Receiver receiver{c.kind,s,c.gain};
        for(const auto& row:panel) {
            const auto x=receiver.present(row.ticks);
            pass.add(pass.bounds.positives+pass.bounds.negatives,
                {row.ticks[3]-row.ticks[0],row.ticks[3]-row.ticks[1],row.ticks[3]-row.ticks[2]},row.expected,
                x.early,row.expected==Label::Negative ? std::max(x.late,x.tail) : x.late);
            ++shown;
        }
        return pass;
    };
    trainer.measure=[&](const N::Structure& s,const char*){++passes;return measure(s);};
    trainer.scan=[&](const N::Pass& pass) {
        std::vector<Packet> training;
        for(const auto& row:panel)training.push_back(row.ticks);
        const Receiver receiver{c.kind,pass.structure,c.gain};
        double peak=pass.bounds.low;
        Packet strongest{};
        for(const auto& row:N::closePairs(goal,training)) {
            const auto x=receiver.present(row);
            const double value=std::max({x.early,x.late,x.tail});
            if(value>peak){peak=value;strongest=row;}
            ++shown;
        }
        if(!strongest[0])return false;
        panel.push_back({strongest,Label::Negative});
        return true;
    };
    const auto result=c.kind==N::Kind::Axon ? trainer.axon(c.start) : trainer.dendrites(N::sections(panel));
    const auto& s=result.best.structure;
    const std::string name=c.name;
    require(s.place==c.place && s.synapses==c.synapses,name+": structure");
    require(passes==c.passes && shown==c.presentations && result.variants==c.variants &&
            int(panel.size())==c.rows,name+": search");
    for(const auto& [ticks,expected]:c.calibration)panel.push_back({ticks,expected});
    require(std::abs(measure(s).bounds.threshold()-c.threshold)<1e-12,name+": threshold");
    std::cout<<"PASS "<<name<<'\n';
}

// Schemes with the lengths taken from the measured arrivals. The joint scheme
// repeats the search for every section it tries, from the same panel.
struct AlignedCase {
    const char* name;
    int second,third,tolerance;
    bool direct,joint;
    N::Numbers place;
    int section,trials,passes,presentations,rows;
    double threshold;
};
static void train(const AlignedCase& c) {
    const Packet goal{20,c.second,c.third,520};
    N::Settings options;
    options.hardPanel=true;options.transfers=30;options.trim=4;
    options.direct=c.direct;options.section=c.joint;options.tolerance=c.tolerance;
    options.gain=c.direct ? 0 : 1.4;
    options.validate(true);
    const N::Range range{options.accept(),options.reject()};
    const auto origin=N::hardPanel(goal,range).rows;
    int passes=0,shown=0;
    // The branches compensate for the mean measured intervals.
    N::Numbers lengths{40,40,40,40};
    std::array<double,3> sum{};
    int accepted=0;
    for(const auto& row:origin)if(row.expected==Label::Positive) {
        Axon common;common.gain=options.gain;
        const auto starts=c.direct ? row.ticks : stem(row.ticks,common).rise;
        for(int i=0;i<3;++i)sum[i]+=starts[3]-starts[i];
        ++accepted;
    }
    for(int i=0;i<3;++i)lengths[i]+=int(std::round(sum[i]/accepted));
    struct Trial { N::Trainer::Result result; std::vector<Limits::Example> panel; };
    std::map<int,Trial> trials;
    const auto fit=[&](int section) {
        auto panel=origin;
        shown+=int(origin.size());        // the arrivals are measured anew in the reference
        N::Trainer trainer;
        trainer.kind=N::Kind::Axon;trainer.settings=options;
        trainer.measure=[&](const N::Structure& s,const char*) {
            N::Pass pass;pass.structure=s;++passes;
            const Receiver receiver{N::Kind::Axon,s,options.gain};
            for(const auto& row:panel) {
                const auto x=receiver.present(row.ticks);
                pass.add(pass.bounds.positives+pass.bounds.negatives,
                    {row.ticks[3]-row.ticks[0],row.ticks[3]-row.ticks[1],row.ticks[3]-row.ticks[2]},row.expected,
                    x.early,row.expected==Label::Negative ? std::max(x.late,x.tail) : x.late);
                ++shown;
            }
            return pass;
        };
        trainer.scan=[&](const N::Pass& pass) {
            std::vector<Packet> training;
            for(const auto& row:panel)training.push_back(row.ticks);
            const Receiver receiver{N::Kind::Axon,pass.structure,options.gain};
            double peak=pass.bounds.low;
            Packet strongest{};
            for(const auto& row:N::closePairs(goal,training,range)) {
                const auto x=receiver.present(row);
                const double value=std::max({x.early,x.late,x.tail});
                if(value>peak){peak=value;strongest=row;}
                ++shown;
            }
            if(!strongest[0])return false;
            panel.push_back({strongest,Label::Negative});
            return true;
        };
        const auto result=trainer.axon(lengths,section);
        trials[section]={result,panel};
        return result.best.margin();
    };
    int section=1;
    if(c.joint)section=N::Widths[N::chooseWidth(options.accept(),[&](int i){return fit(N::Widths[i].section);})].section;
    else fit(1);
    const auto& best=trials.at(section);
    const std::string name=c.name;
    require(section==c.section && best.result.best.structure.place==c.place &&
            best.result.best.structure.section==c.section,name+": structure");
    require(int(trials.size())==c.trials && passes==c.passes && shown==c.presentations &&
            int(best.panel.size())==c.rows,name+": search");
    require(std::abs(best.result.best.bounds.threshold()-c.threshold)<1e-12,name+": threshold");
    std::cout<<"PASS "<<name<<'\n';
}

static void settings() {
    N::Settings s;
    require(!s.active(),"default is off");
    auto refused=[](N::Settings x,bool axon) {
        try{x.validate(axon);}catch(const std::exception&){return true;}
        return false;
    };
    s.scheme=N::Independent;
    require(s.active() && !refused(s,false) && refused(s,true),"scheme belongs to dendrites");
    s=N::Settings{};s.trim=4;s.gain=1.6;
    require(!refused(s,true) && refused(s,false),"lengths and gain belong to the axon");
    s.gain=2.5;require(refused(s,true),"gain range");
    s.gain=0;s.transfers=65;require(refused(s,true),"transfer range");
    s.transfers=0;s.trim=-1;require(refused(s,true),"trim range");
    s=N::Settings{};s.hardPanel=true;s.direct=true;s.tolerance=5;
    require(!refused(s,true) && refused(s,false) && s.reject()==15,"branches from the input belong to the axon");
    s.gain=1.6;require(refused(s,true),"no gain without the common segment");
    s.direct=false;s.section=true;s.gain=1.4;require(!refused(s,true) && refused(s,false),"joint scheme");
    s.gain=1.3;require(refused(s,true),"least gain");
    s.gain=0;s.hardPanel=false;require(refused(s,true),"joint scheme needs the hard panel");
    s.hardPanel=true;
    for(int bad:{-1,4,21}){s.tolerance=bad;require(refused(s,true),"tolerance range");}
    std::cout<<"PASS settings\n";
}
static void rules() {
    const int last[]={1,28,74,130};
    for(int n=1;n<=4;++n) {
        require(N::normalizedCount(last[n-1])==n,"last section of the count");
        if(n<4)require(N::normalizedCount(last[n-1]+1)==n+1,"next count");
    }
    // The table of widths follows from the equations of the receiver.
    for(const auto& item:N::Widths) {
        const int n=item.section;
        std::vector<double> v(n+1),h(1200);
        double transmitter=0;
        for(int k=0;k<1200;++k) {
            transmitter+=((k>=20 && k<40)-transmitter)/20.;
            double upper=0;
            for(int j=n;j>=0;--j) {
                const double z=j==n ? N::normalizedCount(n)*transmitter*(1e7/86e6) : 0;
                v[j]+=.2*(1+z)*(upper+z-(1+z)*v[j]);
                upper=v[j];
            }
            h[k]=v[0];
        }
        const int i=int(std::max_element(h.begin(),h.end())-h.begin());
        require(std::abs(std::sqrt(h[i]/(2*h[i]-h[i-1]-h[i+1]))-item.ticks)<1e-3,"width of section "+std::to_string(n));
    }
    // The first section tried for the tolerances of 0.25, 0.5, 0.75 and 1 ms.
    const std::vector<std::pair<int,int>> first{{5,1},{10,3},{15,10},{20,25}};
    for(const auto& [accept,section]:first)
        require(N::Widths[N::initialWidth(accept)].section==section,"first section");
    // Every admissible target has a panel with both classes, without repeats.
    int targets=0;
    for(int x=60;x<=440;x+=5)for(int y=x+40;y<=480;y+=5) {
        const Packet goal{20,x,y,520};
        const auto panel=N::hardPanel(goal);
        int positive=0;
        for(size_t i=0;i<panel.rows.size();++i) {
            const auto& row=panel.rows[i];
            require(label(goal,row.ticks,Limits::Rule::Tolerant)==row.expected,"label");
            positive+=row.expected==Label::Positive;
            for(size_t j=0;j<i;++j)require(row.ticks!=panel.rows[j].ticks,"repeat");
        }
        require(panel.rows.size()<=17 && positive && positive<int(panel.rows.size()),"classes");
        ++targets;
    }
    // Contrast on the second pulse only: away from the distractor first.
    N::Pass pass;
    pass.structure={{128,66,19,1},{1,3,2,1}};
    pass.weakest={500,270,80};pass.strongest={500,250,80};
    const auto next=N::neighbours(pass,1,N::Kind::Independent);
    require(next.size()==10 && next[0].place==N::Numbers{128,67,19,1} && next[1].place==N::Numbers{128,65,19,1} &&
            next.back().place==N::Numbers{127,66,19,1},"order of transfers");
    std::cout<<"PASS rules, "<<targets<<" panels\n";
}

int main() {
    const auto Y=Label::Positive,X=Label::Negative;
    const auto D=N::Kind::Independent,B=N::Kind::Common,A=N::Kind::Axon;
    settings();
    rules();
    const std::vector<Case> cases={
        {"R001 indep",D,254,444,24,0,0,{0,0,0,0},
         {{{20,246,453,520},Y},{{20,95,454,520},X}},
         {128,66,19,1},{1,3,2,1},25,462,1,17,0.047664318007972065},
        {"R004 indep",D,336,396,24,0,0,{0,0,0,0},
         {{{20,345,390,520},Y},{{20,287,413,520},X}},
         {124,49,30,1},{1,2,2,1},52,846,2,15,0.04585606757541377},
        {"R005 indep",D,174,250,24,0,0,{0,0,0,0},
         {{{20,174,259,520},Y},{{20,305,418,520},X}},
         {125,90,65,1},{1,3,3,1},103,1932,3,18,0.04950404395621673},
        {"R001 branch",B,254,444,24,0,0,{0,0,0,0},
         {{{20,246,453,520},Y},{{20,95,454,520},X}},
         {128,66,19,1},{1,3,2,1},52,958,2,17,0.17820173371316753},
        {"R006 branch",B,207,332,24,0,0,{0,0,0,0},
         {{{20,212,329,520},Y},{{20,306,462,520},X}},
         {130,79,47,1},{1,2,2,1},50,946,1,18,0.14796548610692337},
        {"R002 axon",A,71,211,30,4,2.1598832842500046,{540,473,346,40},
         {{{20,64,206,520},Y},{{20,115,223,520},X}},
         {535,469,341,40},{1,1,1,1},31,502,1,15,0.05060995236589924},
        {"R001 axon-1.6",A,254,444,24,4,1.6,{547,313,123,40},
         {{{20,246,453,520},Y},{{20,95,454,520},X}},
         {547,309,119,40},{1,1,1,1},21,394,1,17,0.049031392807002555},
        {"R010 axon-1.8",A,272,452,24,4,1.8,{549,297,117,40},
         {{{20,270,453,520},Y},{{20,199,372,520},X}},
         {549,293,113,40},{1,1,1,1},21,394,1,17,0.049181143151217216},
    };
    for(const auto& item:cases)train(item);
    // Reference: experiments E7 and E10, common segment with F=1.4 or none.
    const std::vector<AlignedCase> aligned={
        {"C001 direct 0.5 ms",115,390,10,true,false,{536,440,165,40},1,1,31,581,17,0.048707840816223591},
        {"C004 direct 0.25 ms",365,426,5,true,false,{544,196,135,40},1,1,29,547,17,0.054488953912120587},
        {"C002 joint 0.25 ms",240,295,5,false,true,{540,320,252,40},1,2,43,835,17,0.055393810382594687},
        {"C003 joint 0.5 ms",74,236,10,false,true,{536,470,319,40},3,3,84,1416,15,0.087965769322954968},
        {"C001 joint 0.75 ms",115,390,15,false,true,{546,438,168,40},15,4,110,2086,17,0.061430745559211207},
        {"C004 joint 1 ms",365,426,20,false,true,{547,206,129,40},10,6,198,2911,14,0.0670460654600879},
        {"C005 joint without the common segment 0.75 ms",107,313,15,true,true,{540,448,242,40},10,3,134,2554,17,0.067600733296613924},
    };
    for(const auto& item:aligned)train(item);
}
