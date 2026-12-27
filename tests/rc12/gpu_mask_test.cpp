// SPDX-License-Identifier: GPL-3.0-or-later
// Real offscreen DX12 rendering on the Microsoft software adapter only.
// The production mask shader, bindings, PSO and blend state are exercised.
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <vector>
#include "core/canvas_mask.h"
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"d3dcompiler.lib")

namespace {
using Microsoft::WRL::ComPtr;
constexpr UINT side=8;
constexpr DXGI_FORMAT format=DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr uint32_t none=UINT32_MAX;
[[noreturn]] void fail(int line,const char* expression,HRESULT hr=E_FAIL){
    std::fprintf(stderr,"WARP mask test line %d: %s (0x%08lX)\n",line,expression,static_cast<unsigned long>(hr));
    std::exit(EXIT_FAILURE);
}
#define CHECK(x) do{if(!(x))fail(__LINE__,#x);}while(false)
#define DX(x) do{const HRESULT result_=(x);if(FAILED(result_))fail(__LINE__,#x,result_);}while(false)

ComPtr<ID3D12Resource> resource(ID3D12Device* device,D3D12_HEAP_TYPE heap,UINT64 w,UINT h,
                                D3D12_RESOURCE_STATES state,D3D12_RESOURCE_FLAGS flags=D3D12_RESOURCE_FLAG_NONE){
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type=heap;
    properties.CreationNodeMask=properties.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC d{};
    d.Dimension=h?D3D12_RESOURCE_DIMENSION_TEXTURE2D:D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width=w;d.Height=h?h:1u;d.DepthOrArraySize=1;d.MipLevels=1;
    d.Format=h?format:DXGI_FORMAT_UNKNOWN;
    d.Layout=h?D3D12_TEXTURE_LAYOUT_UNKNOWN:D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.SampleDesc.Count=1;d.Flags=flags;
    ComPtr<ID3D12Resource> r;
    DX(device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)));
    return r;
}
ComPtr<ID3D12Resource> upload(ID3D12Device* device,const void* data,size_t n){
    auto r=resource(device,D3D12_HEAP_TYPE_UPLOAD,n,0,D3D12_RESOURCE_STATE_GENERIC_READ);
    void* address{};
    const D3D12_RANGE noRead{0,0};
    DX(r->Map(0,&noRead,&address));
    std::memcpy(address,data,n);
    r->Unmap(0,nullptr);
    return r;
}
void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* r,
                D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    list->ResourceBarrier(1,&barrier);
}
ComPtr<ID3D12DescriptorHeap> descriptors(ID3D12Device* device,D3D12_DESCRIPTOR_HEAP_TYPE type){
    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.Type=type;desc.NumDescriptors=3; // source/final, parent group, child group
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ComPtr<ID3D12DescriptorHeap> heap;
    DX(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&heap)));
    return heap;
}
// The public ImDrawVert ABI, without invoking or linking any ImGui code.
struct Vertex {float x,y,u,v;uint32_t col;};
static_assert(sizeof(Vertex)==20&&offsetof(Vertex,u)==8&&offsetof(Vertex,col)==16);
struct GridBuffer{
    std::vector<uint32_t> words;
    uint32_t add(uint32_t parent,uint32_t w,uint32_t h,std::initializer_list<uint8_t> pixels){
        CHECK(pixels.size()==size_t(w)*h);
        const auto address=uint32_t(words.size()*4);
        words.insert(words.end(),{parent,w,h,0});
        const auto offset=words.size();
        words.resize(offset+(pixels.size()+3)/4);
        size_t i=0;
        for(uint8_t v:pixels){
            words[offset+i/4]|=uint32_t(v)<<((i%4)*8);
            ++i;
        }
        // Padding must never contribute to the coverage near the last texel.
        if(i%4)words.back()|=0xa5a5a5a5u<<((i%4)*8);
        return address;
    }
};
using Color=std::array<int,4>;
enum class Test {full,half,blocked,horizontal,odd,nested,parent,background,source,restored,
                 overlap,nestedGroups};
