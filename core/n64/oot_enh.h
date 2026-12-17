/* Enhancements for Ocarina of Time (GameCube US, CZLE revision 15, and N64 1.0) and Majora's Mask
 * (N64 US), built on the hook system in rec.h: a free camera on a second stick, and a few
 * quality-of-life switches. Everything is off until a host turns it on, and while everything is off
 * the game runs bit for bit as it does without the hooks. The addresses and the words each hook
 * expects are in oot_enh.c. */
#ifndef OOT_ENH_H
#define OOT_ENH_H

#include "n64.h"

typedef enum {
    OOT_ENH_FREECAM = 0,      /* 1: the aux stick orbits the camera around Link */
    OOT_ENH_CAM_INVERT_X,     /* 1: flip the left/right direction */
    OOT_ENH_CAM_INVERT_Y,     /* 1: flip the up/down direction */
    OOT_ENH_CAM_SPEED,        /* percent, 100 by default, 10..400 */
    OOT_ENH_CAM_IDLE,         /* game updates (20 a second) of an idle stick before the game's camera
                                 takes over again; 60 by default, 0 never hands back */
    OOT_ENH_FAST_TEXT,        /* 0 off; 1..4: text shows 2x..5x as fast */
    OOT_ENH_NO_SHAKE,         /* 1: no camera shake (quakes) */
    OOT_ENH_NO_LOWHP_BEEP,    /* 1: no beeping at low health */
    OOT_ENH_SKIP_INTRO,       /* 1: the Nintendo logo goes straight to the file select */
    OOT_ENH_NO_NAVI_CALL,     /* 1: no "Hey!"/"Listen!" from Navi (Tatl) when the C-up icon flashes */
    OOT_ENH_FAST_CHESTS,      /* 1: every chest opens the short way (flip the lid, hold the item up) */
    OOT_ENH_DPAD_MENUS,       /* 1: the D-pad moves the cursor in menus (pause, file select), as
                                 the stick does */
    OOT_ENH_FAST_SONGS,       /* 1: after a song is played, its notes aren't played back */
    OOT_ENH_FAST_TRANSFORM,   /* 1: putting on or taking off a transformation mask (MM) is quick */
    OOT_ENH_SKIP_AREA_INTROS, /* 1: the camera pan over an area on the first visit (OoT, MM) is skipped */
    OOT_ENH_DPAD_EQUIP,       /* 1: in play, the D-pad puts on or takes off boots and tunics (OoT,
                                 adult Link): left iron boots, right hover boots, up the Goron
                                 tunic, down the Zora tunic */
    OOT_ENH_DPAD_ITEMS,       /* 1: in play, the D-pad uses masks and the ocarina (MM): up Goron,
                                 left Deku, right Zora, down the ocarina */
    OOT_ENH_FULL_DETAIL_LINK, /* 1: Link is always drawn with his full-detail model, never the
                                 low-detail one the game switches to a short way from the camera (OoT) */
    OOT_ENH_REMEMBER_SAVE,    /* 1: loading a file starts Link at the entrance he last came in by
                                 before saving, not his house or the Temple of Time (OoT) */
    OOT_ENH_FAR_ACTORS,       /* 1: actors past their draw distance are still drawn when they are in
                                 view; they keep the game's update rules, so a far one stands still
                                 until Link gets near (OoT) */
    OOT_ENH_FAST_PUSH,        /* 1: push and pull blocks move faster, with a shorter rest between
                                 one push and the next */
    OOT_ENH_MUSIC_VOL,        /* percent, 100 by default, 0..100: the music and fanfares */
    OOT_ENH_SFX_VOL,          /* percent, 100 by default, 0..100: sound effects, voices and (MM)
                                 ambience */
    OOT_ENH_AUTOSAVE,         /* 1: the file is saved a moment after Link comes into a new area, as
                                 the pause menu saves it (OoT) or an owl statue does (MM) */
    OOT_ENH_INF_HEALTH,       /* 1: in play, hearts are filled back up after a hit (a hit that takes
                                 the last heart still kills) */
    OOT_ENH_INF_MAGIC,        /* 1: in play, the magic meter is filled back up when no spell is using it */
    OOT_ENH_INF_AMMO,         /* 1: in play, sticks, nuts, bombs, bombchus, arrows and seeds the file
                                 has are kept at what the bag or quiver holds */
    OOT_ENH_INF_RUPEES,       /* 1: in play, the wallet is kept full */
    OOT_ENH_SKIP_CUTSCENES,   /* 1: Start runs through a cutscene (oot_enh_rushing), or jumps to
                                 its end (OoT's entrance cutscenes) */
    OOT_ENH_MM_MASK,          /* OoT: 0 off; 1..24: Majora's Mask's mask by its number (1 Mask of
                                 Truth .. 24 Deku Mask) is drawn on Link's head. Needs the masks
                                 from a Majora's Mask ROM (oot_enh_mm_rom); an OoT mask Link has on
                                 wins. Three do what they do there: 4 Bunny Hood (runs x1.5; not
                                 drawn, so no ROM needed), 18 Blast Mask (B: an explosion at his
                                 face), 20 Giant's Mask (twice the size, up to 300%) */
    OOT_ENH_LINK_SIZE,        /* percent, 100 by default, 25..300: Link's size (OoT, MM) */
    OOT_ENH_ALL_TOKENS,       /* 1: in play, the Gold Skulltula token count is kept at 100 (OoT), and
                                 at 30 for each Spider House (MM); it stays at that when turned off */
    OOT_ENH_INF_KEYS,         /* 1: in play, each dungeon with small keys has at least one */
    OOT_ENH_COUNT
} oot_enh_id;

