// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/plugin_menu.h"
#include "core/plugin_sound.h"
#include <cstdio>
#define EXPECT(v) do { if(!(v)){std::printf("failed line %d\n",__LINE__);return 1;} }while(false)
static int calls;
static void callback(int,int,int v,void* context){++calls;*static_cast<int*>(context)=v;}
int main(){
    std::vector<BYTE> pcm={'R','I','F','F',38,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,
        1,0,1,0,0x40,0x1f,0,0,0x80,0x3e,0,0,2,0,16,0,'d','a','t','a',2,0,0,0,0,0};
    WAVEFORMATEX fmt{};size_t offset=0,length=0;
    EXPECT(shvi::PluginSound::parse(pcm,fmt,offset,length)&&offset==44&&length==2);
    pcm[40]=100;EXPECT(!shvi::PluginSound::parse(pcm,fmt,offset,length));
    pcm[40]=2;pcm[22]=0;EXPECT(!shvi::PluginSound::parse(pcm,fmt,offset,length));
    shvi::PluginMenu r;
    int a=0,b=0;
    int p=r.Add(&a,"Example"),q=r.Add(&a,"Detail"),x=r.Add(&b,"Other");
    EXPECT(p>0&&q>p&&x>q&&r.List(nullptr,0)==3);
    EXPECT(!r.Add(nullptr,"Invalid")&&!r.Add(&a,"\xff"));
    shvi_menu_item s{sizeof(s),SHVI_CHOICE,"Select","A\nB",0,0,0,0,0,callback,&a};
    EXPECT(r.Append(p,&s)==0);
    s.options="A\n\nB";EXPECT(r.Append(p,&s)==-1);
    char buf[64]{},options[64]{};
    shvi_menu_item out{};out.size=sizeof(out);
    EXPECT(r.Read(p,0,&out,buf,64,options,64)&&!out.callback&&!out.context&&out.maximum==1);
    EXPECT(!std::strcmp(buf,"Select")&&!std::strcmp(options,"A\nB")&&!r.Read(p,0,&out,buf,2,options,64));
    auto old=r.Version();
    EXPECT(!r.Set(p,0,2,true)&&r.Set(p,0,1,true)&&!a&&old!=r.Version());
    r.Drain(nullptr);EXPECT(a==1&&calls==1);
    s.kind=SHVI_LINK;s.link=x;EXPECT(r.Append(p,&s)<0);
    s.link=q;EXPECT(r.Append(p,&s)==1&&r.Set(p,1,0,true)&&r.Take()==q&&!r.Take());
    s.kind=SHVI_SLIDER;s.minimum=-10;s.maximum=10;s.step=5;
    EXPECT(r.Append(p,&s)==2&&r.Set(p,2,-5,false)&&!r.Set(p,2,-4,true)&&r.Set(p,2,10,true));
    s.kind=SHVI_TOGGLE;EXPECT(r.Append(q,&s)==0&&r.Set(q,0,1,true)&&!r.Set(q,0,-1,true));
    s.kind=SHVI_INFO;EXPECT(r.Append(x,&s)==0&&!r.Set(x,0,1,true));
    s.kind=SHVI_ACTION;EXPECT(r.Append(q,&s)==1);
    for(int i=0;i<126;i++)EXPECT(r.Set(q,1,0,true));
    EXPECT(!r.Set(q,1,0,true)&&r.Open(q));r.RemoveOwner(&a);r.Drain(nullptr);
    EXPECT(calls==1&&!r.Take()&&r.List(nullptr,0)==1&&r.Describe(x,buf,64)==1&&r.Describe(p,buf,64)==-1);
    std::puts("menu registry OK");return 0;
}