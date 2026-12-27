// SPDX-License-Identifier: GPL-3.0-or-later
// Included by overlay_d3d12.cpp. The shared job outlives a pending resize.
// No shader compilation or GPU wait occurs on the Present thread.
static_assert(canvas_mask::maxDepth==draw::DrawList::maskLimit);
static_assert(canvas_mask::noMask==canvas_mask::Packet::none);
struct MaskRenderer {
    canvas_mask::Renderer pipeline;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    std::atomic<int> state{};
};
void MaskWorker(void* arg){
    std::unique_ptr<std::shared_ptr<MaskRenderer>> job(static_cast<std::shared_ptr<MaskRenderer>*>(arg));
    auto& a=**job;
    const bool ok=a.pipeline.initialize(a.device.Get(),a.format);
    a.state.store(ok?1:-1,std::memory_order_release);
    if(!ok)SHVI_LOG("overlay: mask pipeline unavailable");
}
bool PrepareMasks(Chain& c){
    if(!c.masks){
        auto a=std::make_shared<MaskRenderer>();
        a->device=c.device;
        a->format=c.backendFormat;
        auto* job=new(std::nothrow) std::shared_ptr<MaskRenderer>(a);
        if(!job||!SubmitOverlayWork(&MaskWorker,job)){delete job;return false;}
        c.masks=std::move(a);
    }
    return c.masks->state.load(std::memory_order_acquire)==1;
}

struct BindMask {
    const canvas_mask::Renderer* pipeline;
    ID3D12GraphicsCommandList* list;
    D3D12_GPU_VIRTUAL_ADDRESS grids;
    uint32_t head;
    float width,height;
};
void IssueMask(const ImDrawList*,const ImDrawCmd* cmd){
    BindMask d{};
    std::memcpy(&d,cmd->UserCallbackData,sizeof d);
    d.pipeline->bind(d.list,d.grids,d.head,d.width,d.height);
}
class MaskFrame final {
    using Packet=canvas_mask::Packet;
    Packet packet_;
    ID3D12Resource* mapped_{};
    D3D12_GPU_VIRTUAL_ADDRESS gpu_{};
    bool attempted_{},bound_{};
    // The caller retired this buffer's previous fence before entering DrawItems.
    void open(Chain& c,BufferState& b,const draw::Frame& frame){
        attempted_=true;
        if(!PrepareMasks(c))return;
        const auto size=Packet::required(frame);
        if(!size)return;
        if(size>b.maskCapacity){
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=(UINT64(size)+65535u)&~UINT64(65535u);
            desc.Height=1;desc.DepthOrArraySize=1;desc.MipLevels=1;
            desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD};
            Microsoft::WRL::ComPtr<ID3D12Resource> resource;
            if(FAILED(c.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&resource))))return;
            b.maskBuffer.Swap(resource);
            b.maskCapacity=desc.Width;
        }
        gpu_=b.maskBuffer->GetGPUVirtualAddress();
        void* data=nullptr;
        const D3D12_RANGE noRead{0,0};
        if(!gpu_||FAILED(b.maskBuffer->Map(0,&noRead,&data)))return;
        mapped_=b.maskBuffer.Get();
        packet_.attach(data,size);
    }
public:
    MaskFrame()=default;
    MaskFrame(const MaskFrame&)=delete;
    MaskFrame& operator=(const MaskFrame&)=delete;
    ~MaskFrame(){
        if(mapped_){
            const D3D12_RANGE written{0,packet_.written()};
            mapped_->Unmap(0,&written);
        }
    }
    void reset(ImDrawList* dl){
        if(bound_)dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState,nullptr);
        bound_=false;
    }
    bool omit(draw::Item::Kind kind) const noexcept{
        return packet_.head()==Packet::blocked||(packet_.head()!=Packet::none&&kind==draw::Item::Kind::ImageAdd);
    }
    void change(Chain& c,BufferState& b,ImDrawList* dl,const draw::Frame& frame,
                const draw::Item& it,float w,float h){
        const auto old=packet_.head();
        if(it.kind==draw::Item::Kind::MaskPush){
            if(!attempted_&&it.mask)open(c,b,frame);
            packet_.push(it);
        }else packet_.pop();
        const auto head=packet_.head();
        if(head==old)return;
        if(head==Packet::blocked||head==Packet::none){reset(dl);return;}
        BindMask d{&c.masks->pipeline,c.list,gpu_,head,w,h};
        dl->AddCallback(&IssueMask,&d,sizeof d);
        bound_=true;
    }
};
