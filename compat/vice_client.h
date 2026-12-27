// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <vise.h>
#include <cstdint>
#include <cstring>
namespace shvi::client {
using Key=void(*)(DWORD,WORD,BYTE,BOOL,BOOL,BOOL,BOOL);
constexpr std::uint32_t protocol=0x120003;
struct Link {
    std::uint32_t size, revision;
    vise_status_t (*attach)(const vise_host_api_v1*,HMODULE,HMODULE,Key);
    void (*turn)(const vise_host_api_v1*);
    void (*beforeReload)(const vise_host_api_v1*);
    bool (*detach)(const vise_host_api_v1*);
    Key onKey;
};
using GetLink=const Link*(*)(std::uint32_t);
static_assert(sizeof(Link)==48 && sizeof(vise_native_ctx_v1)==304);
template<class Func> Func symbol(HMODULE module,const char* name) noexcept{
    const FARPROC p=module?GetProcAddress(module,name):nullptr;
    static_assert(sizeof(p)==sizeof(Func));
    Func f; std::memcpy(&f,&p,sizeof(f));return f;
}
inline HMODULE moduleAt(const void* pc) noexcept{
    HMODULE out=nullptr;
    if(pc)GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(pc),&out);
    return out;
}
inline bool accepts(const vise_host_api_v1* h) noexcept {
    // The prefix is the VISE 1.1 ABI, 1.10 appends callbacks past it.
    return vise_host_compatible(h) && h->abi_minor>=10 && h->ctx &&
           h->register_tick && h->unregister_tick && h->invoke_native && h->query_capability;
}
} // namespace shvi::client
