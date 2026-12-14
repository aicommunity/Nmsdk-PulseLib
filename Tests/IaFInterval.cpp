// Standalone C++17 checks. No Rdk or Article2022 dependencies.
#include "../Core/IaFInterval.h"
#include <iostream>
#include <stdexcept>

int main() {
    using NMSDK::detail::integrateIaF;
    const auto near=[](double a,double b) {
        if(!(std::abs(a-b)<1.e-13)) throw std::runtime_error("IaF interval mismatch");
    };
    const auto leak=integrateIaF(-.1,-.07,.01,-.1,-.055,.01);
    near(leak.voltage,-.07-.03/std::exp(1.));
    near(leak.first,-1.);
    near(leak.count,0.);
    const double period=std::log(2.);
    const auto end=integrateIaF(0.,2.,1.,0.,1.,period);
    near(end.first,period);
    near(end.count,1.);
    near(end.voltage,0.);
    const auto several=integrateIaF(.5,2.,1.,0.,1.,std::log(1.5)+2.25*period);
    near(several.first,std::log(1.5));
    near(several.period,period);
    near(several.count,3.);
    near(several.voltage,2.*(1.-std::pow(2.,-.25)));
    const auto initial=integrateIaF(1.,.5,1.,0.,1.,.5);
    near(initial.first,0.);
    near(initial.voltage,.5*(1.-std::exp(-.5)));
    const auto asymptote=integrateIaF(0.,1.,1.,0.,1.,2.);
    near(asymptote.count,0.);
    near(asymptote.voltage,1.-std::exp(-2.));
    std::cout << "PASS leak, endpoint, repeated resets, initial threshold, asymptote\n";
}
