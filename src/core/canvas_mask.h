// SPDX-License-Identifier: GPL-3.0-or-later
// Alpha coverage over the full viewport. Slot 1 intentionally matches the
// ImGui renderer's texture table; no renderer-internal pointer is needed.
#pragma once
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdint>
#include <cfloat>
#include <climits>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"d3dcompiler.lib")
namespace shvi::canvas_mask {
inline constexpr uint32_t noMask=UINT32_MAX;
inline constexpr uint32_t maxDepth=16;
inline constexpr char shader[]=R"HLSL(
cbuffer Screen : register(b0) { float2 inverseSize; uint head; };
Texture2D<float4> image : register(t0);
SamplerState linearEdge : register(s0);
ByteAddressBuffer masks : register(t1);
struct V { float4 pos:SV_POSITION; float2 uv:TEXCOORD0; float4 col:COLOR0; };
V vertex(float2 position:POSITION, float2 uv:TEXCOORD0, float4 color:COLOR0){
    V o;
    o.pos=float4(position*inverseSize*float2(2,-2)+float2(-1,1),0.5f,1);
    o.uv=uv;
    o.col=color;
    return o;
}
float alphaAt(uint start, uint offset){
    uint word=masks.Load(start+(offset & ~3u));
    return float((word >> ((offset & 3u)*8u)) & 255u) / 255.f;
}
float coverage(uint start,uint2 dims,float2 uv){
    float2 pos=clamp(uv*float2(dims)-0.5f,0.f,float2(dims-1u));
    uint2 lo=uint2(pos);
    uint2 hi=min(lo+1u,dims-1u);
    float2 t=pos-float2(lo);
    uint top=lo.y*dims.x, bot=hi.y*dims.x;
    float a=lerp(alphaAt(start,top+lo.x),alphaAt(start,top+hi.x),t.x);
    float b=lerp(alphaAt(start,bot+lo.x),alphaAt(start,bot+hi.x),t.x);
    return lerp(a,b,t.y);
}
float4 pixel(V v):SV_TARGET{
    float4 color=v.col*image.Sample(linearEdge,v.uv);
    uint offset=head;
    [loop] for(uint i=0;i<16u && offset!=0xffffffffu;++i){
        uint3 grid=masks.Load3(offset);
        color.a*=coverage(offset+16u,grid.yz,v.pos.xy*inverseSize);
        offset=grid.x;
    }
    if(offset!=0xffffffffu)color.a=0.f;
    return color;
}
// Resolve a group only once after its contents have covered each other.
// The layer texture already contains premultiplied RGBA. A parent resolves
// its own opacity later, even when the packet has an ancestor at byte zero.
float4 coverTriangle(uint i:SV_VertexID):SV_POSITION{
    return float4(float2((i<<1)&2,i&2)*float2(2,-2)+float2(-1,1),0,1);
}
float4 resolve(float4 pos:SV_POSITION):SV_TARGET{
    uint2 dims=masks.Load2(head+4u);
    return image.Load(int3(int2(pos.xy),0))*coverage(head+16u,dims,pos.xy*inverseSize);
}
)HLSL";

