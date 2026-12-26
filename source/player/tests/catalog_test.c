/* Exercise asynchronous menus without a server.
 * Link catalog.c and resume_store.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include "catalog.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"catalog_test.c:%d: %s\n", __LINE__,#c); exit(1); } } while (0)
#define POLL_UNTIL(c) do { ULONGLONG deadline = GetTickCount64() + 3000; \
    while (!(c)) { CHECK(GetTickCount64() < deadline); catalog_poll(&u); Sleep(1); } } while (0)

static struct ui u;
static struct pv_resume_store store;
static const struct pv_config config = {.base = "https://fixture.invalid"};
static HANDLE release;
int pv_chapters(const struct pv_config *cfg,const char *id,struct pv_chapters *out)
{
    (void)cfg; (void)id; *out=(struct pv_chapters){0}; return 0;
}
static HANDLE release_summary;
static volatile LONG watch_calls, movie_counts, empty_counts, unavailable_counts;
static int watch_error=PV_OFFLINE;
static int hold(void) { return WaitForSingleObject(release, 5000) == WAIT_OBJECT_0; }

int pv_usable_config(const struct pv_config *cfg) { return cfg && cfg->base[0]; }
const char *pv_error_text(int error) { (void)error; return "Fixture"; }

int pv_video_libraries(const struct pv_config *cfg, int offset, struct pv_page *out)
{
    CHECK(cfg && hold() && (offset == 0 || offset == 4));
    if (offset == 4) {
        *out = (struct pv_page){.count = 4, .total = 8, .items = {
            {.id = "2", .kind = PV_MOVIE}, {.id = "2", .kind = PV_MOVIE},
            {.id = "3", .kind = PV_SHOW}, {.id = "4", .kind = PV_SHOW}}};
    } else {
        *out = (struct pv_page){.count = 1, .total = 1,
                                .items = {{.id = "2", .title = "Library", .kind = PV_MOVIE}}};
    }
    return PV_OK;
}

int pv_library_count(const struct pv_config *cfg, const char *id, enum pv_item_kind kind, int *total)
{
    CHECK(cfg && total);
    if (kind == PV_MOVIE) {
        CHECK(!strcmp(id, "2"));
        LONG call = InterlockedIncrement(&movie_counts);
        CHECK(WaitForSingleObject(release_summary, 5000) == WAIT_OBJECT_0);
        *total = call == 1 ? 17 : 124;
    } else if (!strcmp(id, "3")) {
        CHECK(kind == PV_SHOW);
        InterlockedIncrement(&empty_counts);
        *total = 0;
    } else {
        CHECK(kind == PV_SHOW && !strcmp(id, "4"));
        InterlockedIncrement(&unavailable_counts);
        return PV_OFFLINE;
    }
    return PV_OK;
}

int pv_search(const struct pv_config *cfg, const char *query, int offset, struct pv_page *out)
{
    CHECK(cfg && !strcmp(query, "Query") && !offset);
    *out = (struct pv_page){.count = 1, .total = 1,
                            .items = {{.id = "50", .kind = PV_MOVIE, .title = "Match"}}};
    return PV_OK;
}

int pv_library_items(const struct pv_config *cfg, const char *id, enum pv_item_kind kind,
                     int offset, struct pv_page *out)
{
    CHECK(cfg && !strcmp(id, "2") && kind == PV_MOVIE && offset == 4);
    *out = (struct pv_page){.count = 4, .total = 8, .items = {
        {.title = "Movie", .thumb = "a"}, {.thumb = "b"}, {.thumb = "c"}, {.thumb = "d"}}};
    return PV_OK;
}

int pv_children(const struct pv_config *cfg, const char *id, enum pv_item_kind kind,
                int offset, struct pv_page *out)
{
    CHECK(cfg && !strcmp(id, "3") && kind == PV_EPISODE && !offset);
    *out = (struct pv_page){.count = 1, .total = 1,
                            .items = {{.id = "4", .kind = PV_EPISODE, .thumb = "e"}}};
    return PV_OK;
}

int load_cover(const struct pv_config *cfg, const char *path, uint8_t *out)
{
    CHECK(cfg && (*path != 'a' || hold()));
    memset(out, *path, COVER_BYTES);
    return 0;
}

int pv_next_episode(const struct pv_config *cfg, const struct pv_episode_position *at,
                    const struct pv_item *item, struct pv_episode_next *next)
{
    CHECK(cfg && item->kind == PV_EPISODE && (at->episode_index != 0 || hold()));
    *next = (struct pv_episode_next){.position = *at, .episode = *item};
    ++next->position.episode_index;
    ++next->episode.id[0];
    return PV_OK;
}

int pv_plex_continue(const struct pv_config *cfg, int offset, struct pv_watch_page *watch)
{
    CHECK(cfg && !offset);
    LONG call = InterlockedIncrement(&watch_calls);
    if (call <= 2) {
        CHECK(WaitForSingleObject(release_summary, 5000) == WAIT_OBJECT_0);
        *watch = (struct pv_watch_page){.page = {.count = 1, .total = 1, .items = {
            {.id = "42", .title = "Movie", .kind = PV_MOVIE, .duration_ms = 90000,
             .resume_seconds = call == 1 ? 11 : 34}}}};
        return PV_OK;
    }
    return watch_error;
}

int main(void)
{
    release = CreateEventW(NULL, TRUE, FALSE, NULL);
    release_summary = CreateEventW(NULL, TRUE, FALSE, NULL);
    CHECK(release && release_summary);
    /* Hold the old library, first movie poster and first episode lookup
     * until after all three newer results have been rendered. */
    catalog_load(&u, &config, &store);
    CHECK(u.loading);
    *location(&u) = (struct location){.kind = MOVIES, .parent.id = "2", .offset = 4, .row = 8};
    catalog_load(&u, &config, &store);
    POLL_UNTIL(u.has_cover[3]);
    CHECK(!u.error && !u.loading && location(&u)->row == 3 && !u.has_cover[0]);
    CHECK(u.has_cover[1] && u.has_cover[2] && u.covers[3][0] == 'd');
    *location(&u) = (struct location){.kind = EPISODES, .parent.id = "3"};
    catalog_load(&u, &config, &store);
    POLL_UNTIL(u.has_cover[0]);
    CHECK(u.covers[0][0] == 'e' && !u.has_cover[1]);
    u.selected = u.page.items[0];
    u.current = (struct pv_episode_position){.show_id = "2", .season = {.id = "3", .kind = PV_SEASON}};
    catalog_next(&u, &config);
    strcpy(u.selected.id, "6");
    u.current.episode_index = 2;
    catalog_next(&u, &config);
    POLL_UNTIL(u.next_ready);
    CHECK(u.next_ready == 1 && !strcmp(u.next.id, "7") && catalog_next_position()->episode_index == 3);
    SetEvent(release);
    for (int i = 0; i < 20; ++i) { Sleep(1); CHECK(!catalog_poll(&u)); }
    CHECK(!strcmp(u.next.id, "7") && !strcmp(u.page.items[0].id, "4") && u.covers[0][0] == 'e');
    *location(&u) = (struct location){.kind = LIBRARIES, .row = 4};
    catalog_load(&u, &config, &store);
    POLL_UNTIL(!u.loading);
    CHECK(location(&u)->row == 1 && !strcmp(u.page.items[0].title, "Library"));
    POLL_UNTIL(movie_counts == 1 && watch_calls == 1);
    CHECK(!u.page.items[0].count_known && !u.continuing.id[0]);

    // Both home requests are held. Catalog navigation must remain independent.
    *location(&u) = (struct location){.kind = SEARCH, .parent.title = "Query"};
    catalog_load(&u, &config, &store);
    POLL_UNTIL(!u.loading);
    CHECK(!u.error && !strcmp(u.page.items[0].title, "Match"));
    *location(&u) = (struct location){.kind = LIBRARIES, .offset = 4};
    catalog_load(&u, &config, &store);
    POLL_UNTIL(!u.loading);
    CHECK(!u.page.items[0].count_known && !u.continuing.id[0]);
    SetEvent(release_summary);
    // The old page shares an ID with the new one. No stale result may appear.
    ULONGLONG deadline = GetTickCount64() + 3000;
    while (!u.page.items[0].count_known || !u.page.items[2].count_known ||
           !u.continuing.id[0] || !unavailable_counts) {
        CHECK(GetTickCount64() < deadline);
        catalog_poll(&u);
        CHECK(u.page.items[0].item_count != 17 && u.continuing.resume_seconds != 11);
        Sleep(1);
    }
    CHECK(!u.error && !u.loading && u.page.items[0].item_count == 124);
    CHECK(u.page.items[1].count_known && u.page.items[1].item_count == 124);
    CHECK(u.page.items[2].item_count == 0 && !u.page.items[3].count_known);
    CHECK(u.continuing.resume_seconds == 34 && u.continuing.duration_ms == 90000);
    CHECK(movie_counts == 2 && empty_counts == 1 && unavailable_counts == 1 && watch_calls == 2);

    *location(&u) = (struct location){.kind = WATCH};
    strcpy(u.selected.title, "Test episode");
    CHECK(pv_resume_put(&store, config.base, &u.selected, &u.current, 67));
    watch_error=PV_AUTH;
    catalog_load(&u, &config, &store);
    CHECK(!u.continuing.id[0]);
    POLL_UNTIL(!u.loading);
    CHECK(!u.local && u.error == PV_AUTH && !u.page.count);
    watch_error=PV_OFFLINE;
    catalog_load(&u, &config, &store);
    store.count = 0;
    POLL_UNTIL(!u.loading);
    CHECK(u.local && !u.error && u.page.items[0].resume_seconds == 67 && u.positions[0].episode_index == 2);
    catalog_load(&u, &config, &store);
    POLL_UNTIL(!u.loading);
    CHECK(!u.local && u.error == PV_OFFLINE && !u.page.count);
    catalog_load(&u, NULL, &store);
    CHECK(!u.loading && u.error == PV_CONFIG);
    catalog_load(&u, &config, &store);
    catalog_cancel();
    CHECK(catalog_finish());
    CHECK(!catalog_poll(&u));
    CloseHandle(release);
    CloseHandle(release_summary);
    puts("Asynchronous Plex pages, posters, Continue Watching and next episode passed.");
    return 0;
}
