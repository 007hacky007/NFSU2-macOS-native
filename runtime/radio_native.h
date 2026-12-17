/* radio_native.h -- the words radio.c and the music folder's decoder (radio_native.m) share.
 *
 * radio.c runs on the game's sound thread and asks for a track when the game starts an EA Trax
 * song; the decoder thread answers with the track's tags and writes its sound into two rings.
 * Every word below is read and written under radio_native_lock or with the atomics noted. */
#ifndef NFSU2_RADIO_NATIVE_H
#define NFSU2_RADIO_NATIVE_H
#include <stdint.h>

#define RADIO_TRACKS 27            /* the game's EA Trax table */
#define RADIO_PLACES 2             /* 0 menus, 1 driving */
#define RADIO_TAG    44            /* bytes of one line of text: the plaque's 40 characters and the NUL, in whole words */
#define RADIO_RATE   44100         /* the rings' rate */

typedef struct {
    uint32_t on;                   /* odd: on.  Every switch adds one, so radio.c starts afresh at each switch-on; it adds one itself when it cannot go on */
    struct {                       /* written by the decoder: the next track of each place */
        uint32_t tag_seq;          /* sequence lock of offer_text, odd while the decoder writes; 0: no text yet */
        uint32_t places;           /* bit k: the decoder has a track for place k */
    } offer;
    struct {                       /* written by radio.c: the game started a song */
        uint32_t req_seq;          /* counts the requests */
        uint32_t req_index;        /* the place */
    } request;
    struct {                       /* written by the decoder: the track of request req_seq */
        uint32_t ready_seq;        /* the decoder serves track req_seq: total is set and written counts from 0 */
        uint32_t failed_seq;       /* the decoder cannot serve track req_seq */
        uint32_t total;            /* frames of the track; lowered to `read` to end the track early (Next Track) */
        uint32_t written;          /* frames written since the track began */
    } reply;
    struct {                       /* two rings of floats (left, then right), RADIO_RATE */
        uint32_t ring;             /* nonzero once radio.c has bound its rings (radio_native_bind_ring) */
        uint32_t ring_frames;      /* a power of two */
        uint32_t read;             /* frames taken by radio.c */
    } rings;
    char offer_text[RADIO_PLACES][3][RADIO_TAG];   /* per place: artist, title, album, NUL-padded ASCII */
} RadioStatus;

typedef struct {
    int folder, enabled, paused, shuffle, tracks;
    char artist[RADIO_TAG], title[RADIO_TAG];
} RadioNativeSnapshot;

/* NFSU2_RADIO=1 and NFSU2_MUSIC_FOLDER=<absolute path> (the launcher's Music picker) */
int radio_native_wanted(void);
void radio_native_init(void);

/* the Music menu (radio_native.m): these only change state, the decoder and radio.c follow */
void radio_native_set_enabled(int enabled);
void radio_native_set_paused(int paused);
void radio_native_set_shuffle(int shuffle);
void radio_native_next(void);
void radio_native_snapshot(RadioNativeSnapshot *out);

/* radio.c's side */
RadioStatus *radio_native_status(void);
void radio_native_lock(void);
void radio_native_unlock(void);
void radio_native_bind_ring(float *ring, uint32_t frames);
int radio_native_paused(void);
void radio_native_track_tags(uint32_t seq, char tags[3][RADIO_TAG]);
#endif
