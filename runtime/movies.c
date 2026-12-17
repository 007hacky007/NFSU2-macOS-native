/* movies.c - how the game's movies (FMVs) are shown: framing and subtitles.
 *
 * Framing, NFSU2_MOVIE=fit|fill|stretch (default fit, as the original game):
 *   the game draws a movie as one quad in the 4:3 HUD space (sub_00536960 ->
 *   sub_0051a1c0; its extents -0.5..0.5 are the last four pushes before the
 *   call, the hook at 0x536a42, 0x536a32 in the North American build).  com.c
 *   shows the HUD space in the 4:3 middle of a wider screen, so the movie is
 *   pillarboxed (fit).  Fill widens the quad so the movie covers the screen,
 *   keeping its aspect (top and bottom are cut off); stretch widens it to the
 *   screen's edges without keeping the aspect.
 *
 * Subtitles, NFSU2_SUBTITLES=1 (default off, as the original game):
 *   the game's subtitle check (sub_0050d350, used for the front end's movies
 *   and the next in-game one, and its copy in InGamePlayMovie's constructor,
 *   sub_00553940) shows the SUBTITLES/<movie> lines by the game's territory
 *   ([0x7fa73c], overrides.c region_install), not by its language: in
 *   territories 2 and 5 for every language but English, in 4 and 12 for all.
 *   Both v1.2 executables are territory 6 (European) or 0 (North American),
 *   so they never show them.  With NFSU2_SUBTITLES=1 the last of the
 *   territory tests, "== 12" (0x50d388 in both builds, 0x553a72; 0x553a62),
 *   is made true when the language's text has the movies' lines whole: the
 *   PSA's first line ("Hi, I'm Brooke Burke") and a story line that the
 *   retail English text cuts off at its first apostrophe ("But if you").
 *   That is the Dutch, Swedish, Danish, Korean, Chinese, Japanese and Thai
 *   text, and English with a text that has the whole lines (a language
 *   pack).  The dubbed French, German, Italian and Spanish texts leave the
 *   lines their dubs speak empty, so they stay without subtitles (the game
 *   would still draw an empty line's bar).
 *
 * Ported from th0mk's nfsu2-web runtime/widescreen.c and runtime/language.c
 * (MIT). */
#include "cpu.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

float com_aspfix(void);

enum { MOV_FIT, MOV_FILL, MOV_STRETCH };
static int g_init, g_movie = MOV_FIT, g_subtitles;
static unsigned long g_framed, g_shown;

static void movies_init(void){
    if (g_init) return;
    g_init = 1;
    const char *e = getenv("NFSU2_MOVIE");
    if (e && *e){
        if (!strcasecmp(e, "fill")) g_movie = MOV_FILL;
        else if (!strcasecmp(e, "stretch")) g_movie = MOV_STRETCH;
        else if (strcasecmp(e, "fit")) fprintf(stderr, "movies: NFSU2_MOVIE=%s not understood (fit|fill|stretch)\n", e);
    }
    e = getenv("NFSU2_SUBTITLES");
    g_subtitles = e && (!strcmp(e, "1") || !strcasecmp(e, "on") || !strcasecmp(e, "yes"));
    fprintf(stderr, "movies: framing %s, subtitles %s\n",
            g_movie == MOV_FILL ? "fill" : g_movie == MOV_STRETCH ? "stretch" : "fit (original)",
            g_subtitles ? "on where the language's text has them" : "off (original)");
}

/* The game's text for a hash in the language it plays in: sub_004ff9d0's
 * binary search over the loaded strings ([0x8383d8]: { hash, text } sorted
 * by hash, [0x8383d0] of them).  0 before a language is loaded, or for a
 * hash it lacks. */
static uint32_t game_text(uint32_t hash){
    uint32_t tab = MR32(GA(0x008383d8u)), n = MR32(GA(0x008383d0u));
    if (!tab || !n || n > 0x100000u || !mem_is_committed(tab) || !mem_is_committed(tab + 8u*n - 1u)) return 0;
    uint32_t lo = 0, hi = n;
    while (lo < hi){
        uint32_t mid = lo + (hi - lo) / 2, h = MR32(tab + 8u*mid);
        if (h == hash) return MR32(tab + 8u*mid + 4u);
        if (h < hash) lo = mid + 1; else hi = mid;
    }
    return 0;
}
static int text_is(uint32_t s, const char *want){
    size_t n = strlen(want) + 1;
    return mem_is_committed(s) && mem_is_committed(s + (uint32_t)n - 1u) && !memcmp(g_mem + s, want, n);
}
/* Has the language's text the movies' lines, whole? */
static int text_has_lines(void){
    uint32_t psa = game_text(0x03812413u);          /* "Hi, I'm Brooke Burke and I play ..." */
    uint32_t cut = game_text(0xd1619869u);          /* retail English: "But if you" */
    return psa && cut && mem_is_committed(psa) && mem_is_committed(cut)
        && MR8(psa) && MR8(cut) && !text_is(cut, "But if you");
}

/* Movie quad: left, top, right, bottom at esp in HUD fractions (-0.5..0.5 =
 * the 4:3 HUD space).  The screen is 1/aspfix HUD widths wide when it is
 * wider than 4:3 (com.c res_pick); narrower screens show the HUD stretched,
 * so the movie fills them already. */
static void movie_quad(uint32_t sp){
    if (g_movie == MOV_FIT || !mem_is_committed(sp + 15u)) return;
    if (fabsf(MRF32(sp) + 0.5f) > 1e-4f || fabsf(MRF32(sp + 4u) + 0.5f) > 1e-4f ||
        fabsf(MRF32(sp + 8u) - 0.5f) > 1e-4f || fabsf(MRF32(sp + 12u) - 0.5f) > 1e-4f) return;
    float k = com_aspfix();
    { const char *e = getenv("HUDFIX"); if (e && *e == '0') k = 1.f; }   /* HUD (and movie) stretched */
    if (!(k > 0.05f && k < 0.999f)) return;
    float hx = 0.5f / k, hy = g_movie == MOV_FILL ? 0.5f / k : 0.5f;
    MRF32(sp) = -hx; MRF32(sp + 4u) = -hy; MRF32(sp + 8u) = hx; MRF32(sp + 12u) = hy;
    if (g_framed++ < 2)
        fprintf(stderr, "movies: movie quad %s to %.3f x %.3f HUD widths (aspfix %.4f)\n",
                g_movie == MOV_FILL ? "filled" : "stretched", (double)(2.f * hx), (double)(2.f * hy), (double)k);
}

/* Called from guest_hook (debug.c) BEFORE the instruction at ip runs. */
int movies_hook(CPU *c, uint32_t ip){
    switch (ip){
    case GA(0x00536a42u):                    /* mov ecx, ebx; call sub_0051a1c0 */
        movies_init();
        movie_quad(c->esp);
        return 1;
    case GA(0x0050d388u):                    /* cmp eax, 0xc; sete al */
    case GA(0x00553a72u): {                  /* cmp eax, 0xc; jne (no subtitles) */
        movies_init();
        if (g_subtitles && text_has_lines()){
            c->eax = 0xcu;
            if (g_shown++ < 2) fprintf(stderr, "movies: subtitles shown for this movie\n");
        }
        return 1; }
    }
    return 0;
}

