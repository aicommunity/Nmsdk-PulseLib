#pragma once
#include <algorithm>
#include <cmath>

namespace NMSDK {
// Finite binary pulses. Normalized conductance is rho or max(0,4*k*rho*(1-k*rho)).
// The caller supplies both relay offsets within the current interval, in seconds.
struct SynapseInterval {
    double rho=0., middle=0., mean=0.;

    bool calculate(double dt,double secretion,double decay,double k,bool wasHigh,
                   bool high,double rise,double fall,double initial) {
        if(!(dt>0. && secretion>0. && decay>0. && k>=0. && initial>=0. && initial<=1.) ||
           !std::isfinite(dt) || !std::isfinite(secretion) || !std::isfinite(decay) ||
           !std::isfinite(k)) return false;
        auto offset=[&](double v){return v==-1. || (v>=0. && v<=dt);};
        if(!offset(rise) || !offset(fall) || (rise==fall && rise>=0.)) return false;
        const double first=wasHigh?fall:rise,second=wasHigh?rise:fall;
        if(second>=0. && (first<0. || first>second)) return false;
        if(((first>=0.) != (second>=0.)) != (wasHigh!=high)) return false;

        rho=initial;
        mean=middle=0.;
        auto value=[&](double q) {
            if(k==0.) return q;
            const double a=k*q;
            return a>=1.?0.:4.*a*(1.-a);
        };
        auto segment=[&](double begin,double end,bool on) {
            if(end<=begin) return;
            const double u=on?1.:0.,tau=on?secretion:decay;
            auto at=[&](double t) {return rho+(rho-u)*std::expm1(-t/tau);};
            if(begin<=.5*dt && end>=.5*dt) middle=value(at(.5*dt-begin));
            double a=0.,b=end-begin;
            const double last=at(b);
            // Only integrate the part where the parabola is positive.
            if(k>1.) {
                const double cut=1./k;
                if(std::min(rho,last)>=cut) {rho=last;return;}
                if(std::max(rho,last)>cut) {
                    const double h=std::clamp(tau*std::log((rho-u)/(cut-u)),0.,b);
                    if(on) b=h;
                    else a=h;
                }
            }
            if(b>a) {
                // Mean and second moment of 1-exp(-t/tau). Use the series
                // near zero to avoid cancellation for short fragments.
                const double x=(b-a)/tau;
                double m1,m2;
                if(x<.001) {
                    m1=x*(.5+x*(-1./6.+x*(1./24.+x*(-1./120.+x/720.))));
                    m2=x*x*(1./3.+x*(-.25+x*(7./60.-x/24.)));
                } else {
                    const double z=std::expm1(-x)/x;
                    m1=1.+z;
                    m2=1.+2.*z-.5*std::expm1(-2.*x)/x;
                }
                const double q=at(a),d=u-q;
                const double avg=q+d*m1;
                const double scaled=k*q,change=k*d;
                const double g=k==0.?avg:4.*(scaled*(1.-scaled)+change*((1.-2.*scaled)*m1-change*m2));
                mean+=((b-a)/dt)*std::max(0.,g);
            }
            rho=last;
        };
        if(first<0.) segment(0.,dt,wasHigh);
        else {
            segment(0.,first,wasHigh);
            segment(first,second<0.?dt:second,!wasHigh);
            if(second>=0.) segment(second,dt,wasHigh);
        }
        return std::isfinite(mean) && mean<=1.+1.e-12 && rho>=0. && rho<=1.;
    }
};
} // namespace NMSDK
