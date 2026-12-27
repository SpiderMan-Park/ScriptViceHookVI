// SPDX-License-Identifier: GPL-3.0-or-later
// Optional D3D12 pre-HUD motion filter. Included in overlay_d3d12.cpp.
// No scene pixels leave the GPU. A disabled filter does no resource copies.
bool SupportsMotion(const DXGI_SWAP_CHAIN_DESC1& d) {
    if(!d.Width||!d.Height||d.SampleDesc.Count!=1||d.Stereo||
       (d.Flags&(DXGI_SWAP_CHAIN_FLAG_HW_PROTECTED|DXGI_SWAP_CHAIN_FLAG_RESTRICTED_CONTENT)))return false;
    const bool fp=d.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
    if(!fp&&d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)return false;
    // No assumed transfer function for 10-bit output. Cap the private
    // color copy at 48 MiB, regardless of system resolution preferences.
    return std::uint64_t(d.Width)*d.Height<=(48u<<20)/(fp?8u:4u);
}

constexpr char kMotionShader[]=R"(
Texture2D<float4> scene:register(t0);
SamplerState filterClamp:register(s0);
cbuffer Motion:register(b0) {
    float2 focus;
    float2 actor;
    float meter;
    float speed;
    float brake;
    float pulse;
    float aspect;
    float linearScene;
    float invWidth;
    float invHeight;
};
struct Vertex {float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Vertex vs(uint id:SV_VertexID) {
    Vertex o;
    o.uv=float2((id<<1)&2,id&2);
    o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);
    return o;
}
float3 decode(float3 v) {return linearScene>0.5?v:v*v;}
float3 encode(float3 v) {return linearScene>0.5?v:sqrt(saturate(v));}
float4 ps(Vertex i):SV_Target {
    float2 uv=i.uv;
    float2 ray=uv-focus;
    // Keep the reticle, player and native HUD corners unmodified.
    // The entire overlay (menus, particles, text) is composited later.
    float2 axis=abs(uv-0.5)*2;
    float corners=smoothstep(0.40,0.57,axis.x)*smoothstep(0.40,0.58,axis.y);
    float radius=length(axis*float2(1.0,0.84));
    float edges=smoothstep(0.24,0.92,radius);
    float2 protect=clamp(float2(0.59,1.17)*meter,float2(0.092,0.18),float2(0.38,0.72));
    float body=length((uv-actor)*float2(aspect,1.0)/protect);
    float gate=edges*(1-corners)*smoothstep(1.0,1.36,body);
    clip(gate-0.003);
    float4 reference=scene.SampleLevel(filterClamp,uv,0);
    float3 center=decode(reference.rgb);
    // Dark pavement receives more lift than light sky. Limit both the
    // brightening and the radial extent at high speeds and after braking.
    float luma=saturate(dot(center,float3(.2126,.7152,.0722))*(linearScene>0.5?.4:1.0));
    float drive=saturate(speed+brake*.21);
    float stretch=(.013*drive+.033*drive*drive+.006*pulse)*gate;
    float2 delta=ray*stretch;
    float pixels=length(delta/float2(invWidth,invHeight));
    delta*=min(1.0,32.0/max(.01,pixels));
    // End-weighted samples along the path. Never sample previous frames,
    // which would leave an afterimage when the player stops or teleports.
    float3 trail=center*.38;
    trail+=decode(scene.SampleLevel(filterClamp,uv-.18*delta,0).rgb)*.25;
    trail+=decode(scene.SampleLevel(filterClamp,uv-.40*delta,0).rgb)*.18;
    trail+=decode(scene.SampleLevel(filterClamp,uv-.68*delta,0).rgb)*.12;
    trail+=decode(scene.SampleLevel(filterClamp,uv-delta,0).rgb)*.07;
    float gain=gate*((.065-.088*luma)*drive+.095*pulse*(1-luma)-.025*brake);
    float mixWeight=gate*saturate(.90*drive+.2*pulse);
    float3 result=lerp(center,trail,mixWeight)*(1+gain);
    return float4(encode(result),reference.a);
}
)";

