#pragma once

namespace NMSDK {
namespace detail {

// Time is nondecreasing between resets. Preserve equal times (distinct
// emissions), including time zero, and retain the left endpoint of the window.
template<class History, class Matrix>
void PublishPulseTimes(History &history,Matrix &times,double now,double window)
{
 while(!history->empty() && now-history->front()>window)
  history->pop_front();
 times.Resize(1,static_cast<int>(history->size()));
 int column=0;
 for(auto i=history->begin();i!=history->end();++i)
  times(0,column++)=*i;
}

template<class History,class Matrix,class Frequency>
void PublishZoneHistory(History &history,Matrix &times,Frequency &frequency,
                        double now,double window)
{
 PublishPulseTimes(history,times,now,window);
 const auto count=history->size();
 const double span=count>2 ? history->back()-history->front() : 0.;
 // Preserve the established frequency convention for a nonzero span.
 frequency(0,0)=span>0. ? static_cast<double>(count)/span : 0.;
}

}
}
