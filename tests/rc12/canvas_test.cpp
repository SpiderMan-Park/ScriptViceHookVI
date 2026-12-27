// C++20 compile-time checks. No render backend or game required.
#include "../../src/core/canvas_math.h"
#include <array>
using namespace shvi::canvas_math;
static_assert(height("",.25f)==0 && height("a",.25f)==.25f);
static_assert(height("a\r\nb\n",.25f)==.5f && height("\n\na",.25f)==.75f);
static_assert(strength(0xff200080u)==1.f&&strength(0xff0000ffu)==255.f/128.f);
static_assert(delay(0)==100&&delay(1)==100&&delay(2)==20);
constexpr std::array times{100u,120u,300u};
static_assert(frameAt(times,0,99,-1)==0&&frameAt(times,0,100,-1)==1);
static_assert(frameAt(times,0,299,-1)==2&&frameAt(times,0,300,-1)==0);
static_assert(frameAt(times,1,300,-1)==2&&frameAt(times,2,599,-1)==2);
static_assert(frameAt(times,0,0,7)==1&&frameAt(std::array{100u},0,50,7)==0);
static_assert(layout(512,512,1000,4096).capacity()==64);
static_assert(layout(4096,4096,1000,4096).capacity()==1);
static_assert(layout(0,1,10,4096).capacity()==0);
constexpr auto uv=region({2,2},2,100,50);
static_assert(uv.u0>0&&uv.u1<.5f&&uv.v0>.5f&&uv.v1<1.f);
int main(){return 0;}
