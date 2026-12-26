// SPDX-License-Identifier: GPL-3.0-or-later
// Plex6 0.2.10. Only VISE's script tick touches the game's prompt manager.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <game_ui.hpp>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace {
constexpr uint32_t contextX = 0xE3BF959B; // VISE game_ui_runtime.hpp, INPUT_CONTEXT_X
constexpr uint64_t expiry = 800;
constexpr auto required = offsetof(vise_gameui_api_v1, prompt_shown) + sizeof(void*);
static_assert(required == 704 && sizeof(void*) == 8);
struct alignas(8) Mail {
    volatile LONG64 enabledAt, pressedAt, busyUntil;
};
static_assert(sizeof(Mail) == 24 && offsetof(Mail,busyUntil) == 16);

struct Runtime {
    const vise_host_api_v1* host{};
    vise_gameui_api_v1 ui{};
    vise_handle_t tickId{};
    Mail* mail{};
    HANDLE mapping{};
    uint32_t id{};
    uint64_t retry{}, shownAt{};
    bool reported{}, withdrawing{}, loggedFailure{};
    void log(const char* s) const {
        if (host->log) host->log(host->ctx, VISE_LOG_INFO, {s, std::strlen(s)});
    }
    bool bind() {
        vise_target_image_info_v1 image{};
        image.size = sizeof image;
        if (host->target_image(host->ctx, &image) != VISE_OK || !image.build.data ||
            std::string_view(image.build.data, image.build.len) != "1.0.2.1") return false;
        auto core = GetModuleHandleW(L"vise_core.dll");
        if (!core) return false;
        using Fetch = int(VISE_CALL*)(void*, uint32_t);
        auto fetch = reinterpret_cast<Fetch>(GetProcAddress(core, "vise_core_get_gameui_api"));
        vise_gameui_api_v1 copy{};
        if (!fetch || !fetch(&copy, sizeof copy) || !copy.available || !copy.ctx ||
            copy.version != VISE_GAMEUI_API_VERSION || copy.size < required ||
            !copy.prompt_show_for || !copy.prompt_pressed || !copy.prompt_hide || !copy.prompt_shown)
            return false;
        wchar_t name[64];
        if (swprintf_s(name,L"Local\\Plex6.TV.2.%lu",GetCurrentProcessId()) < 0) return false;
        auto h = CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Mail),name);
        if (!h) return false;
        mail = static_cast<Mail*>(MapViewOfFile(h,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(Mail)));
        if (!mail) { CloseHandle(h); return false; }
        mapping = h;
        InterlockedExchange64(&mail->enabledAt,0);
        InterlockedExchange64(&mail->pressedAt,0);
        ui = copy;
        log("Plex6 0.2.10 ready for Jason's TV (Watch Plex6, context X)");
        return true;
    }
    void hide() {
        if (!id) return;
        withdrawing = true;
        const auto rc = ui.prompt_hide(ui.ctx,id);
        if (rc == VISE_OK || rc == VISE_ERR_NOT_FOUND) {
            id = 0;
            withdrawing = false;
        }
    }
    bool occupied() const {
        int32_t open = 0;
        if (host->is_menu_open &&
            (host->is_menu_open(host->ctx,&open) != VISE_OK || open)) return true;
        if (ui.phone_is_open && ui.phone_is_open(ui.ctx,&open) == VISE_OK && open) return true;
        vise_gameui_phone_state_v1 phone{};
        phone.size = sizeof phone;
        return ui.phone_screen_state && ui.phone_screen_state(ui.ctx,&phone)==VISE_OK &&
            phone.native_overlay_busy;
    }
    bool allowed(uint64_t now) const {
        const auto last = static_cast<uint64_t>(InterlockedCompareExchange64(&mail->enabledAt,0,0));
        return last && now>=last && now-last<=expiry;
    }
    void step(uint64_t now) {
        if (!mail) {
            if (now < retry) return;
            if (!bind()) {
                if (!loggedFailure) log("Native prompt waiting for a compatible VISE game UI");
                loggedFailure = true;
                retry = now+3000;
                return;
            }
            retry = 0;
        }
        // Publish this even when the native option is hidden. The controller
        // shortcuts must yield to GameDeVIce and to other handset apps too.
        if (occupied()) {
            InterlockedExchange64(&mail->busyUntil,static_cast<LONG64>(now+300));
            InterlockedExchange64(&mail->pressedAt,0);
            hide();
            return;
        }
        if (withdrawing || !allowed(now)) { hide(); return; }
        if (now < retry) return;
        if (!id) {
            uint32_t prompt = 0;
            if (ui.prompt_show_for(ui.ctx,"Watch Plex6",contextX,&prompt) != VISE_OK || !prompt) {
                if (!loggedFailure) log("Watch Plex6 unavailable on this tick, retrying");
                loggedFailure = true;
                retry = now+500;
                return;
            }
            id = prompt;
            shownAt = now;
            if (!reported) log("Registered Watch Plex6 with the game prompt manager");
            reported = true;
            return;
        }
        int32_t valid = 0, pressed = 0;
        if (ui.prompt_shown(ui.ctx,id,&valid) != VISE_OK || !valid ||
            ui.prompt_pressed(ui.ctx,id,&pressed) != VISE_OK) {
            // A prompt can disappear with the script owning it.
            hide();
            retry = now+200;
            return;
        }
        // Ignore edges carried into the first frames of a new option.
        if (pressed && now-shownAt >= 120 && allowed(now)) {
            hide();
            InterlockedExchange64(&mail->pressedAt,static_cast<LONG64>(now));
            retry = now+1000;
            log("Watch Plex6 selected");
        }
    }
    void stop() {
        if (!mail) return;
        InterlockedExchange64(&mail->enabledAt,0);
        InterlockedExchange64(&mail->pressedAt,0);
        hide();
        UnmapViewOfFile(mail);
        CloseHandle(mapping);
        mail = nullptr;
    }
};
Runtime state;
void VISE_CALL tick(void* user,double) noexcept {
    static_cast<Runtime*>(user)->step(GetTickCount64());
}
}

#define VIEW(s) {s,sizeof(s)-1}
VISE_PLUGIN_ENTRY(const vise_host_api_v1* api, vise_plugin_info_v1* info) {
    if (!info || !vise_host_compatible(api) || !api->register_tick ||
        !api->unregister_tick || !api->target_image) return VISE_ERR_ABI_MISMATCH;
    if (state.host) return VISE_ERR_ALREADY_REGISTERED;
    *info = {sizeof(*info),VISE_ABI_MAJOR,VISE_ABI_MINOR,VIEW("Plex6TV"),VIEW("0.2.10"),VIEW("Plex6")};
    state.host = api;
    const auto rc = api->register_tick(api->ctx,tick,&state,&state.tickId);
    if (rc != VISE_OK) state = Runtime{};
    return rc;
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* api) {
    if (!api || state.host != api) return;
    api->unregister_tick(api->ctx,state.tickId);
    state.stop();
    state = Runtime{};
}
