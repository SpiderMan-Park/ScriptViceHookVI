// SPDX-License-Identifier: GPL-3.0-or-later
// Included by overlay_d3d12.cpp. Add to the actual pixels below the current
// draw command. ONE+ONE with MAX alpha alone would lose the alpha of two
// overlapping lights. Copy only the affected rectangle on the direct queue.
struct Lighting {
    ID3D12Device* device{};
    ID3D12RootSignature* root{};
    ID3D12PipelineState* pso{};
    ID3D12Resource* under{};
    UINT width{},height{};
    DXGI_FORMAT format{};
    std::atomic<int> state{}; // 0 building, 1 ready, -1 unavailable
    ~Lighting(){
        SafeRelease(under);
        SafeRelease(pso);
        SafeRelease(root);
        SafeRelease(device);
    }
};
constexpr char kLightShader[]=R"(
Texture2D<float4> picture : register(t0);
Texture2D<float4> under : register(t1);
cbuffer Draw : register(b0) {
    float4 rect;
    float4 uv;
    float4 gain;
};
float4 vs(uint id:SV_VertexID) : SV_Position {
    return float4(float2((id<<1)&2,id&2)*float2(2,-2)+float2(-1,1),0,1);
}
float3 premul(int2 xy) {
    float4 t=picture.Load(int3(xy,0));
    return t.rgb*t.a;
}
float4 ps(float4 pos:SV_Position) : SV_Target {
    uint w,h;
    picture.GetDimensions(w,h);
    float2 pixel=(pos.xy-rect.xy)/rect.zw;
    float2 coord=lerp(uv.xy,uv.zw,pixel)*float2(w,h)-.5;
    coord=clamp(coord,round(uv.xy*float2(w,h)),round(uv.zw*float2(w,h))-1);
    int2 p=int2(coord);
    int2 q=min(p+1,int2(w,h)-1);
    float2 t=frac(coord);
    float3 sampleColor=lerp(lerp(premul(p),premul(int2(q.x,p.y)),t.x),
                            lerp(premul(int2(p.x,q.y)),premul(q),t.x),t.y);
    float4 base=under.Load(int3(int2(pos.xy),0));
    float3 sum=saturate(base.rgb+floor(sampleColor*gain.rgb*255+.5)/255);
    return float4(sum,max(base.a,max(sum.x,max(sum.y,sum.z))));
}
)";
bool BuildLighting(Lighting& a){
    D3D12_DESCRIPTOR_RANGE ranges[2]{};
    D3D12_ROOT_PARAMETER args[3]{};
    for(UINT i=0;i<2;++i){
        ranges[i]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,i,0,0};
        args[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        args[i].DescriptorTable={1,&ranges[i]};
        args[i].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    }
    args[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    args[2].Constants={0,0,12};
    args[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd{3,args,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *root=nullptr,*vs=nullptr,*ps=nullptr;
    if(FAILED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&root,nullptr)))return false;
    auto hr=a.device->CreateRootSignature(0,root->GetBufferPointer(),root->GetBufferSize(),IID_PPV_ARGS(&a.root));
    SafeRelease(root);
    if(FAILED(hr))return false;
    auto shader=[](const char* entry,const char* model,ID3DBlob** target){
        ID3DBlob* error=nullptr;
        const auto result=D3DCompile(kLightShader,sizeof(kLightShader)-1,nullptr,nullptr,nullptr,
            entry,model,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,target,&error);
        if(error){
            SHVI_LOG("overlay: additive shader: %s",static_cast<const char*>(error->GetBufferPointer()));
            SafeRelease(error);
        }
        return SUCCEEDED(result);
    };
    if(shader("vs","vs_5_0",&vs)&&shader("ps","ps_5_0",&ps)){
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature=a.root;
        pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable=TRUE;
        pd.SampleMask=UINT_MAX;
        pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.NumRenderTargets=1;
        pd.RTVFormats[0]=a.format;
        pd.SampleDesc.Count=1;
        hr=a.device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&a.pso));
    }else hr=E_FAIL;
    SafeRelease(vs);
    SafeRelease(ps);
    if(FAILED(hr))return false;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=a.width;
    desc.Height=a.height;
    desc.DepthOrArraySize=1;
    desc.MipLevels=1;
    desc.Format=a.format;
    desc.SampleDesc.Count=1;
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
    return SUCCEEDED(a.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&a.under)));
}
void LightingWorker(void* ptr){
    std::unique_ptr<std::shared_ptr<Lighting>> job(static_cast<std::shared_ptr<Lighting>*>(ptr));
    auto& light=**job;
    bool ok=false;
    try{ok=BuildLighting(light);}catch(...){}
    light.state.store(ok?1:-1,std::memory_order_release);
    if(!ok)SHVI_LOG("overlay: additive pipeline unavailable");
}
bool PrepareLighting(Chain& c){
    if(!c.allowLighting)return false;
    if(!c.lighting){
        auto a=std::make_shared<Lighting>();
        a->device=c.device;
        a->device->AddRef();
        a->format=c.backendFormat;
        a->width=c.width;
        a->height=c.height;
        auto* job=new(std::nothrow) std::shared_ptr<Lighting>(a);
        if(!job||!SubmitOverlayWork(&LightingWorker,job)){delete job;return false;}
        c.lighting=std::move(a);
        return false;
    }
    if(c.lighting->state.load(std::memory_order_acquire)!=1)return false;
    if(c.lightingSlot==kNoSlot){
        UINT slot=1;
        while(slot<kSrvDescriptors&&c.srvUsed[slot])++slot;
        if(slot==kSrvDescriptors)return false;
        c.srvUsed[slot]=true;
        c.lightingSlot=slot;
        auto cpu=c.srvHeap->GetCPUDescriptorHandleForHeapStart();
        cpu.ptr+=SIZE_T(slot)*c.srvSize;
        c.device->CreateShaderResourceView(c.lighting->under,nullptr,cpu);
    }
    return true;
}
// Owned by ImGui's current CPU command buffer only. The resource and
// descriptor remain attached to the chain until WaitAll permits a resize.
struct LightDraw {
    Chain* chain;
    ID3D12Resource* target;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv;
    D3D12_GPU_DESCRIPTOR_HANDLE picture;
    D3D12_RECT area;
    float args[12];
};
void IssueLight(const ImDrawList*,const ImDrawCmd* cmd){
    LightDraw d{};
    std::memcpy(&d,cmd->UserCallbackData,sizeof d);
    auto& c=*d.chain;
    auto& a=*c.lighting;
    auto* list=c.list;
    list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
    D3D12_RESOURCE_BARRIER barriers[]={
        Transition(d.target,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE),
        Transition(a.under,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST)};
    list->ResourceBarrier(2,barriers);
    const D3D12_BOX box{UINT(d.area.left),UINT(d.area.top),0,UINT(d.area.right),UINT(d.area.bottom),1};
    D3D12_TEXTURE_COPY_LOCATION from{d.target,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
    D3D12_TEXTURE_COPY_LOCATION to{a.under,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
    list->CopyTextureRegion(&to,box.left,box.top,0,&from,&box);
    for(auto& b:barriers)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
    list->ResourceBarrier(2,barriers);
    list->OMSetRenderTargets(1,&d.rtv,FALSE,nullptr);
    list->SetGraphicsRootSignature(a.root);
    list->SetPipelineState(a.pso);
    auto gpu=c.srvHeap->GetGPUDescriptorHandleForHeapStart();
    gpu.ptr+=UINT64(c.lightingSlot)*c.srvSize;
    list->SetGraphicsRootDescriptorTable(0,d.picture);
    list->SetGraphicsRootDescriptorTable(1,gpu);
    list->SetGraphicsRoot32BitConstants(2,12,d.args,0);
    list->RSSetScissorRects(1,&d.area);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3,1,0,0);
}
void DrawLight(Chain& c,ImDrawList* dl,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
               D3D12_GPU_DESCRIPTOR_HANDLE picture,const draw::Item& it,canvas_math::UV uv,float w,float h){
    auto bound=[](float n,float size){return LONG(std::clamp(std::ceil(n*size-.5f),0.f,size));};
    D3D12_RECT area{bound(it.x,w),bound(it.y,h),bound(it.x+it.w,w),bound(it.y+it.h,h)};
    if(area.right<=area.left||area.bottom<=area.top||!PrepareLighting(c))return;
    const float gain=canvas_math::strength(it.rgba)/255.f;
    LightDraw d{&c,target,rtv,picture,area,{it.x*w,it.y*h,it.w*w,it.h*h,uv.u0,uv.v0,uv.u1,uv.v1,
        float(it.rgba>>24)*gain,float((it.rgba>>16)&255)*gain,float((it.rgba>>8)&255)*gain,0}};
    dl->AddCallback(&IssueLight,&d,sizeof d);
    dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState,nullptr);
}
