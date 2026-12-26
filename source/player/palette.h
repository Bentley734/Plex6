// SPDX-License-Identifier: GPL-3.0-or-later
// Colors are RGB. Only UI drawing consumes these values.
#pragma once
struct palette {
    const char *name, *description;
    unsigned bg, panel, panel2, raised, edge;
    unsigned text, muted, dim, accent, secondary;
    unsigned focus1, focus2, ink, ink2, logo;
};
static const struct palette styles[THEME_COUNT]={
    [THEME_SUNSET]={"Sunset","Warm skies and coral glass",
        0x0b1020,0x24253f,0x25233e,0x443f5d,0x8986b1,
        0xf5f6fb,0xb5bfd9,0xb9b5c9,0x73e4d1,0xffad79,
        0xffbe67,0xff59b0,0x12172b,0x522d47,0xefaf00},
    [THEME_PLEX]={"Plex","Charcoal and Plex gold",
        0x101013,0x202023,0x1b1b1e,0x373738,0x656565,
        0xffffff,0xc0c0c1,0xc6c6c7,0xffc145,0xffb732,
        0xffc24a,0xe5a00d,0x121112,0x392600,0xe5a00d},
    [THEME_MINIMAL]={"Minimal","White on pure black",
        0,0,0,0x131313,0x808080,
        0xffffff,0xeeeeee,0xe0e0e0,0xffffff,0xffffff,
        0xffffff,0xffffff,0,0x191919,0xffffff},
    [THEME_NIGHT]={"Vice Nights","Neon on the waterfront",
        0x06051a,0x11122e,0x1e1032,0x302049,0x9964cc,
        0xfaf7ff,0xc6bfe5,0xcac4e9,0x56f5fd,0xff89ca,
        0xff97d5,0xfe50a8,0x190926,0x47173f,0xff5eb3}
};
static const struct palette *style;
#define BG       (style->bg)
#define WHITE    (style->text)
#define MUTED    (style->muted)
#define TEXT_DIM (style->dim)
#define EDGE     (style->edge)
#define PEACH    (style->secondary)
#define SEA      (style->accent)
#define GOLD     (style->focus1)
#define HOT      (style->focus2)
#define INK      (style->ink)
#define INK_DIM  (style->ink2)
static int is_theme(enum theme_id id) {return style==&styles[id];}
static unsigned button_color(unsigned color) {
    return is_theme(THEME_MINIMAL)?WHITE:color;
}
