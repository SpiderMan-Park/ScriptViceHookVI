// Offline single-title database. Each process checks the identifiers against its own image.
#pragma once
#include "native_table.h"
namespace shvi::db {
struct Catalog {
    NativeTable table;
    std::unordered_map<std::uint64_t,std::uint64_t> toId, toName;
    std::string error;
    bool Valid()const { return error.empty() && table.natives.size()==6829; }
    std::uint64_t Id(std::uint64_t key)const;
    std::uint64_t Normalize(std::uint64_t key)const;
    Catalog();
};
const Catalog& Embedded();
}