struct Pass {const char* label;uint32_t head;Test test;};
// Independent expected row values at the pixel centers. The 3x2 grid's
// second row starts inside a word and ends in the next, with nonzero padding
// excluded. Each source row is interpolated, then the two rows are blended.
double coverage(Test test,UINT x,UINT y){
    constexpr double half=128./255.;
    constexpr double ramp[side]={0,0,1./8,3./8,5./8,7./8,1,1};
    if(test==Test::blocked)return 0;
    if(test==Test::half||test==Test::parent||test==Test::source||test==Test::background)return half;
    if(test==Test::horizontal)return ramp[x];
    if(test==Test::nested)return half*ramp[y];
    if(test==Test::odd){
        const double u=std::clamp((x+.5)*3./side-.5,0.,2.);
        const double a=u<=1?80*u:80+175*(u-1);
        const double b=u<=1?255-145*u:110-78*(u-1);
        return (a+(b-a)*ramp[y])/255.;
    }
    return 1;
}
Color expected(Test t,UINT x,UINT y){
    // Applying 128/255 separately to red and then blue would leave red=64
    // and alpha=192. Inside one group the opaque blue fully replaces red.
    if(t==Test::overlap)return Color{0,0,128,128};
    if(t==Test::nestedGroups){
        // The final green strip is ordinary geometry after the child closes.
        if(y>=6)return Color{0,128,0,128};
        if(x<2)return Color{128,0,0,128}; // parent red alone
        if(x<4)return Color{64,0,64,128}; // child blue over opaque red
        if(x<6)return Color{0,0,64,64};   // child blue over transparent
        return Color{};                    // unused part of the reused group
    }
    const bool tint=t==Test::source;
    const Color tex=tint?Color{80,160,240,128}:Color{255,255,255,255};
    const Color vertex=tint?Color{255,128,64,128}:Color{255,255,255,255};
    const Color base=t==Test::background?Color{40,80,160,255}:Color{};
    const double alpha=tex[3]*vertex[3]*coverage(t,x,y)/(255.*255.);
    Color result{};
    for(size_t i=0;i<4;++i){
        const double src=i==3?255.:double(tex[i]*vertex[i])/255.;
        result[i]=int(std::lround(src*alpha+base[i]*(1.-alpha)));
    }
    return result;
}
}