bool BuildMotion(Chain& c,ID3D12Resource* bb) {
    if(c.motionScene&&c.motionRoot&&c.motionPso&&c.motionSlot<kSrvDescriptors)return true;
    auto desc=bb->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc.DepthOrArraySize!=1||desc.MipLevels!=1||
       desc.SampleDesc.Count!=1||desc.Width!=c.width||desc.Height!=c.height||desc.Format!=c.format)return false;
    UINT slot=0;
    while(slot<kSrvDescriptors&&c.srvUsed[slot])++slot;
    if(slot==kSrvDescriptors)return false;
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
    D3D12_ROOT_PARAMETER args[2]{};
    args[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    args[0].DescriptorTable={1,&range};
    args[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    args[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    args[1].Constants={0,0,12};
    args[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD=D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC root{2,args,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *blob=nullptr,*error=nullptr;
    HRESULT hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error);
    SafeRelease(error);
    if(FAILED(hr))return false;
    hr=c.device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&c.motionRoot));
    SafeRelease(blob);
    if(FAILED(hr))return false;
    ID3DBlob *vs=nullptr,*ps=nullptr;
    auto compile=[&](const char* entry,const char* target,ID3DBlob** dest){
        HRESULT result=D3DCompile(kMotionShader,sizeof(kMotionShader)-1,nullptr,nullptr,nullptr,entry,target,
                                 D3DCOMPILE_OPTIMIZATION_LEVEL3,0,dest,&error);
        if(error){
            SHVI_LOG("overlay: motion blur shader %s",static_cast<const char*>(error->GetBufferPointer()));
            SafeRelease(error);
        }
        return SUCCEEDED(result);
    };
    bool ok=compile("vs","vs_5_0",&vs)&&compile("ps","ps_5_0",&ps);
    if(ok){
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature=c.motionRoot;
        pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pd.SampleMask=UINT_MAX;
        pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable=TRUE;
        pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.NumRenderTargets=1;pd.RTVFormats[0]=c.format;pd.SampleDesc.Count=1;
        ok=SUCCEEDED(c.device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&c.motionPso)));
    }
    SafeRelease(ps);SafeRelease(vs);
    if(!ok)return false;

    desc.Flags=D3D12_RESOURCE_FLAG_NONE;
    desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Alignment=0;
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    if(FAILED(c.device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,
          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&c.motionScene))))return false;
    auto cpu=c.srvHeap->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr+=SIZE_T(slot)*c.srvSize;
    c.motionGpu=c.srvHeap->GetGPUDescriptorHandleForHeapStart();
    c.motionGpu.ptr+=UINT64(slot)*c.srvSize;
    c.motionSlot=slot;c.srvUsed[slot]=true;
    c.device->CreateShaderResourceView(c.motionScene,nullptr,cpu);
    SHVI_LOG("overlay: motion blur ready, %ux%u format %u, before HUD",c.width,c.height,unsigned(c.format));
    return true;
}

void DrawMotion(Chain& c,ID3D12Resource* bb,D3D12_CPU_DESCRIPTOR_HANDLE rtv,const draw::Item& it){
    // Reserve all state before recording any barriers. A rejected format,
    // PSO or allocation falls back to the unfiltered frame and normal HUD.
    if(!BuildMotion(c,bb)){
        motionAvailable.store(false,std::memory_order_relaxed);
        SafeRelease(c.motionRoot);SafeRelease(c.motionPso);SafeRelease(c.motionScene);
        SHVI_LOG("overlay: motion blur unavailable, keeping the native scene");
        return;
    }
    D3D12_RESOURCE_BARRIER before[]={
        Transition(bb,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE),
        Transition(c.motionScene,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST)
    };
    c.list->ResourceBarrier(2,before);
    c.list->CopyResource(c.motionScene,bb);
    for(auto& barrier:before)std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
    c.list->ResourceBarrier(2,before);
    D3D12_VIEWPORT vp{0,0,float(c.width),float(c.height),0,1};
    D3D12_RECT rect{0,0,LONG(c.width),LONG(c.height)};
    c.list->RSSetViewports(1,&vp);c.list->RSSetScissorRects(1,&rect);
    c.list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
    c.list->SetDescriptorHeaps(1,&c.srvHeap);
    c.list->SetGraphicsRootSignature(c.motionRoot);
    c.list->SetPipelineState(c.motionPso);
    c.list->SetGraphicsRootDescriptorTable(0,c.motionGpu);
    const float params[]={it.x,it.y,it.w,it.h,it.u0,it.v0,it.u1,it.v1,
                          float(c.width)/c.height,c.format==DXGI_FORMAT_R16G16B16A16_FLOAT?1.f:0.f,
                          1.f/c.width,1.f/c.height};
    c.list->SetGraphicsRoot32BitConstants(1,12,params,0);
    c.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c.list->DrawInstanced(3,1,0,0);
}
