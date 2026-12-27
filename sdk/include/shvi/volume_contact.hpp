// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "model_bounds.hpp"
#include "volume_query.hpp"

#define SHVI_VOLUME_CONTACT_VERSION 1u
namespace shvi::world {
// The closest pair is on the capsule centreline and in the closed model
// box. A crossing can have an interior point and no unique surface normal.
// gap is axis distance minus radius, not a penetration or push-out depth.
struct VolumeContact {
    bool overlaps{},hasNormal{};
    double axisFraction{},distance{},gap{};
    Point axisPoint{},boxPoint{},normal{}; // normal points from box to axis
};
struct Contacts6 {
    uint32_t count{},mask{};
    VolumeContact contacts[6]{};
};

namespace contact_detail {
struct Vec {
    double x,y,z;
    Vec operator+(Vec b)const{return {x+b.x,y+b.y,z+b.z};}
    Vec operator-(Vec b)const{return {x-b.x,y-b.y,z-b.z};}
    Vec operator*(double t)const{return {x*t,y*t,z*t};}
    double dot(Vec b)const{return x*b.x+y*b.y+z*b.z;}
    Vec cross(Vec b)const{return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    Point point()const{return {float(x),float(y),float(z)};}
    bool normalize(){
        const double n=dot(*this);
        if(!(std::abs(n-1.)<1.e-5))return false;
        *this=*this*(1./std::sqrt(n));
        return true;
    }
};
inline Vec vec(Point p){return {p.x,p.y,p.z};}
inline double clamp(double x,double low,double high){return x<low?low:x>high?high:x;}
struct Frame {
    Vec centre,axes[3];
    double half[3];
    bool read(const OrientedBox& b){
        if(!Volume::finite(b.centre))return false;
        centre=vec(b.centre);
        half[0]=b.half.x;half[1]=b.half.y;half[2]=b.half.z;
        for(double h:half)if(!(h>0.&&h<100.))return false;
        auto x=vec(b.axisX),y=vec(b.axisY),z=vec(b.axisZ);
        if(!x.normalize()||!y.normalize()||!z.normalize()||
           !(std::abs(x.dot(y))<1.e-5&&std::abs(x.dot(z))<1.e-5&&std::abs(y.dot(z))<1.e-5))
            return false;
        axes[0]=x;
        axes[2]=x.cross(y);
        if(!axes[2].normalize()||axes[2].dot(z)<.99999)return false;
        axes[1]=axes[2].cross(x);
        return true;
    }
    VolumeContact solve(const Volume& v)const{
        const Vec a=vec(v.a),delta=vec(v.b)-a;
        // Each slab contributes at most two breakpoints. On each open
        // interval squared distance is a sum of fixed quadratic terms.
        double p[3],d[3],split[8]={0.,1.};
        unsigned n=2;
        for(unsigned i=0;i<3;++i){
            p[i]=(a-centre).dot(axes[i]);d[i]=delta.dot(axes[i]);
            if(d[i]==0.)continue;
            for(double edge:{-half[i],half[i]}){
                const double t=(edge-p[i])/d[i];
                if(t>0.&&t<1.)split[n++]=t;
            }
        }
        for(unsigned i=1;i<n;++i){
            const double t=split[i];
            unsigned j=i;
            while(j&&split[j-1]>t){split[j]=split[j-1];--j;}
            split[j]=t;
        }
        double best=-1.,at=0.;
        Vec offset{};
        auto consider=[&](double t){
            Vec diff{};
            double square=0.;
            for(unsigned i=0;i<3;++i){
                const double q=p[i]+t*d[i],e=q-clamp(q,-half[i],half[i]);
                diff=diff+axes[i]*e;
                square+=e*e;
            }
            if(best<0.||square<best||(square==best&&t<at)){
                best=square;at=t;offset=diff;
            }
        };
        consider(0.);
        for(unsigned j=1;j<n&&best>0.;++j){
            const double l=split[j-1],r=split[j];
            if(l==r)continue;
            double numerator=0.,denominator=0.;
            for(unsigned i=0;i<3;++i){
                const double mid=p[i]+d[i]*((l+r)*.5);
                if(std::abs(mid)<=half[i])continue;
                const double edge=mid<0.?-half[i]:half[i];
                numerator+=(edge-p[i])*d[i];denominator+=d[i]*d[i];
            }
            if(denominator>0.)consider(clamp(numerator/denominator,l,r));
            consider(r);
        }
        const Vec axis=a+delta*at;
        VolumeContact out{};
        out.axisFraction=at;out.distance=std::sqrt(best);out.gap=out.distance-v.radius;
        out.overlaps=out.gap<=0.;out.axisPoint=axis.point();out.boxPoint=(axis-offset).point();
        if(out.distance>1.e-8){
            out.normal=(offset*(1./out.distance)).point();out.hasNormal=true;
        }
        return out;
    }
};
} // namespace contact_detail

// Pure geometry. A successful calculation never proves a native collision.
inline bool nearest_contact(const OrientedBox& box,const Volume& volume,VolumeContact& out){
    out={};
    contact_detail::Frame f{};
    if(!volume.valid()||!f.read(box))return false;
    out=f.solve(volume);
    return true;
}
inline bool contacts6(const OrientedBox& box,const Volume* volumes,uint32_t count,Contacts6& out){
    out={};
    contact_detail::Frame f{};
    if(!volumes||!count||count>6||!f.read(box))return false;
    for(uint32_t i=0;i<count;++i)if(!volumes[i].valid())return false;
    out.count=count;
    for(uint32_t i=0;i<count;++i){
        out.contacts[i]=f.solve(volumes[i]);
        if(out.contacts[i].overlaps)out.mask|=1u<<i;
    }
    return true;
}
inline bool model_contacts6(const Script& vm,const motion::Observation& target,
                            const Volume* volumes,uint32_t count,Contacts6& out){
    out={};
    if(!volumes||!count||count>6)return false;
    for(uint32_t i=0;i<count;++i)if(!volumes[i].valid())return false;
    OrientedBox box{};
    return model_box(vm,target,box)&&contacts6(box,volumes,count,out);
}
} // namespace shvi::world