int main(){
    ComPtr<IDXGIFactory4> factory;
    DX(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)));
    ComPtr<IDXGIAdapter1> adapter;
    DX(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};
    DX(adapter->GetDesc1(&desc));
    CHECK(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE);
    ComPtr<ID3D12Device> device;
    DX(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)));
    shvi::canvas_mask::Renderer renderer;
    CHECK(renderer.initialize(device.Get(),format));
    CHECK(renderer.ready());
    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    DX(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue)));
    DX(device->CreateCommandAllocator(queueDesc.Type,IID_PPV_ARGS(&allocator)));
    DX(device->CreateCommandList(0,queueDesc.Type,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));

    GridBuffer grids;
    const uint32_t half=grids.add(none,1,1,{128}); // byte offset zero is a real parent
    const uint32_t white=grids.add(none,1,1,{255});
    const uint32_t black=grids.add(none,1,1,{0});
    const uint32_t ramp=grids.add(none,2,1,{0,255});
    const uint32_t odd=grids.add(none,3,2,{0,80,255,255,110,32});
    const uint32_t nested=grids.add(half,1,2,{0,255});
    // A deepest valid stack must visit the half-alpha parent at byte zero.
    // Every reference in the excessive stack is valid, but it must fail closed.
    uint32_t deepest=half;
    for(uint32_t i=1;i<shvi::canvas_mask::maxDepth;++i)deepest=grids.add(deepest,1,1,{255});
    const uint32_t excessive=grids.add(deepest,1,1,{255});
    const uint32_t childHalf=grids.add(half,1,1,{128});
    const Pass passes[]={
        {"full",white,Test::full},{"half",half,Test::half},{"blocked",black,Test::blocked},
        {"horizontal",ramp,Test::horizontal},{"odd-row",odd,Test::odd},{"nested",nested,Test::nested},
        {"pop-child",half,Test::parent},{"over",half,Test::background},
        {"texture+vertex",half,Test::source},{"depth-limit",deepest,Test::half},
        {"over-depth",excessive,Test::blocked},{"pop-all",none,Test::restored},
        {"group-overlap",half,Test::overlap},{"group-nested",half,Test::nestedGroups}
    };
    auto grid=upload(device.Get(),grids.words.data(),grids.words.size()*sizeof(uint32_t));
    constexpr uint32_t colors[]{0xffffffffu,0x804080ffu,0xff0000ffu,0xffff0000u,0xff00ff00u};
    constexpr UINT red=12,blue=18,green=24;
    std::array<Vertex,std::size(colors)*6> verts{};
    constexpr float positions[6][2]={{0,0},{8,0},{8,8},{0,0},{8,8},{0,8}};
    for(size_t i=0;i<verts.size();++i){
        const auto& pos=positions[i%6];
        verts[i]={pos[0],pos[1],i/6==1?.75f:.25f,.5f,colors[i/6]};
    }
    auto vb=upload(device.Get(),verts.data(),sizeof(verts));
    auto source=resource(device.Get(),D3D12_HEAP_TYPE_DEFAULT,2,1,D3D12_RESOURCE_STATE_COPY_DEST);
    std::array<uint8_t,D3D12_TEXTURE_DATA_PITCH_ALIGNMENT> rgba{255,255,255,255,80,160,240,128};
    auto textureData=upload(device.Get(),rgba.data(),rgba.size());
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource=textureData.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Footprint={format,2,1,1,D3D12_TEXTURE_DATA_PITCH_ALIGNMENT};
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource=source.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    transition(list.Get(),source.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    auto srv=descriptors(device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    auto rtv=descriptors(device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    device->CreateShaderResourceView(source.Get(),nullptr,srv->GetCPUDescriptorHandleForHeapStart());
    auto target=resource(device.Get(),D3D12_HEAP_TYPE_DEFAULT,side,side,D3D12_RESOURCE_STATE_RENDER_TARGET,
                         D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    const auto handle=rtv->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(target.Get(),nullptr,handle);
    shvi::canvas_mask::Group outer,child;
    const auto initGroup=[&](shvi::canvas_mask::Group& group,UINT index){
        auto targetView=handle;
        auto cpu=srv->GetCPUDescriptorHandleForHeapStart();
        auto gpu=srv->GetGPUDescriptorHandleForHeapStart();
        targetView.ptr+=index*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        const UINT delta=index*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        cpu.ptr+=delta;gpu.ptr+=delta;
        CHECK(group.init(device.Get(),side,side,targetView,cpu,gpu));
        CHECK(group.rtv().ptr==targetView.ptr);
    };
    initGroup(outer,1);
    initGroup(child,2);
    constexpr UINT pitch=D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    constexpr UINT stride=side*pitch;
    static_assert(stride%D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT==0 && side*4<=pitch);
    constexpr size_t bytes=std::size(passes)*stride;
    auto pixels=resource(device.Get(),D3D12_HEAP_TYPE_READBACK,bytes,0,D3D12_RESOURCE_STATE_COPY_DEST);
    const D3D12_VERTEX_BUFFER_VIEW view{vb->GetGPUVirtualAddress(),sizeof(verts),sizeof(Vertex)};
    const D3D12_VIEWPORT viewport{0,0,float(side),float(side),0,1};
    const D3D12_RECT scissor{0,0,LONG(side),LONG(side)};
    ID3D12DescriptorHeap* heaps[]{srv.Get()};
    list->SetDescriptorHeaps(1,heaps);
    const auto rect=[&](UINT first,D3D12_RECT clip){
        list->RSSetViewports(1,&viewport);
        list->RSSetScissorRects(1,&clip);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->IASetVertexBuffers(0,1,&view);
        list->SetGraphicsRootDescriptorTable(1,srv->GetGPUDescriptorHandleForHeapStart());
        list->DrawInstanced(6,1,first,0);
        list->RSSetScissorRects(1,&scissor);
    };
    const auto address=grid->GetGPUVirtualAddress();
    for(size_t i=0;i<std::size(passes);++i){
        const auto& pass=passes[i];
        const float clear[4]{},under[4]{40.f/255,80.f/255,160.f/255,1.f};
        list->OMSetRenderTargets(1,&handle,FALSE,nullptr);
        list->ClearRenderTargetView(handle,pass.test==Test::background?under:clear,0,nullptr);
        if(pass.test==Test::overlap||pass.test==Test::nestedGroups){
            outer.begin(list.Get(),renderer,address);
            if(pass.test==Test::overlap){
                rect(red,scissor);
                rect(blue,scissor);
            }else{
                rect(red,{0,0,4,8});
                child.begin(list.Get(),renderer,address);
                rect(blue,{2,0,6,8});
                child.end(list.Get(),renderer,address,childHalf,outer.rtv(),true);
                // Only restore geometry and the source SRV. The child must
                // have restored the parent target and ordinary draw pipeline.
                rect(green,{0,6,8,8});
            }
            outer.end(list.Get(),renderer,address,pass.head,handle,false);
        }else{
            renderer.bind(list.Get(),address,pass.head,float(side),float(side));
            rect(pass.test==Test::source?6:0,scissor);
        }
        transition(list.Get(),target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};
        from.pResource=target.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource=pixels.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint.Offset=i*stride;
        to.PlacedFootprint.Footprint={format,side,side,1,pitch};
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        transition(list.Get(),target.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    DX(list->Close());
    ComPtr<ID3D12Fence> fence;
    DX(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    const HANDLE done=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    CHECK(done);
    ID3D12CommandList* submit[]{list.Get()};
    queue->ExecuteCommandLists(1,submit);
    DX(queue->Signal(fence.Get(),1));
    DX(fence->SetEventOnCompletion(1,done));
    const DWORD wait=WaitForSingleObject(done,5000);
    DX(device->GetDeviceRemovedReason());
    CHECK(wait==WAIT_OBJECT_0&&fence->GetCompletedValue()==1);
    CHECK(CloseHandle(done));

    void* mapped{};
    const D3D12_RANGE read{0,bytes},noWrite{};
    DX(pixels->Map(0,&read,&mapped));
    const auto* data=static_cast<const uint8_t*>(mapped);
    int worst{};
    for(size_t i=0;i<std::size(passes);++i){
        const auto& pass=passes[i];
        const auto* offset=data+i*stride;
        for(UINT y=0;y<side;++y)for(UINT x=0;x<side;++x){
            const auto* value=offset+y*pitch+x*4;
            const auto want=expected(pass.test,x,y);
            for(size_t c=0;c<4;++c){
                const int delta=std::abs(int(value[c])-want[c]);
                worst=(std::max)(worst,delta);
                if(delta>1){
                    std::fprintf(stderr,"WARP %s at (%u,%u) channel %zu read %u expected %d\n",
                                 pass.label,x,y,c,unsigned(value[c]),want[c]);
                    pixels->Unmap(0,&noWrite);
                    return EXIT_FAILURE;
                }
            }
        }
        if(pass.test==Test::overlap||pass.test==Test::nestedGroups){
            const auto report=[&](const char* name,UINT x,UINT y){
                const auto* v=offset+y*pitch+x*4;
                std::printf("%s=(%u,%u,%u,%u) ",name,unsigned(v[0]),unsigned(v[1]),unsigned(v[2]),unsigned(v[3]));
            };
            if(pass.test==Test::overlap)report(pass.label,4,4);
            else{
                report("child-on-red",3,4);
                report("child-on-clear",4,4);
                report("after-child",4,7);
            }
        }else std::printf("%s=%u ",pass.label,unsigned(offset[4*pitch+4*4+3]));
    }
    pixels->Unmap(0,&noWrite);
    std::printf("\nPASS DX12 WARP: %zu masks, %zu pixels, maximum RGBA error %d/255\n",
                std::size(passes),std::size(passes)*side*side,worst);
    return 0;
}
