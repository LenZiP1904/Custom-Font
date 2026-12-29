#pragma once
#include <algorithm>
#include <cmath>

namespace customfont {
enum class PreviewFocus { Bottom, Left, Right };
inline bool previewZoomedIn(double value){return std::isfinite(value)&&value>.0001;}
inline double previewZoomFactor(double value){
    return previewZoomedIn(value)?std::pow(2.,3*std::clamp(value,0.,1.)):1.;
}
struct PreviewPan {
    double current=0,target=0;
    void reset(){current=target=0;}
    void grab(){target=current;}
    static double limit(double extent,double scale,double viewport){
        if(!std::isfinite(scale)||scale<=0||!std::isfinite(extent)||extent<0)return 0;
        // Retain some ink on screen even when scrubbing to either end.
        return extent*.5+viewport*.35/scale;
    }
    void constrain(double extent,double scale,double viewport){
        auto bound=limit(extent,scale,viewport);
        current=std::clamp(current,-bound,bound);target=std::clamp(target,-bound,bound);
    }
    void drag(PreviewFocus focus,double dx,double dy,double scale,double extent,double viewport){
        if(!std::isfinite(scale)||scale<=0)return;
        target+=(focus==PreviewFocus::Bottom?dx:dy)/scale;
        constrain(extent,scale,viewport);
    }
    bool advance(double dt){
        if(current==target)return false;
        auto difference=target-current;
        if(std::abs(difference)<.0001)current=target;
        else current+=difference*(-std::expm1(-12*std::clamp(dt,0.,.1)));
        return true;
    }
};
}