class Renderer final {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D12RootSignature> root_;
    Ptr<ID3D12PipelineState> pso_,ink_,resolve_,nested_;
    friend class Group;
public:
    bool ready() const noexcept{return root_&&pso_;}
    bool initialize(ID3D12Device* device,DXGI_FORMAT format) noexcept{
        if(!device||ready()||format==DXGI_FORMAT_UNKNOWN)return false;
        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants={0,0,3};
        params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        D3D12_DESCRIPTOR_RANGE texture{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
        params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable={1,&texture};
        params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[2].Descriptor={1,0};
        params[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxAnisotropy=1;
        sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.MaxLOD=FLT_MAX;
        sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC signature{3,params,1,&sampler,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        Ptr<ID3DBlob> bytes,vs,ps;
        Ptr<ID3D12RootSignature> root;
        Ptr<ID3D12PipelineState> pso;
        if(FAILED(D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&bytes,nullptr))||
           FAILED(device->CreateRootSignature(0,bytes->GetBufferPointer(),bytes->GetBufferSize(),IID_PPV_ARGS(&root))))
            return false;
        auto compile=[](const char* entry,const char* target,ID3DBlob** out){
            return SUCCEEDED(D3DCompile(shader,sizeof(shader)-1,"canvas_mask",nullptr,nullptr,
                              entry,target,D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,out,nullptr));
        };
        if(!compile("vertex","vs_5_0",&vs)||!compile("pixel","ps_5_0",&ps))return false;
        const D3D12_INPUT_ELEMENT_DESC inputs[]{
            {"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,8,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature=root.Get();
        desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        desc.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        desc.InputLayout={inputs,3};
        desc.NumRenderTargets=1;desc.RTVFormats[0]=format;desc.SampleMask=UINT_MAX;desc.SampleDesc.Count=1;
        desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable=TRUE;
        desc.DepthStencilState.DepthEnable=FALSE;
        desc.DepthStencilState.StencilEnable=FALSE;
        desc.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
        desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        auto& blend=desc.BlendState.RenderTarget[0];
        blend.BlendEnable=TRUE;
        blend.SrcBlend=D3D12_BLEND_SRC_ALPHA;
        blend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;
        blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha=D3D12_BLEND_ONE;
        blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;
        blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        if(FAILED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pso))))return false;
        Ptr<ID3D12PipelineState> ink,outer,inner;
        constexpr auto layer=DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.RTVFormats[0]=layer;
        if(format==layer)ink=pso;
        else if(FAILED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&ink))))return false;
        vs.Reset();ps.Reset();
        if(!compile("coverTriangle","vs_5_0",&vs)||!compile("resolve","ps_5_0",&ps))return false;
        desc.InputLayout={};
        desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        desc.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        blend.SrcBlend=D3D12_BLEND_ONE;
        if(FAILED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&inner))))return false;
        desc.RTVFormats[0]=format;
        if(format==layer)outer=inner;
        else if(FAILED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&outer))))return false;
        root_.Swap(root);pso_.Swap(pso);ink_.Swap(ink);resolve_.Swap(outer);nested_.Swap(inner);
        return true;
    }
    void bind(ID3D12GraphicsCommandList* list,D3D12_GPU_VIRTUAL_ADDRESS grids,
              uint32_t head,float width,float height) const noexcept{
        struct Params {float x,y;uint32_t offset;};
        static_assert(sizeof(Params)==12);
        const Params constants{1.f/width,1.f/height,head};
        list->SetGraphicsRootSignature(root_.Get());
        list->SetPipelineState(pso_.Get());
        list->SetGraphicsRoot32BitConstants(0,3,&constants,0);
        list->SetGraphicsRootShaderResourceView(2,grids);
    }
};

// One scratch surface per simultaneous group. State starts and ends in SRV.
// The queue owns the write -> read ordering, with no CPU wait or readback.
class Group final {
    Microsoft::WRL::ComPtr<ID3D12Resource> target_;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv_{};
    D3D12_GPU_DESCRIPTOR_HANDLE srv_{};
    UINT width_{},height_{};
    void switchTo(ID3D12GraphicsCommandList* list,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) const noexcept{
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={target_.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
        list->ResourceBarrier(1,&barrier);
    }
    void ink(ID3D12GraphicsCommandList* list,const Renderer& p,D3D12_GPU_VIRTUAL_ADDRESS grids) const noexcept{
        p.bind(list,grids,noMask,float(width_),float(height_));
        list->SetPipelineState(p.ink_.Get());
    }
public:
    bool init(ID3D12Device* device,UINT w,UINT h,D3D12_CPU_DESCRIPTOR_HANDLE target,
              D3D12_CPU_DESCRIPTOR_HANDLE srv,D3D12_GPU_DESCRIPTOR_HANDLE gpu) noexcept{
        if(target_||!device||!w||!h||!target.ptr||!srv.ptr||!gpu.ptr)return false;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=w;desc.Height=h;desc.DepthOrArraySize=1;desc.MipLevels=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{};
        clear.Format=desc.Format;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
             D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,&clear,IID_PPV_ARGS(&target_))))return false;
        device->CreateRenderTargetView(target_.Get(),nullptr,target);
        device->CreateShaderResourceView(target_.Get(),nullptr,srv);
        width_=w;height_=h;rtv_=target;srv_=gpu;
        return true;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv() const noexcept{return rtv_;}
    void begin(ID3D12GraphicsCommandList* list,const Renderer& p,D3D12_GPU_VIRTUAL_ADDRESS grids) const noexcept{
        switchTo(list,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        const float blank[4]{};
        list->ClearRenderTargetView(rtv_,blank,0,nullptr);
        list->OMSetRenderTargets(1,&rtv_,FALSE,nullptr);
        ink(list,p,grids);
    }
    void end(ID3D12GraphicsCommandList* list,const Renderer& p,D3D12_GPU_VIRTUAL_ADDRESS grids,
             uint32_t offset,D3D12_CPU_DESCRIPTOR_HANDLE parent,bool nested) const noexcept{
        list->OMSetRenderTargets(1,&parent,FALSE,nullptr);
        switchTo(list,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        p.bind(list,grids,offset,float(width_),float(height_));
        list->SetPipelineState(nested?p.nested_.Get():p.resolve_.Get());
        list->SetGraphicsRootDescriptorTable(1,srv_);
        const D3D12_RECT screen{0,0,LONG(width_),LONG(height_)};
        list->RSSetScissorRects(1,&screen);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        if(nested)ink(list,p,grids);
    }
};
}
