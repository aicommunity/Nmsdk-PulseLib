#pragma once
#include <cmath>

namespace NMSDK {
// Ion System v0.1. With the driving potential v and conductance fixed,
// du/ds = (w-u)*(1+|u-v|), w=v/(1+gR), s=dt*(1+gR)^2/(RC).
// Distance to w decreases monotonically. Split only if u crosses v.
inline double V01Response(double u,double v,double w,double s) {
    if(s==0. || u==w) return u;
    const double gap=std::abs(w-v);
    double distance=std::abs(u-v);
    double a=1.+gap;
    if((u<v && w>v) || (u>v && w<v)) {
        a=1.-gap;
        const double ratio=distance/(1.+distance)/gap;
        const double crossing=a==0. ? ratio : std::log1p(a*ratio)/a;
        if(s>=crossing) {
            s-=crossing;
            u=v;
            distance=0.;
            a=1.+gap;
        }
    }
    // Within a branch the reciprocal distance obeys a linear equation.
    // Use the finite limit at a=0, including an exact crossing of unit gap.
    if(a*s>700.) return w;
    const double integral=a==0. ? s : std::expm1(a*s)/a;
    const double amount=(1.+distance)*integral;
    return amount<1. ? u+(w-u)*(amount/(1.+amount)) : w+(u-w)/(1.+amount);
}
}
