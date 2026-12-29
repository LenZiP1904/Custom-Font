#pragma once
#include <algorithm>
#include <cmath>
namespace customfont {
inline int clampKerning(double v){return std::isfinite(v)?int(std::round(std::clamp(v,-10.,20.))):5;}
inline int kerningFromSlider(float v){return int(std::round(std::clamp(v,0.f,1.f)*30.f-10.f));}
inline float kerningSliderValue(int v){return (std::clamp(v,-10,20)+10)/30.f;}
}
