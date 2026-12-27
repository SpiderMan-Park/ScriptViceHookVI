// SPDX-License-Identifier: GPL-3.0-or-later
// CPU-only: compare the emitted mesh with an independent per-point parity oracle.
#include "../../src/core/canvas_polygon.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
namespace poly=shvi::canvas_polygon;
using P=poly::Point;
using Path=std::vector<float>;
struct Triangle { P a,b,c; };
static const char* testName{};
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"polygon_test %s line %d: %s\n", \
    testName,__LINE__,#x);std::exit(1);} }while(false)
static double cross(P a,P b,P c){
    return (double(b.x)-a.x)*(double(c.y)-a.y)-(double(c.x)-a.x)*(double(b.y)-a.y);
}
static bool inside(const Path& path,double x,double y){
    bool odd=false;
    for(std::size_t i=0,j=path.size()-2;i<path.size();j=i,i+=2){
        const double ax=path[i],ay=path[i+1],bx=path[j],by=path[j+1];
        if((ay>y)!=(by>y) && x<ax+(y-ay)*(bx-ax)/(by-ay))odd=!odd;
    }
    return odd;
}
static std::size_t verify(const char* name,const Path& path,int expectedSimple,double area=-1){
    testName=name;
    Path simple;
    std::vector<Triangle> triangles;
    double total=0;
    const auto accepted=poly::fill(path.data(),int(path.size()/2),[&](const P* p,int n){
        CHECK(simple.empty()&&triangles.empty()&&n>=3&&n<=64);
        for(int i=0;i<n;++i){
            simple.push_back(p[i].x); simple.push_back(p[i].y);
            total+=cross(p[0],p[i],p[(i+1)%n])*.5;
        }
        CHECK(total>0);
    },[&](P a,P b,P c){
        CHECK(simple.empty());
        for(P v:{a,b,c})CHECK(v.x>=0&&v.x<=1&&v.y>=0&&v.y<=1);
        const double twice=cross(a,b,c);
        CHECK(twice>0);
        total+=twice*.5;
        triangles.push_back({a,b,c});
    });
    CHECK(accepted);
    if(expectedSimple>=0)CHECK(int(!simple.empty())==expectedSimple);
    if(area>=0)CHECK(std::abs(total-area)<1.e-6);
    for(int i=0;i<27;++i)for(int j=0;j<29;++j){
        const auto x=(i+.338137)/27,y=(j+.735971)/29;
        const bool expected=inside(path,x,y);
        if(!simple.empty()){ CHECK(inside(simple,x,y)==expected); continue; }
        int hits=0;
        bool edge=false;
        for(const auto& t:triangles){
            if(y<t.a.y||y>t.c.y)continue;
            const auto side=[&](P a,P b){
                const auto d=(double(b.x)-a.x)*(y-a.y)-(double(b.y)-a.y)*(x-a.x);
                const auto epsilon=2.e-7*(std::abs(double(b.x)-a.x)+std::abs(double(b.y)-a.y));
                if(std::abs(d)<=epsilon)edge=true;
                return d>0;
            };
            if(side(t.a,t.b)&&side(t.b,t.c)&&side(t.c,t.a))++hits;
        }
        if(!edge)CHECK(hits==int(expected)); // holes and shared inner seams cannot double-blend
    }
    return triangles.size();
}
static Path reverse(const Path& path){
    Path reversed;
    for(auto i=path.size();i;i-=2){reversed.push_back(path[i-2]);reversed.push_back(path[i-1]);}
    return reversed;
}
}

int main(){
    testName="bounds";
    const auto invalid=[](const float* p,int n){
        const auto fail=[](auto...){CHECK(false);};
        return !poly::fill(p,n,fail,fail);
    };
    float data[]{0,0,1,0,0,1};
    CHECK(invalid(nullptr,3)&&invalid(data,-1)&&invalid(data,2)&&invalid(data,65));
    CHECK(invalid(data,(std::numeric_limits<int>::max)()));
    for(float x:{NAN,INFINITY,-INFINITY,1000001.f,-1000001.f}){
        data[0]=x;CHECK(invalid(data,3));
    }
    const Path plain{0,0,1,0,1,1,.5f,.5f,0,1};
    verify("concave",plain,1,.75);
    verify("reversed",reverse(plain),1,.75);
    verify("duplicates",{0,0,0,0,.5f,0,1,0,1,1,0,1,0,0},1,1);
    verify("zero",{.1f,.1f,.2f,.2f,.3f,.3f},0,0);
    verify("bow",{0,0,1,1,0,1,1,0},0,.5);
    verify("closing edge",{.1f,.1f,.1f,.9f,.9f,.1f,.72f,.85f},0);
    verify("cancel",{0,0,1,0,1,1,0,1,0,0,1,0,1,1,0,1},0,0);
    verify("shared edges",{0,0,1,0,1,1,0,1,0,0,.5f,0,.5f,1,0,1},0,.5);
    const Path hole{0,0,1,0,1,1,0,1,0,0,.25f,.25f,.75f,.25f,.75f,.75f,.25f,.75f,.25f,.25f};
    verify("hole",hole,0,.75);
    verify("reverse hole",reverse(hole),0,.75);
    verify("outside",{-1000000,0,1000000,1,-1000000,1,1000000,0},0);
    verify("outside both axes",{-80,-65,100,93,-23,110,98,-50},0);
    // An independent crossing can be one double ULP below a shared tip.
    // Its rounded float height is exactly .5. Do not emit a second sliver.
    testName="shared tip";
    int tips=0;
    auto tip=[&](P a,P b,P c){CHECK(cross(a,b,c)>0);++tips;};
    poly::detail::strip({{.25f,-.25f},{0,.5f}},{{.25f,-.125f},{0,.5f}},
                        13./36.,std::nextafter(.5,0.),tip);
    CHECK(tips==1);
    Path star;
    for(int i=0;i<64;++i){
        const double a=(i*31%64)*6.283185307179586/64+.013;
        star.push_back(float(.5+.49*std::cos(a)));star.push_back(float(.5+.49*std::sin(a)));
    }
    const auto dense=verify("64-point star",star,0);
    CHECK(dense>32&&dense<8192);
    unsigned seed=291;
    auto next=[&](){seed=seed*1664525u+1013904223u;return seed>>8;};
    for(int i=0;i<300;++i){
        const int n=3+int(next()%62u);
        Path test;
        for(int j=0;j<n*2;++j)test.push_back((float(next()%13u)-2.f)*.125f);
        verify("random grid",test,-1);
    }
    std::printf("PASS polygon parity, AA orientation, limits, 300 grid paths and 64-point star (%zu triangles)\n",dense);
}
