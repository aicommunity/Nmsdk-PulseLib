#pragma once
#include <algorithm>
#include <cmath>
#include <array>

namespace NMSDK {
// One measured binary pulse may span only part of the current time step.
// Concentration evolves independently of the feedback state of the channel.
struct PulseProfile {
    struct Piece {
        double a,b,initial,u,tau;
    };
    std::array<Piece,6> pieces{};
    size_t count=0;
    double k=0.,scale=0.,dt=0.;

    bool calculate(double step,double secretion,double decay,double coeff,double weightOverR,
                   double initial,bool on,double rise,double fall) {
        count=0;
        k=coeff;
        scale=weightOverR;
        dt=step;
        if(!std::isfinite(dt) || !std::isfinite(secretion) || !std::isfinite(decay) ||
           !(dt>0. && secretion>0. && decay>0. && initial>=0. && initial<=1. &&
             k>=0. && scale>=0.) || !std::isfinite(scale) || !std::isfinite(k))return false;
        const double first=on?fall:rise,second=on?rise:fall;
        auto valid=[&](double v){return v==-1. || (v>=0. && v<=dt);};
        if(!valid(first) || !valid(second) || (second>=0. && (first<0. || first>=second)))return false;
        auto part=[&](double a,double b,bool active) {
            if(b<=a)return;
            const double tau=active?secretion:decay,u=active?1.:0.;
            const double last=initial+(initial-u)*std::expm1((a-b)/tau);
            if(k>1. && std::min(initial,last)<1./k && std::max(initial,last)>1./k) {
                const double cut=std::clamp(a+tau*std::log((initial-u)/(1./k-u)),a,b);
                pieces[count++]={a,cut,initial,u,tau};
                a=cut;initial=1./k;
            }
            pieces[count++]={a,b,initial,u,tau};
            initial=last;
        };
        if(first<0.)part(0.,dt,on);
        else {
            part(0.,first,on);
            part(first,second<0.?dt:second,!on);
            if(second>=0.)part(second,dt,on);
        }
        return count!=0;
    }
    double conductance(const Piece &p,double t) const {
        const double q=p.initial+(p.initial-p.u)*std::expm1((p.a-t)/p.tau);
        if(k==0.)return scale*q;
        const double z=k*q;
        return z>=1.?0.:4.*scale*z*(1.-z);
    }
    // Constant source on this compartment. Integrate once per smooth piece
    // using the two-node Gauss rule for the integrating factor.
    double evolve(double a,double b,double value,double drive,double r,double c) const {
        constexpr double z=.28867513459481288225;
        for(size_t j=0;j<count;++j) {
            const auto &p=pieces[j];
            const double l=std::max(a*dt,p.a),h=std::min(b*dt,p.b)-l;
            if(h<=0.)continue;
            // Each Gauss exponent integrates the decay rate from the
            // respective node to the right endpoint, using the same two
            // samples. Check the range in the component before stepping.
            const double d=h/(r*c);
            const double s1=1.+r*conductance(p,l+h*(.5-z)),s2=1.+r*conductance(p,l+h*(.5+z));
            const double a1=d*s1*s1,a2=d*s2*s2;
            const double e=.5*(a1+a2);
            const double t1=.25*a1+(.25+z)*a2;
            const double t2=(.25-z)*a1+.25*a2;
            value+=value*std::expm1(-e)+.5*drive*d*(s1*std::exp(-t1)+s2*std::exp(-t2));
        }
        return value;
    }
};
} // namespace NMSDK
