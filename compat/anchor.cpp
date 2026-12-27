// SPDX-License-Identifier: GPL-3.0-or-later
// No entry point, memory writes, worker threads, or duplicate plugin state.
static_assert(sizeof(void*)==8);
#define SHVI_VH_ENTRY(name, target) __pragma(comment(linker, "/EXPORT:" #name "=ScriptHookVI." #target))
#include "../src/core/vice_exports.inc"
#undef SHVI_VH_ENTRY
