/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "shvi.h"
#define SHVI_MENU_SERVICE "shvi.menu"
#define SHVI_MENU_ABI_MAJOR 1u
enum shvi_menu_kind { SHVI_ACTION, SHVI_TOGGLE, SHVI_CHOICE, SHVI_SLIDER, SHVI_LINK, SHVI_INFO };
typedef void (*shvi_menu_fn)(int page,int item,int value,void* context);
typedef struct shvi_menu_item {
    uint32_t size;
    int kind;
    const char *label,*options;
    int value,minimum,maximum,step,link;
    shvi_menu_fn callback;
    void* context;
} shvi_menu_item;
/* Zero-based items. Use UTF-8 and separate choices with LF. Links reference
 * another page of the same owner. Callbacks run on a later tick without
 * yielding. Unloading the owner removes all its pages and pending events.
 * page_info, item_info and item_add return -1 on failure. item_info returns kind. */
typedef struct shvi_menu_v1 {
    uint32_t size;
    uint16_t abi_major,abi_minor;
    int (*page_add)(void*,const char*);
    int (*item_add)(int,const shvi_menu_item*);
    int (*item_set)(int,int,int);
    int (*page_open)(int);
    uint32_t (*revision)(void);
    int (*list)(int*,int);
    int (*page_info)(int,char*,int);
    int (*item_info)(int,int,shvi_menu_item*,char*,int,char*,int);
    int (*use)(int,int,int);
    int (*take_open)(void);
} shvi_menu_v1;