typedef struct oot_enh oot_enh;

oot_enh *oot_enh_new(void);
void oot_enh_free(oot_enh *e);
/* Reads the masks for OOT_ENH_MM_MASK out of a Majora's Mask N64 US ROM (any byte order); NULL
 * forgets them. Returns how many can be drawn (22), 0 if the ROM isn't that game. */
int oot_enh_mm_rom(oot_enh *e, const u8 *rom, size_t len);
/* Which of the 24 masks can be drawn: bit i for mask number i + 1 (0 with no ROM read) */
u32 oot_enh_mm_masks(const oot_enh *e);
/* MM masks drawn on Link so far (frames), for tests */
unsigned oot_enh_mask_draws(const oot_enh *e);
/* Sets one value. The first nonzero value installs the hooks, which needs the loaded game to be
 * Ocarina of Time GameCube US or N64 1.0, or Majora's Mask N64 US. Returns 1 when the setting
 * applies to the loaded game, 0 when it doesn't (the value is kept anyway) or the id is unknown. */
int oot_enh_set(n64 *n, oot_enh *e, int id, int value);
int oot_enh_get(const oot_enh *e, int id);
/* Call once per frame, after the frame has run; it does the work that needs no hook */
void oot_enh_frame(n64 *n, oot_enh *e);
/* The aux stick in the N64 stick's units, about -80..80 */
void oot_enh_set_aux_stick(oot_enh *e, int x, int y);
/* How many game updates the free camera has been steering, for tests */
unsigned oot_enh_cam_steered(const oot_enh *e);
/* How many of Navi's (Tatl's) calls were kept quiet, for tests */
unsigned oot_enh_navi_muted(const oot_enh *e);
unsigned oot_enh_navi_unforced(const oot_enh *e);   /* forced Navi talks made optional (no-Navi-call) */
/* With OOT_ENH_DPAD_MENUS on and a menu up, a held D-pad direction becomes a full stick push
 * (when the stick itself is near the centre). Takes the pad's buttons and changes *x and *y;
 * returns 1 when it did. Call it with the input for the frame about to run. */
int oot_enh_menu_stick(const oot_enh *e, unsigned buttons, int *x, int *y);
/* With the free camera on and the game aiming (first person, bow, slingshot, hookshot,
 * boomerang), adds the right stick to the main stick, clamped to +-80. Returns 1 if it did. */
