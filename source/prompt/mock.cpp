// SPDX-License-Identifier: GPL-3.0-or-later
// Offline fixture only. Built in build/test and never installed.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <game_ui.hpp>
#include <cstring>

namespace {
vise_host_api_v1 host{};
vise_tick_fn tick{};
vise_plugin_shutdown_fn shutdownPlugin{};
void* user{};
bool menu{},phone{},edge{},lost{},error{},shortTable{},overlay{};
uint32_t shown{}, nextId{100};
uint32_t presses{}, hides{}, registrations{};
vise_status_t VISE_CALL target(void*,vise_target_image_info_v1* info) {
    info->build={"1.0.2.1",7};
    return VISE_OK;
}
vise_status_t VISE_CALL attach(void*,vise_tick_fn fn,void* value,vise_handle_t* handle) {
    tick=fn; user=value; *handle={42,1}; return VISE_OK;
}
vise_status_t VISE_CALL detach(void*,vise_handle_t handle) {
    if (handle.id!=42 || handle.generation!=1) error=true;
    tick=nullptr; return VISE_OK;
}
vise_status_t VISE_CALL menuOpen(void*,int32_t* p) { *p=menu; return VISE_OK; }
vise_status_t VISE_CALL phoneOpen(void*,int32_t* p) { *p=phone; return VISE_OK; }
vise_status_t VISE_CALL phoneState(void*,vise_gameui_phone_state_v1* p) {
    if (p->size!=sizeof(*p)) error=true;
    p->native_overlay_busy=overlay; return VISE_OK;
}
vise_status_t VISE_CALL show(void*,const char* label,uint32_t button,uint32_t* out) {
    if (shown || strcmp(label,"Watch Plex6") || button!=0xE3BF959B) error=true;
    *out=shown=nextId++; ++registrations; return VISE_OK;
}
vise_status_t VISE_CALL valid(void*,uint32_t id,int32_t* p) {
    if (id!=shown || !id) error=true;
    *p=!lost; return VISE_OK;
}
vise_status_t VISE_CALL pressed(void*,uint32_t id,int32_t* p) {
    if (id!=shown || !id || lost) error=true;
    *p=edge; ++presses; return VISE_OK;
}
vise_status_t VISE_CALL hide(void*,uint32_t id) {
    if (id!=shown || !id) error=true;
    shown=0; ++hides; return VISE_OK;
}
}
extern "C" __declspec(dllexport) int VISE_CALL vise_core_get_gameui_api(void* out,uint32_t size) {
    if (size!=sizeof(vise_gameui_api_v1)) return 0;
    vise_gameui_api_v1 ui{};
    ui.size=shortTable?688:sizeof(ui); ui.version=1; ui.ctx=&host; ui.available=1;
    ui.prompt_show_for=show; ui.prompt_pressed=pressed; ui.prompt_hide=hide;
    ui.prompt_shown=valid; ui.phone_is_open=phoneOpen; ui.phone_screen_state=phoneState;
    memcpy(out,&ui,sizeof(ui)); return 1;
}
extern "C" __declspec(dllexport) int __stdcall fixture(int action) {
    if (action==100 || action==101) {
        shortTable=action==101;
        auto plugin=GetModuleHandleW(L"Plex6TV.asi");
        if (!plugin || !GetDesktopWindow()) return -1;
        auto init=reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(plugin,"vise_plugin_init"));
        shutdownPlugin=reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(plugin,"vise_plugin_shutdown"));
        if (!init || !shutdownPlugin) return -2;
        host.size=sizeof host; host.abi_major=VISE_ABI_MAJOR; host.abi_minor=VISE_ABI_MINOR;
        host.register_tick=attach; host.unregister_tick=detach; host.target_image=target; host.is_menu_open=menuOpen;
        vise_plugin_info_v1 info{};
        if (init(&host,&info)!=VISE_OK || !tick || !info.name.data ||
            strcmp(info.name.data,"Plex6TV")) return -3;
        action=0;
    }
    if (action==200) {
        shutdownPlugin(&host);
        return (tick || shown || error || hides!=registrations) ? -4 : int(presses);
    }
    edge=(action&1)!=0; menu=(action&2)!=0; phone=(action&4)!=0; lost=(action&8)!=0;
    overlay=(action&16)!=0;
    tick(user,0.016);
    return error?-5:int(shown!=0);
}