int oot_enh_aim_stick(const oot_enh *e, int *x, int *y);
/* 1 while OOT_ENH_DPAD_MENUS is on and a menu is up (as of the last frame run) */
int oot_enh_menu_up(const oot_enh *e);
/* How many frames the D-pad drove the stick in a menu, for tests */
unsigned oot_enh_dpad_frames(const oot_enh *e);
unsigned oot_enh_aim_frames(const oot_enh *e);
/* Song playbacks fast song playback cut short so far (for tests) */
unsigned oot_enh_song_skips(const oot_enh *e);
unsigned oot_enh_xf_skips(const oot_enh *e);
unsigned oot_enh_sot_skips(const oot_enh *e);
unsigned oot_enh_warp_skips(const oot_enh *e);
unsigned oot_enh_dt_skips(const oot_enh *e);
unsigned oot_enh_sc_skips(const oot_enh *e);
unsigned oot_enh_intro_skips(const oot_enh *e);
unsigned oot_enh_cs_skips(const oot_enh *e);
int oot_enh_rushing(const oot_enh *e);
/* Saves OOT_ENH_AUTOSAVE wrote so far, for tests */
unsigned oot_enh_autosaves(const oot_enh *e);
/* Values the cheats (OOT_ENH_INF_*) filled back up so far, for tests */
unsigned oot_enh_cheat_refills(const oot_enh *e);
/* With OOT_ENH_DPAD_EQUIP on, a D-pad direction pressed during play asks for that swap; it is
 * done (or dropped, if Link can't change then) at the game's next update. With
 * OOT_ENH_DPAD_ITEMS on, it asks for that item the same way. Takes the pad's buttons for the
 * frame about to run and returns the buttons the game gets (C-left held while an item is used). */
unsigned oot_enh_equip_input(oot_enh *e, unsigned buttons);
/* Items the D-pad used so far (OOT_ENH_DPAD_ITEMS), for tests */
unsigned oot_enh_item_uses(const oot_enh *e);
/* Low-detail draws of Link OOT_ENH_FULL_DETAIL_LINK turned full-detail so far, for tests */
unsigned oot_enh_lod_forced(const oot_enh *e);
/* Actor draws OOT_ENH_FAR_ACTORS added so far (past the draw distance), for tests */
unsigned oot_enh_far_drawn(const oot_enh *e);
/* Block pushes OOT_ENH_FAST_PUSH sped up so far (game updates), for tests */
unsigned oot_enh_push_steps(const oot_enh *e);
/* The sequence player the volume hook last saw with this number (0 music, 1 fanfares, 2 effects,
 * 3 more music, 4 ambience in MM), or 0; and how many volumes it changed. For tests. */
u32 oot_enh_seq_player(const oot_enh *e, int idx);
unsigned oot_enh_vol_writes(const oot_enh *e);
/* Call after a save state is loaded: drops a D-pad press or item use under way */
void oot_enh_state_loaded(oot_enh *e);
/* Call on the RDRAM copy a save state takes: puts back C-left's own item if one is lent */
void oot_enh_state_saving(const oot_enh *e, u8 *rdram);
/* Boots and tunic changes the D-pad made so far, for tests */
unsigned oot_enh_equip_swaps(const oot_enh *e);
unsigned oot_enh_blasts(const oot_enh *e);          /* Blast Mask explosions made */
u32 oot_enh_blast_bomb(const oot_enh *e);         /* the last one's actor */
unsigned oot_enh_bunny_boosts(const oot_enh *e);  /* Bunny Hood: updates sped up */
/* D-pad presses for boots or a tunic that the game answered itself (some randomizer seeds do) */
unsigned oot_enh_equip_game(const oot_enh *e);
/* 1 while OOT_ENH_DPAD_EQUIP or OOT_ENH_DPAD_ITEMS is on and the loaded game has it, or the game
 * has a D-pad of its own in play (a randomizer seed), and no text box is up: the D-pad is the game's */
int oot_enh_dpad_equip(const oot_enh *e);
/* How many frames fast chests turned a chest's opening short, for tests */
unsigned oot_enh_chest_flips(const oot_enh *e);

#endif
