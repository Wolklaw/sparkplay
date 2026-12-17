/* Enhancements for Ocarina of Time (GameCube US, CZLE revision 15, and N64 1.0, revision 0) and
 * Majora's Mask (N64 US, NZSE revision 0). See oot_enh.h.
 *
 * Every address below was found in a running copy of the game, from the function layout the
 * zeldaret oot and mm decompilations give (facts only: struct offsets, call order, what each
 * function does), and every hook lists the first words of the function it expects, so another
 * revision can't trip one. Hooks sit on the entry of functions, in the game's always-loaded code
 * except for the one in the Player overlay. VERSIONS has the addresses; the roles:
 *
 *   Camera_Update       a1 = camera. Once per camera per game update. Clears the "exploring"
 *                       mark; with fast text on, speeds the dialogue.
 *   follow modes        a0 = camera. The mode functions the game uses to follow Link around
 *                       (OoT: Normal1/2/3; MM: Normal1, Normal3, Jump3). Reaching one marks this
 *                       update's camera as free-lookable. Z-targeting, first person, cutscenes,
 *                       talking, battle and the rest use other functions and so never get the mark.
 *   Quake_Update        a0 = camera, a1 = the shake. Runs just after the camera function and just
 *                       before the view is built from eye and at, so the free camera moves eye
 *                       there. With no-shake on, the requests' amplitudes are zeroed first.
 *   Health_IsCritical   Leaf function (MM: LifeMeter_IsCritical); the alarm beeps only while it's
 *                       true.
 *   the HUD's call      a0 = play, a1 = what the C-up icon does. Player calls it when Navi (Tatl)
 *                       wants to talk; two of its values also play her "Hey!" or "Listen!", through
 *                       the sound-effect entry.
 *   the sound effects   a0 = sound id (low 16 bits). Every sound effect the game plays starts here.
 *   Player's give-item  a0 = Player. Runs each frame Link stands at a chest (or is handed an
 *                       item); see fast chests.
 *
 * Camera offsets, the same in both games: at 0x50, eye 0x5C, eyeNext 0x74, play 0x8C,
 * playerGroundY 0x104, status 0x140, camId 0x164. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "n64.h"
#include "rec.h"
#include "oot_enh.h"
#include "mm_masks.h"

/* Where each build keeps them. N64 1.0 was matched to GameCube US function by function: the
 * same instructions with only addresses differing, so its offsets are GameCube US's. Majora's Mask
 * (N64 US) has the same Camera and quake layouts and the same Camera_Update -> mode function ->
 * Quake_Update order, but its own PlayState, so every offset is listed per build. */
typedef struct hook_at { u32 addr, expect[4]; } hook_at;
#define FAR_MAX 512             /* far actors one draw pass can let through */
#define FAR_SNAP 0x4000         /* the biggest actor a far draw is allowed for */

typedef struct oot_ver {
    const char *name;
    char code[5];               /* header 0x3B: game code */
    u8 rev;                     /* header 0x3F */
    u32 crc1;                   /* header 0x10, or 0 for any (randomizer seeds change it) */
    hook_at camera_update, quake_update;
    hook_at follow[3];          /* the modes that follow Link around; addr 0 = unused */
    u32 health_critical;        /* starts with lui/addiu of the save, then a healthCapacity load */
    hook_at sfx_play, navi_call;
    u16 call_state[2];          /* navi_call's a1 values that play the voice */
    /* Player's give-item function (in the Player overlay) and the get-item table in its data */
    hook_at give_item;
    u32 gi_table;               /* 6-byte entries: item, field, draw id (s8), text id, object (u16) */
    u16 gi_count, gi_id;        /* entries; the player's getItemId offset */
    u8 gi_wide;                 /* getItemId is an s16 (else s8) */
    u8 gi_first[6];             /* entry 0, to know the table is there */
    u32 quake_requests;         /* sQuakeRequests[4] */
    u32 save;                   /* gSaveContext */
    u32 hp_cap;                 /* healthCapacity in the save; health is the next s16 */
    /* PlayState */
    u32 ps_size, cam_ptrs, active_cam_id, col_header, cs_state, pause_state, trans_trigger, trans_mode;
    u32 msg_mode, msg_text, msg_draw_pos, msg_delay;
    u8 msg_step;                /* characters the game reveals per update */
    /* The game-state overlay table: 0x30-byte entries of loadedRamAddr, vromStart, vromEnd,
     * vramStart, vramEnd, unk, init, destroy, 3 x unk, instanceSize. Entry 4 is the title setup the
     * Nintendo logo hands over to, entry 5 the file select. The words are each entry's +4..+0x30
     * as the ROM has them. */
    u32 states;
    u32 opening[11], file_select[11];
    /* Camera modes (bit = mode) where the main stick aims: first person and the aimed items.
     * With the free camera on, the right stick aims there too. */
    u32 aim_modes;
    /* Fast song playback: the game-side byte that is nonzero while the audio plays a song back
     * (found by watching RAM: it is 1 from the moment the "song played" display starts until the
     * last note, and the display moves on the update after it reads 0), and that display's
     * message mode */
    u32 song_playback;
    u8 song_shown;
    /* Fast mask transformation (MM; 0 elsewhere): the Player overlay's entry in the actor overlay
     * table (loadedRamAddr at +0, vramStart at +0xC), the VRAM address of the action function that
     * runs the first part of putting on a transformation mask, and the player's byte that counts
     * that part's updates (it ends at xf_end) */
    u32 player_ovl, xf_action;
    u16 xf_count;
    u8 xf_end;
    /* Short Song of Time swirl (MM; 0 elsewhere): the first four words of the swirl cutscene's
     * script (its command count, last frame, first command and that command's size), so it is
     * known wherever it was loaded; then the cutscene frame the jump starts from and the frame it
     * jumps to, one before the command that sends Link to the first day. Its other commands (the
     * camera, two actor cues and screen fades) are past or have nothing left to do by then. */
    u32 sot_script[4];
    u16 sot_from, sot_to;
    /* Short Song of Double Time swirl (MM; 0 elsewhere): the PlayState offset of the head of the
     * actor list the swirl's effect actor is in, the offset of an actor's next pointer, the effect
     * actor's id and the params it has for Double Time (the Song of Time and the inverted Song of
     * Time use it with others), the offset of its s16 countdown to the trip, and the countdown
     * value the jump starts from */
    u32 dt_list;
    u16 actor_next, dt_actor, dt_params, dt_timer, dt_from;
    /* Short Song of Soaring departure (MM; 0 elsewhere): the departure's effect actor (in the
     * same actor list as the Double Time one) and its params, the offset of its s32 frame count,
     * the count the faster pace starts from and the count the trip starts at */
    u16 sc_actor, sc_params, sc_count, sc_from, sc_to;
    /* Skipped area intros: the PlayState offset of the scene number (0 where there are none) and
     * which game's list of intros applies (1 Ocarina of Time, 2 Majora's Mask) */
    u16 scene_num;
    u8 intro_game;
    /* D-pad boots and tunics (OoT; 0 elsewhere): the function the pause menu calls after an
     * equipment change (a0 = play, a1 = Player): it reads the equipment from the save and sets
     * Link's tunic, sword, shield and boots from it, boots' walking data included. EQUIP_WORDS are
     * its first words. And the PlayState offset of the head of the list Link is in. */
    u32 equip_fn;
    u16 player_head;
    /* D-pad items (MM; 0 elsewhere): the save has Majora's Mask's button and inventory layout */
    u8 dpad_items;
    /* Full-detail Link: the always-loaded function that draws Link's skeleton. Player's draw
     * picks a level of detail (0 full, 1 low: OoT from 160 units in front of the camera, MM
     * from 320) and passes it as the fifth argument, the word at sp+0x10 on entry. */
    hook_at player_draw;
    /* Remember save location (OoT; 0 elsewhere): the entrance table, 4 bytes an entrance with
     * the scene number first (found in RAM: entrance 0x00BB leads to scene 0x34, 0x00CD to 0x51,
     * 0x0211 to 0x55, 0x05F4 to 0x43) */
    u32 entr_table;
    /* Far actors: the actor draw pass calls the culling check
     * (a0 = play, a1 = actor) once for each actor; it sets the actor's in-view flag from the
     * answer, and that flag lets it be drawn and lets it update next frame. The function the
     * pass calls right after its loop over the actor lists (a0 = the graphics context). */
    hook_at actor_cull, cull_done;
    u32 cull_from;              /* the draw pass's return address from the culling check */
    /* The random number generator's state: its seed word and the word its 0-1 float is built in
     * (both read from the generator's own code: seed * 0x0019660D + 0x3C6EF35F; N64 1.0
     * builds the float on the stack, so 0 there) */
    u32 rng_seed, rng_float;
    /* Fast block push: the shared step function (a0 = a float, a1 = the
     * target, a2 = the step; 1 when the target is reached) and the function an actor plays a
     * sound effect at itself with (a0 = the actor, a1 = the sound) */
    hook_at step_to, actor_sfx;
    /* Music and effects volume: in the audio thread's sequence player update, the head of the
     * loop over the player's 16 channels (s2 = the player, s1 = it plus 4 per channel). Players
     * are 0x160 bytes: byte 0 flags (0x80 on, 0x04 work the volume out again), byte 7 the
     * player's number, +0x1C the fade volume, +0x2C its scale, +0x30 the volume the channels
     * take. Just above the loop the game sets +0x30 = fade * scale when 0x04 is set; the loop
     * hands that bit to each channel, and the game clears it after. Players 2 (and 4 in MM) play
     * effects and ambience; the others music and fanfares. Found by observation. */
    hook_at seq_vol;
    /* Far actors: how far MM's actor fields from the projected position on sit past OoT's (8:
     * projected position 0xEC, its w 0xF8, forward limit 0xFC, radius 0x100, down 0x104, drawn
     * byte 0x11D, overlay entry 0x140, all read from MM's draw pass); 0 in OoT. MM's check also
     * widens its side and height limits by the field of view, see h_actor_cull. */
    u8 actor_shift;
} oot_ver;

#define OOT_CAMERA_UPDATE { 0x27BDFF40u, 0xAFB00020u, 0x00A08025u, 0xAFBF0024u }
#define OOT_QUAKE         { 0x27BDFF48u, 0xAFB00038u, 0x44800000u, 0x00A08025u }
#define OOT_NORMAL1       { 0x27BDFF50u, 0xAFB0001Cu, 0x00808025u, 0xAFBF0024u }
#define OOT_NORMAL2       { 0x27BDFF28u, 0xAFB0001Cu, 0x00808025u, 0xAFBF0024u }
#define OOT_NORMAL3       { 0x27BDFF60u, 0xAFB0001Cu, 0x00808025u, 0xAFBF0024u }
#define OOT_SFX           { 0xAFA40000u, 0x3084FFFFu, 0x00047303u, 0x31CF00FFu }
#define OOT_NAVI_CALL     { 0x27BDFFD0u, 0xAFA50034u, 0x30A5FFFFu, 0xAFBF001Cu }
#define OOT_PLAYER_DRAW   { 0x27BDFFC8u, 0xAFBF0024u, 0xAFA40038u, 0xAFA5003Cu }
#define OOT_ACTOR_CULL    { 0x27BDFFE8u, 0xAFBF0014u, 0x24A600E4u, 0x0C00920Cu }
#define OOT_CULL_DONE     { 0x27BDFFD8u, 0xAFB10018u, 0x00808825u, 0xAFBF0024u }
#define OOT_STEP_TO       { 0x44857000u, 0x44866000u, 0x44802000u, 0x00000000u }
#define OOT_ACTOR_SFX     { 0x27BDFFE8u, 0xAFA5001Cu, 0x30A5FFFFu, 0xAFBF0014u }
#define OOT_SEQ_VOL       { 0x8E240038u, 0x8C8F0000u, 0x000FC7C2u, 0x56780008u }
#define OOT_GIVE_ITEM     { 0x27BDFFC8u, 0xAFB00018u, 0x00808025u, 0xAFBF001Cu }
/* 125 rows: the game fills 123; the last two are empty, and a randomizer (Spark's uses 0x7D)
 * puts its own items there */
#define OOT_GI            125, 0x424, 0, { 0x8E, 0x59, 0xE0, 0x32, 0x00, 0xCE }
/* OoT PlayState: msgCtx at 0x20D8 (msgMode +0xE304, decoded text +0xE306, textDrawPos +0xE3D2,
 * textDelayTimer +0xE3E8) */
/* OoT camera modes: 6 first person (C-up), 7 adult Link's aimed items (bow, hookshot and
 * longshot alike), 0xA boomerang, 0xB slingshot, each seen in RAM with the item out. 8 (the bow
 * while Z-targeting) is left out: there the stick moves Link. */
/* OoT: the equipment routine's first words, the same in every build here */
static const u32 EQUIP_WORDS[6] = { 0x27BDFFE8u, 0xAFBF0014u, 0xAFA40018u, 0x00A03025u,
                                    0x90CE0434u, 0x24010056u };
/* actorCtx at 0x1C24, its lists at +0xC (8 bytes each: count, head); Link's is list 2 */
#define OOT_PLAYER_HEAD (0x1C24u + 0xCu + 2u * 8u + 4u)
#define OOT_AIM ((1u << 6) | (1u << 7) | (1u << 0xA) | (1u << 0xB))
/* OoT message mode 0x13: the notes of the song just played are shown while the song plays back */
#define OOT_SONG_SHOWN 0x13
#define OOT_PLAY 0x12500u, 0x790u, 0x7A0u, 0x7C0u, 0x1D6Cu, 0x10934u, 0x11E15u, 0x1241Bu, \
                 0x20D8u + 0xE304u, 0x20D8u + 0xE306u, 0x20D8u + 0xE3D2u, 0x20D8u + 0xE3E8u, 1

/* Master Quest from the same disc has GameCube US's code at the same addresses, but its data
 * sits 0x20 lower, so it is told apart by its checksum. */
static const oot_ver VERSIONS[] = {
    { "oot_gc_us", "CZLE", 15, 0xF3DD35BAu, { 0x800481D8u, OOT_CAMERA_UPDATE }, { 0x8007D458u, OOT_QUAKE },
      { { 0x800387C4u, OOT_NORMAL1 }, { 0x8003921Cu, OOT_NORMAL2 }, { 0x800399ACu, OOT_NORMAL3 } },
      0x8006579Cu, { 0x800C8A5Cu, OOT_SFX }, { 0x80071A40u, OOT_NAVI_CALL }, { 0x1D, 0x1E },
      { 0x8039606Cu, OOT_GIVE_ITEM }, 0x803AAFC4u, OOT_GI,
      0x8011CAF0u, 0x8011B148u, 0x2E, OOT_PLAY, 0x800F0830u,
      { 0x00B8DF30u, 0x00B8E090u, 0x808034D0u, 0x80803630u, 0, 0x80803598u, 0x8080358Cu, 0, 0, 0, 0x1D0u },
      { 0x00B8E090u, 0x00B9DFF0u, 0x80803630u, 0x808135B0u, 0, 0x80812154u, 0x80812148u, 0, 0, 0, 0x1CAD0u }, OOT_AIM, 0x801012A4u, OOT_SONG_SHOWN, 0, 0, 0, 0, { 0 }, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xA4u, 1,
      0x800792B4u, OOT_PLAYER_HEAD, 0, { 0x80079A98u, OOT_PLAYER_DRAW }, 0x800F9190u,
      { 0x8002480Cu, OOT_ACTOR_CULL }, { 0x8001A9CCu, OOT_CULL_DONE }, 0x800249A4u, 0x801044D0u, 0x8012CC90u,
      { 0x800634FCu, OOT_STEP_TO }, { 0x80022DF4u, OOT_ACTOR_SFX }, { 0x800BE9B0u, OOT_SEQ_VOL }, 0 },
    { "oot_mq_gc_us", "CZLE", 15, 0xF034001Au, { 0x800481D8u, OOT_CAMERA_UPDATE }, { 0x8007D458u, OOT_QUAKE },
      { { 0x800387C4u, OOT_NORMAL1 }, { 0x8003921Cu, OOT_NORMAL2 }, { 0x800399ACu, OOT_NORMAL3 } },
      0x8006579Cu, { 0x800C8A3Cu, OOT_SFX }, { 0x80071A40u, OOT_NAVI_CALL }, { 0x1D, 0x1E },
      { 0x8039602Cu, OOT_GIVE_ITEM }, 0x803AAF84u, OOT_GI,
      0x8011CAD0u, 0x8011B128u, 0x2E, OOT_PLAY, 0x800F0810u,
      { 0x00B8DF10u, 0x00B8E070u, 0x808034D0u, 0x80803630u, 0, 0x80803598u, 0x8080358Cu, 0, 0, 0, 0x1D0u },
      { 0x00B8E070u, 0x00B9DFD0u, 0x80803630u, 0x808135B0u, 0, 0x80812154u, 0x80812148u, 0, 0, 0, 0x1CAD0u }, OOT_AIM, 0x80101284u, OOT_SONG_SHOWN, 0, 0, 0, 0, { 0 }, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xA4u, 1,
      0x800792B4u, OOT_PLAYER_HEAD, 0, { 0x80079A98u, OOT_PLAYER_DRAW }, 0x800F9170u,
      { 0x8002480Cu, OOT_ACTOR_CULL }, { 0x8001A9CCu, OOT_CULL_DONE }, 0x800249A4u, 0x801044B0u, 0x8012CC70u,
      { 0x800634FCu, OOT_STEP_TO }, { 0x80022DF4u, OOT_ACTOR_SFX }, { 0x800BE990u, OOT_SEQ_VOL }, 0 },
    { "oot_n64_10", "CZLE", 0, 0, { 0x8004860Cu, OOT_CAMERA_UPDATE }, { 0x8007D8C8u, OOT_QUAKE },
      { { 0x80038A14u, OOT_NORMAL1 }, { 0x8003946Cu, OOT_NORMAL2 }, { 0x80039BFCu, OOT_NORMAL3 } },
      0x80065B00u, { 0x800C806Cu, OOT_SFX }, { 0x80071EF4u, OOT_NAVI_CALL }, { 0x1D, 0x1E },
      { 0x80395018u, OOT_GIVE_ITEM }, 0x803A9E84u, OOT_GI,
      0x8011BF60u, 0x8011A5D0u, 0x2E, OOT_PLAY, 0x800F1340u,
      { 0x00BA1160u, 0x00BA12C0u, 0x80803720u, 0x80803880u, 0, 0x808037E8u, 0x808037DCu, 0, 0, 0, 0x1D0u },
      { 0x00BA12C0u, 0x00BB11E0u, 0x80803880u, 0x808137C0u, 0, 0x80812394u, 0x80812388u, 0, 0, 0, 0x1CAD0u }, OOT_AIM, 0x80102234u, OOT_SONG_SHOWN, 0, 0, 0, 0, { 0 }, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xA4u, 1,
      0x80079764u, OOT_PLAYER_HEAD, 0,
      { 0x80079F48u, { 0x27BDFFC8u, 0xAFBF0024u, 0xAFA40038u, 0x84C20084u } }, 0x800F9C90u,
      /* N64 1.0's random float is built on the stack, so only the seed needs putting back */
      { 0x800249B8u, { 0x27BDFFE8u, 0xAFBF0014u, 0x24A600E4u, 0x0C009277u } }, { 0x8001ABDCu, OOT_CULL_DONE }, 0x80024B50u, 0x80105440u, 0,
      { 0x8006385Cu, OOT_STEP_TO }, { 0x80022FD0u, OOT_ACTOR_SFX }, { 0x800BE130u, OOT_SEQ_VOL }, 0 },
    /* Majora's Mask: walking uses Normal1, and the Normal3 setting's walking mode is Jump3 (which
     * calls Normal3's helpers); Normal3 itself runs for that setting too. msgCtx is at 0x4908;
     * its text is revealed two characters per update. */
    { "mm_us", "NZSE", 0, 0, { 0x800DE9B0u, { 0x27BDFF30u, 0xAFB00020u, 0x00A08025u, 0xAFBF0024u } },
      { 0x8012AB08u, { 0x27BDFF50u, 0xAFB00038u, 0x44800000u, 0x00A08025u } },
      { { 0x800CF3B4u, { 0x27BDFF10u, 0xAFB00028u, 0x00808025u, 0xAFBF002Cu } },
        { 0x800D0894u, { 0x27BDFF60u, 0xAFB0001Cu, 0x00808025u, 0xAFBF0024u } },
        { 0x800D3520u, { 0x27BDFF20u, 0xAFB00028u, 0x00808025u, 0xAFBF002Cu } } },
      0x80101930u, { 0x801A5CFCu, { 0x27BDFFF8u, 0xAFA40008u, 0x3084FFFFu, 0x00047303u } },
      { 0x80115764u, { 0x27BDFFD8u, 0xAFA5002Cu, 0x30A5FFFFu, 0xAFBF0014u } }, { 0x2A, 0x2B },
      { 0x8075A6CCu, { 0x27BDFFD0u, 0xAFB00018u, 0x00808025u, 0xAFBF001Cu } }, 0x80779884u,
      185, 0x384, 1, { 0x84, 0x00, 0xB0, 0xC4, 0x01, 0x3F },
      0x801F5A00u, 0x801EF670u, 0x34,
      0x18B50u, 0x800u, 0x810u, 0x830u, 0x1F2Cu, 0x16F1Cu, 0x18875u, 0x18B4Au,
      0x1682Au, 0x1682Cu, 0x168F6u, 0x1692Cu, 2, 0x801BD910u,
      { 0x00C7E2D0u, 0x00C7E4F0u, 0x80803DF0u, 0x80804010u, 0, 0x80803F30u, 0x80803F0Cu, 0, 0, 0, 0x210u },
      { 0x00C7E4F0u, 0x00C8F360u, 0x80804010u, 0x80814EB0u, 0, 0x80813C98u, 0x80813C74u, 0, 0, 0, 0x24558u },
      (1u << 6) | (1u << 0xC),               /* MM: 6 first person, 0xC bow and hookshot */
      0x801D6FE0u, 0x14,                      /* MM's "song played" display is mode 0x14 */
      0x801D0B8Cu, 0x808553F4u, 0xAE7, 0x55,
      { 7, 0x4EC, 0x5A, 0x18C }, 32, 0x12A,
      0x1CA0u + 0x10u + 7u * 0xCu + 4u, 0x12C, 0x18C, 0x1A, 0x27A, 90,
      0x1CE, 0x20, 0x1E54, 30, 130, 0xA4u, 2,
      0, 0x1CA0u + 0x10u + 2u * 0xCu + 4u,    /* MM: no D-pad boots and tunics; Link's list */
      1, { 0 }, 0,                           /* MM: human Link draws one model at every distance */
      { 0x800BA2D8u, { 0x27BDFFE8u, 0xAFBF0014u, 0x24A600ECu, 0x0C02E8BFu } }, { 0x800AFB24u, OOT_CULL_DONE },
      0x800BA50Cu, 0x80097530u, 0x8009CD50u,
      { 0x800FF03Cu, { 0x44857000u, 0x44866000u, 0x44802000u, 0x00000000u } },
      { 0x800B8EC8u, { 0x27BDFFE8u, 0xAFA5001Cu, 0x30A5FFFFu, 0xAFBF0014u } },
      { 0x80196CBCu, { 0x8E240038u, 0x8C980000u, 0x0018CFC2u, 0x56790008u } }, 8 },
};

static u32 rd32(const u8 *p);

/* the Majora's Mask masks' powers (see mask_powers) */
typedef struct mask_at { u32 game_info; hook_at spawn; } mask_at;
#define OOT_ACTOR_SPAWN { 0x27BDFFA8u, 0xAFA60060u, 0x00063400u, 0x00063403u }
static const mask_at MASK_AT[] = {
    { 0x8011C570u, { 0x80024F64u, OOT_ACTOR_SPAWN } },   /* oot_gc_us */
    { 0x8011C550u, { 0x80024F64u, OOT_ACTOR_SPAWN } },   /* oot_mq_gc_us: the data 0x20 lower */
    { 0x8011BA00u, { 0x80025110u, OOT_ACTOR_SPAWN } },   /* oot_n64_10 */
    { 0, { 0, { 0 } } },                                   /* mm_us */
};
_Static_assert(sizeof MASK_AT / sizeof *MASK_AT == sizeof VERSIONS / sizeof *VERSIONS, "one entry a build");
#define REG_RUN_LIMIT  (0x14u + 45u * 2u)
#define OOT_LINK_SPEED 0x828u
#define BUNNY_STICK    60           /* of about 80 */
#define EN_BOM         0x0010
#define BOMB_FUSE      0x1E8u       /* EnBom s16: updates left before it goes off (70 when made) */
#define BLAST_COOL     40u          /* updates (two seconds) before the mask works again */
struct oot_enh;
static void unflip(n64 *n, struct oot_enh *e);

/* An OoT Randomizer seed (N64 1.0 underneath) stamps the randomizer's version in its header
 * (0x35 major, 0x36 minor; a cartridge has zeros there). Its seeds have their own D-pad in play:
 * left and right the Iron and Hover Boots, down the ocarina. */
static int own_dpad(const n64 *n) {
    if (!n->rom || n->rom_size < 0x40 || n->rom[0x3F] != 0) return 0;
    if (memcmp(n->rom + 0x3B, "CZLE", 4) == 0) return (n->rom[0x35] | n->rom[0x36]) != 0;
    /* a changed Majora's Mask (its header checksum isn't the cartridge's) is a randomizer seed,
     * which shows its own D-pad: the transformation masks and the ocarina */
    return memcmp(n->rom + 0x3B, "NZSE", 4) == 0 && memcmp(n->rom + 0x10, "\x53\x54\x63\x1c\x03\xa2\xde\xf0", 8) != 0;
}

static const oot_ver *version_of(const n64 *n) {
    if (!n->rom || n->rom_size < 0x40) return NULL;
    for (size_t i = 0; i < sizeof VERSIONS / sizeof *VERSIONS; i++)
        if (memcmp(n->rom + 0x3B, VERSIONS[i].code, 4) == 0 && n->rom[0x3F] == VERSIONS[i].rev &&
            (!VERSIONS[i].crc1 || rd32(n->rom + 0x10) == VERSIONS[i].crc1))
            return &VERSIONS[i];
    return NULL;
}

#define CSK_MAX 48

struct oot_enh {
    int v[OOT_ENH_COUNT];
    int ax, ay;                 /* aux stick */
    int installed;
    const oot_ver *ver;         /* set when installed */
    u32 explore_cam;            /* the camera Normal1/2/3 ran for in this update, or 0 */
    unsigned ticks;             /* Camera_Update calls on the main camera */
    int active;                 /* the free camera is steering */
    float yaw, pitch;           /* radians: yaw around Y of eye - at, pitch above the horizon */
    unsigned idle;              /* updates since the stick last moved */
    float reach;                /* eye distance used last update, for easing back out after a wall */
    unsigned steered;
    int quake_ok;               /* Quake_Update was seen to use quake_requests: 1, not: -1, unchecked: 0 */
    u32 text_play;              /* the PlayState the cameras last ran for, or 0 */
    unsigned text_age;          /* frames since a camera ran for it */
    unsigned nocam;             /* frames since any camera ran (0 until the first frame run) */
    u32 text_pos;               /* textDrawPos as fast text last left it */
    int ver_known;              /* sver has been looked up */
    const oot_ver *sver;        /* the loaded build, for the per-frame work */
    u32 call_sp;                /* sp on entry to the HUD's call that plays the voice, or 0 */
    unsigned muted;             /* voices kept quiet so far, for tests */
    unsigned unforced;          /* Navi talks made optional so far, for tests */
    u32 flipped;                /* the draw id byte fast chests turned short, or 0 */
    unsigned flips;             /* frames fast chests turned an entry short, for tests */
    int menu;                   /* a menu is up: the pause menu, a text box or no gameplay at all */
    unsigned dpad_frames;       /* frames the D-pad drove the stick, for tests */
    int aim;                    /* the main camera is in an aiming mode: the right stick aims */
    unsigned aim_frames;        /* frames the right stick aimed, for tests */
    unsigned song_skips;        /* song playbacks cut short, for tests */
    int xf_done;                /* this transformation was cut short already */
    unsigned xf_skips;          /* mask transformations cut short, for tests */
    unsigned sot_skips;         /* Song of Time swirls cut short, for tests */
    unsigned dt_skips;          /* Song of Double Time swirls cut short, for tests */
    unsigned sc_skips;          /* Song of Soaring departures cut short, for tests */
    int sc_on, sc_last;         /* one under way, and the count it was last moved to */
    unsigned warp_skips;        /* warp song arrivals cut short, for tests */
    unsigned intro_skips;       /* first-visit area pans skipped, for tests */
    unsigned start_held;        /* Start as of the last input, to see presses */
    int cs_later;               /* Link has been free since the area loaded: its cutscenes aren't the way in */
    int csk_press;              /* a Start press waiting for the next frame */
    u32 csk_play, csk_script;   /* the cutscene being skipped: its PlayState and script, or 0 */
    int csk_n, csk_i, csk_wrote;/* its stops, the next one, and the frame last written */
    int csk_ev[CSK_MAX];        /* frames to step through on the way: misc commands, then the end */
    unsigned cs_skips;          /* cutscenes skipped with Start, for tests */
    int rush;                   /* MM: frames run of the cutscene being run through, or 0 */
    int rush_quiet;             /* frames in a row without one since */
    unsigned dpad_held;         /* the D-pad as of the last input, to see presses */
    unsigned equip_req;         /* a D-pad press waiting for the next update, or 0 */
    unsigned equip_swaps;       /* boots and tunic changes made, for tests */
    unsigned equip_game;        /* presses the game answered itself, for tests */
    u32 eq_seen;                /* the save's equipment word at the last main camera update, +1 */
    int own_dpad;               /* the game has its own D-pad in play (a randomizer seed) */
    int text_open;              /* a text box (the ocarina's too) is up, as of the last frame */
    unsigned pad;               /* the host's buttons for the frame about to run */
    unsigned item_req;          /* D-pad items: a press waiting for the next frame, or 0 */
    int item_phase;             /* 0 idle, 1 lent to C-left, 2 C-left held */
    u32 item_play, item_g;      /* the PlayState, and its update count when the phase began */
    unsigned item_t;            /* frames since the item was lent */
    u8 item_old[2], item_new[2];/* C-left's item and slot before, and as lent */
    unsigned item_uses;         /* items the D-pad used, for tests */
    unsigned lod_forced;        /* low-detail draws of Link turned full-detail, for tests */
    u32 far[FAR_MAX];           /* far actors let through in this draw pass, to put back after it */
    unsigned far_n;
    unsigned far_drawn;         /* far actors let through so far, for tests */
    u32 rng[2];                 /* the random generator's state before a far actor's draw */
    int rng_held;               /* rng and snap hold a state to put back */
    u32 snap_at, snap_len;      /* the far actor drawn last, and how many of its bytes are kept */
    u8 snap[FAR_SNAP];
    unsigned push_steps;        /* block push updates sped up, for tests */
    u8 vol_left;                /* sequence players whose volume may not be the game's own */
    u8 vol_used;                /* a volume has been set below 100% */
    u32 vol_seen[8];            /* the sequence players the volume hook saw, by number, for tests */
    unsigned vol_writes;        /* volumes changed, for tests */
    u32 as_play, as_frames;     /* autosave: the PlayState last seen, and its frame count */
    int as_done;                /* this PlayState was saved, or isn't to be */
    int as_was_play;            /* the last frame seen was a file being played (not the title) */
    u32 as_main[2]; int as_main_known;  /* MM: what each file's own save in the flash was */
    u8 as_buf[0x3CA0];          /* MM: the save being made */
    int as_skip;                /* a state was loaded or the switch turned on: no save in this one */
    unsigned autosaves;         /* autosaves written, for tests */
    unsigned cheat_refills;     /* values the cheats filled back up, for tests */
    mm_masks masks;             /* Majora's Mask's masks (OOT_ENH_MM_MASK), img NULL until a ROM is read */
    u32 ml_lastp;               /* polyOpa's head at the last post-limb call */
    u32 ml_w0, ml_mtx;          /* the head limb's matrix command this draw, ml_mtx 0 if none */
    unsigned mask_draws;        /* MM masks drawn, for tests */
    u32 sz_actor;               /* Link size: the actor last sized, or 0 */
    float sz_base[3];           /* its scale as the game set it */
    float sz_wrote[3];          /* and as last written */
    u32 bn_reg, bn_base;        /* Bunny Hood: the run's top speed written, or 0; the game's own */
    int blast_ok;               /* Blast Mask: Link is free to set it off (as of the last update) */
    int blast_req;              /* a B press waiting for the next update */
    unsigned b_held;            /* B as of the last input, to see presses */
    unsigned blast_cool;        /* updates before it can go off again */
    unsigned blasts;            /* blasts set off, for tests */
    u32 blast_bomb;             /* the last one's actor, for tests */
    unsigned bn_boosts;         /* Bunny Hood: updates sped up, for tests */
};

oot_enh *oot_enh_new(void) {
    oot_enh *e = calloc(1, sizeof *e);
    if (e) { e->v[OOT_ENH_CAM_SPEED] = 100; e->v[OOT_ENH_CAM_IDLE] = 60;
             e->v[OOT_ENH_MUSIC_VOL] = 100; e->v[OOT_ENH_SFX_VOL] = 100; e->v[OOT_ENH_LINK_SIZE] = 100; }
    return e;
}
void oot_enh_free(oot_enh *e) { if (e) mm_masks_free(&e->masks); free(e); }
int oot_enh_mm_rom(oot_enh *e, const u8 *rom, size_t len) {
    if (!e) return 0;
    if (!rom) { mm_masks_free(&e->masks); return 0; }
    return mm_masks_build(&e->masks, rom, len);
}
u32 oot_enh_mm_masks(const oot_enh *e) {
    u32 b = 0;
    if (e && e->masks.img)
        for (int i = 0; i < MM_MASK_COUNT; i++) if (e->masks.dl[i]) b |= 1u << i;
    return b;
}
unsigned oot_enh_mask_draws(const oot_enh *e) { return e ? e->mask_draws : 0; }
int oot_enh_get(const oot_enh *e, int id) { return id >= 0 && id < OOT_ENH_COUNT ? e->v[id] : 0; }
void oot_enh_set_aux_stick(oot_enh *e, int x, int y) { e->ax = x; e->ay = y; }
unsigned oot_enh_cam_steered(const oot_enh *e) { return e->steered; }
unsigned oot_enh_navi_muted(const oot_enh *e) { return e->muted; }
unsigned oot_enh_navi_unforced(const oot_enh *e) { return e->unforced; }
unsigned oot_enh_chest_flips(const oot_enh *e) { return e->flips; }
unsigned oot_enh_dpad_frames(const oot_enh *e) { return e->dpad_frames; }
unsigned oot_enh_aim_frames(const oot_enh *e) { return e->aim_frames; }
unsigned oot_enh_song_skips(const oot_enh *e) { return e->song_skips; }
unsigned oot_enh_xf_skips(const oot_enh *e) { return e->xf_skips; }
unsigned oot_enh_sot_skips(const oot_enh *e) { return e->sot_skips; }
unsigned oot_enh_dt_skips(const oot_enh *e) { return e->dt_skips; }
unsigned oot_enh_sc_skips(const oot_enh *e) { return e->sc_skips; }
unsigned oot_enh_warp_skips(const oot_enh *e) { return e->warp_skips; }
unsigned oot_enh_intro_skips(const oot_enh *e) { return e->intro_skips; }
unsigned oot_enh_cs_skips(const oot_enh *e) { return e->cs_skips; }
int oot_enh_rushing(const oot_enh *e) { return e->rush > 0; }
unsigned oot_enh_autosaves(const oot_enh *e) { return e->autosaves; }
unsigned oot_enh_cheat_refills(const oot_enh *e) { return e->cheat_refills; }
unsigned oot_enh_equip_swaps(const oot_enh *e) { return e->equip_swaps; }
unsigned oot_enh_blasts(const oot_enh *e) { return e->blasts; }
u32 oot_enh_blast_bomb(const oot_enh *e) { return e->blast_bomb; }
unsigned oot_enh_bunny_boosts(const oot_enh *e) { return e->bn_boosts; }
unsigned oot_enh_equip_game(const oot_enh *e) { return e->equip_game; }
unsigned oot_enh_item_uses(const oot_enh *e) { return e->item_uses; }
int oot_enh_dpad_equip(const oot_enh *e) {
    return e && e->installed && !e->text_open &&
           (e->own_dpad || (e->v[OOT_ENH_DPAD_EQUIP] && e->ver->equip_fn) || (e->v[OOT_ENH_DPAD_ITEMS] && e->ver->dpad_items));
}

/* ── guest memory ── */

static u8 *ram(n64 *n, u32 a, u32 len) {
    if ((a & 0xE0000000u) != 0x80000000u) return NULL;
    u32 p = a & 0x1FFFFFFFu;
    if (p + len > RDRAM_SIZE) return NULL;
    return n->rdram + p;
}
static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void wr32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static int rd16s(const u8 *p) { return (s16)((u32)p[0] << 8 | p[1]); }
static void wr16(u8 *p, int v) { p[0] = (u8)((u32)v >> 8); p[1] = (u8)v; }
static float rdf(const u8 *p) { u32 b = rd32(p); float f; memcpy(&f, &b, 4); return f; }
static void wrf(u8 *p, float f) { u32 b; memcpy(&b, &f, 4); wr32(p, b); }

/* the N64 pad's D-pad bits */
#define N64_START 0x1000u
#define N64_DU 0x0800u
#define N64_DD 0x0400u
#define N64_DL 0x0200u
#define N64_DR 0x0100u

/* ── Camera_Update and fast text ── */

#define MSGMODE_TEXT_DISPLAYING 6                  /* the same number in both games */

static u32 play_of(n64 *n, const oot_enh *e, const u8 *cam) {
    u32 play = rd32(cam + 0x8C);
    return ram(n, play, e->ver->ps_size) ? play : 0;
}

/* The main camera aims (first person, bow, slingshot...) with nothing else in the way: the
 * right stick may aim too. Same checks as the free camera, without needing its explore modes. */
static int aim_allowed(n64 *n, oot_enh *e, u32 camaddr, const u8 *cam) {
    if (!e->v[OOT_ENH_FREECAM]) return 0;
    if (rd16s(cam + 0x164) != 0 || rd16s(cam + 0x140) != 7) return 0;
    int mode = rd16s(cam + 0x144);
    if (mode < 0 || mode > 31 || !(e->ver->aim_modes >> mode & 1)) return 0;
    const oot_ver *v = e->ver;
    u32 play = play_of(n, e, cam);
    const u8 *p = play ? ram(n, play, v->ps_size) : NULL;
    if (!p) return 0;
    if (rd16s(p + v->active_cam_id) != 0 || rd32(p + v->cam_ptrs) != camaddr) return 0;
    if (p[v->cs_state] || p[v->msg_mode] || p[v->pause_state] || p[v->pause_state + 1]) return 0;
    if (p[v->trans_mode] || p[v->trans_trigger]) return 0;
    return 1;
}

/* Twice the game's text speed, when it is safe. The game draws every character below
 * textDrawPos each update, and runs a control code (a pause, a colour, a box break) only on the
 * update where it is revealed. Moving textDrawPos on by the game's own step skips that moment,
 * so it is done only when the characters around it, up to the ones the game reveals next, are
 * plain glyphs (0x20..0xAF), and never while a per-character delay is running.
 * It runs between frames, once for each time the game has moved textDrawPos: inside the update
 * Majora's Mask writes the position back after the camera has run, which would undo it. */
static void fast_text(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    u8 *p = ram(n, play, v->ps_size);
    if (!p || p[v->msg_mode] != MSGMODE_TEXT_DISPLAYING) { e->text_pos = 0; return; }
    u8 *dp = p + v->msg_draw_pos, *dl = p + v->msg_delay, *text = p + v->msg_text;
    u32 pos = (u32)dp[0] << 8 | dp[1];
    u32 delay = (u32)dl[0] << 8 | dl[1];
    u32 step = v->msg_step;
    if (pos == e->text_pos) return;                 /* the game hasn't moved it since */
    if (delay != 0 || pos < 1) return;
    /* up to (setting) extra steps, as many as stay on plain glyphs with one step to spare: a
     * control code (colour, pause, choice, end) is left for the game to reach and handle */
    int want = e->v[OOT_ENH_FAST_TEXT];             /* 1..4, set() clamps it */
    u32 k = 0, i = pos - 1;
    while ((int)k < want && pos + (k + 2) * step < 198) {
        for (; i < pos + (k + 2) * step; i++)
            if (text[i] < 0x20 || text[i] > 0xAF) break;
        if (i < pos + (k + 2) * step) break;
        k++;
    }
    if (!k) return;
    pos += k * step;
    dp[0] = (u8)(pos >> 8); dp[1] = (u8)pos;
    e->text_pos = pos;
}

/* ── D-pad boots and tunics (OoT) ──
 * The pause menu changes boots or a tunic by writing the save's equipment and then calling the
 * game's equipment routine for Link, which sets his tunic and boots from it, the boots' walking
 * data too. A D-pad press does the same, at the start of Camera_Update for the main camera (the
 * actors have updated by then), when Link could change in the pause menu: play running with no
 * cutscene, text, pause or scene change, adult Link, the item owned. The hook writes the save and
 * has the guest call the routine, which returns to Camera_Update's entry. Camera_Update's
 * arguments and return address wait on the guest stack, under 16 bytes the routine may use for
 * its own arguments and above a marker, so the hook knows its own return when it sees it (a save
 * state made in between keeps them too). */
#define SAVE_AGE    0x04u        /* s32 linkAge: 0 is adult */
#define SAVE_EQUIPS 0x70u        /* u16: boots << 12 | tunic << 8 | shield << 4 | sword, from 1 */
#define SAVE_OWNED  0x9Cu        /* u16: the tunics from bit 8, the boots from bit 12 */
#define EQUIP_MARK  0x53504551u  /* "SPEQ" */
#define EQUIP_FRAME 48u          /* 16 argument bytes, the marker, ra, a0..a3, 8 to keep alignment */
#define BLAST_MARK  0x5350424Du  /* "SPBM" */
#define BLAST_ARGS  0x28u        /* Actor_Spawn's argument bytes; then the same as EQUIP_FRAME's */
#define BLAST_FRAME 64u

#define N64_CL 0x0002u
#define N64_B  0x4000u
#define MM_BUNNY 4
#define MM_BLAST 18
#define MM_GIANT 20

unsigned oot_enh_equip_input(oot_enh *e, unsigned buttons) {
    if (!e) return buttons;
    e->pad = buttons;
    if (buttons & N64_START & ~e->start_held) e->csk_press = 1;
    e->start_held = buttons & N64_START;
    unsigned d = buttons & (N64_DU | N64_DD | N64_DL | N64_DR), press = d & ~e->dpad_held;
    e->dpad_held = d;
    if (e->rush) return 0;          /* the pad is rush_cutscene's, but for Start */
    unsigned bpress = buttons & N64_B & ~e->b_held;
    e->b_held = buttons & N64_B;
    if (e->v[OOT_ENH_MM_MASK] == MM_BLAST && e->blast_ok && !e->text_open) {
        if (bpress && !e->blast_cool) e->blast_req = 1;
        buttons &= ~N64_B;          /* B is the mask's, as in Majora's Mask */
    }
    if (press && e->installed && e->nocam <= 4) {
        unsigned req = press & N64_DL ? N64_DL : press & N64_DR ? N64_DR : press & N64_DU ? N64_DU : N64_DD;
        if (e->v[OOT_ENH_DPAD_EQUIP] && e->ver->equip_fn) e->equip_req = req;
        if (e->v[OOT_ENH_DPAD_ITEMS] && e->ver->dpad_items && !e->own_dpad && !e->item_phase) e->item_req = req;
    }
    return e->item_phase == 2 ? buttons | N64_CL : buttons;
}

/* The equipment word after a press, or -1 when the item isn't owned. Pressing for what Link has
 * on already puts the Kokiri ones back. */
static int equip_target(unsigned req, u32 eq, u32 owned) {
    unsigned shift = req == N64_DL || req == N64_DR ? 12 : 8;
    u32 want = req == N64_DL || req == N64_DU ? 2 : 3;   /* iron boots, Goron tunic : hover, Zora */
    u32 to = (eq >> shift & 0xF) == want ? 1 : want;
    if (!(owned >> (shift + to - 1) & 1)) return -1;
    return (int)((eq & ~(0xFu << shift)) | to << shift);
}

static void equip_seen(n64 *n, oot_enh *e) {
    const u8 *sv = e->ver->equip_fn ? ram(n, e->ver->save, 0xA0) : NULL;
    e->eq_seen = sv ? ((u32)sv[SAVE_EQUIPS] << 8 | sv[SAVE_EQUIPS + 1]) + 1 : 0;
}

static int equip_start(n64 *n, oot_enh *e, u32 camaddr, u32 play) {
    unsigned req = e->equip_req;
    e->equip_req = 0;
    const oot_ver *v = e->ver;
    if (!req || !v->equip_fn || !e->v[OOT_ENH_DPAD_EQUIP] || e->own_dpad || !play) return 0;
    const u8 *p = ram(n, play, v->ps_size);
    if (!p || rd16s(p + v->active_cam_id) != 0 || rd32(p + v->cam_ptrs) != camaddr) return 0;
    if (p[v->cs_state] || p[v->msg_mode] || p[v->pause_state] || p[v->pause_state + 1]) return 0;
    if (p[v->trans_mode] || p[v->trans_trigger]) return 0;
    u8 *sv = ram(n, v->save, 0xA0);
    if (!sv || rd32(sv + SAVE_AGE) != 0) return 0;
    u32 link = rd32(p + v->player_head);
    const u8 *pl = ram(n, link, 0x440);
    if (!pl || rd16s(pl) != 0 || pl[2] != 2) return 0;             /* actor 0 in list 2: Link */
    const u8 *fn = ram(n, v->equip_fn, sizeof EQUIP_WORDS);
    if (!fn) return 0;
    for (u32 i = 0; i < sizeof EQUIP_WORDS / sizeof *EQUIP_WORDS; i++)
        if (rd32(fn + 4 * i) != EQUIP_WORDS[i]) return 0;
    u32 eq = (u32)sv[SAVE_EQUIPS] << 8 | sv[SAVE_EQUIPS + 1];
    /* Some builds (randomizer seeds) answer the D-pad themselves: the boots or tunic the press
     * is for changed since the last update without us. Leave it to the game then, or the press
     * would change them twice. */
    unsigned shift = req == N64_DL || req == N64_DR ? 12 : 8;
    if (e->eq_seen && ((eq ^ (e->eq_seen - 1)) >> shift & 0xF)) { e->equip_game++; return 0; }
    int to = equip_target(req, eq, (u32)sv[SAVE_OWNED] << 8 | sv[SAVE_OWNED + 1]);
    if (to < 0) return 0;
    u32 sp = (u32)n->cpu.gpr[29] - EQUIP_FRAME;
    u8 *st = (sp & 7) ? NULL : ram(n, sp, EQUIP_FRAME);
    if (!st) return 0;
    sv[SAVE_EQUIPS] = (u8)(to >> 8); sv[SAVE_EQUIPS + 1] = (u8)to;
    wr32(st + 16, EQUIP_MARK);
    wr32(st + 20, (u32)n->cpu.gpr[31]);
    for (int r = 0; r < 4; r++) wr32(st + 24 + 4 * (u32)r, (u32)n->cpu.gpr[4 + r]);
    n->cpu.gpr[29] = (u64)(s64)(s32)sp;
    n->cpu.gpr[4] = (u64)(s64)(s32)play;
    n->cpu.gpr[5] = (u64)(s64)(s32)link;
    n->cpu.gpr[31] = (u64)(s64)(s32)v->camera_update.addr;
    n->cpu.pc = (u64)(s64)(s32)v->equip_fn;
    e->equip_swaps++;
    return 1;
}

/* ── D-pad items (MM) ──
 * Majora's Mask: a D-pad press uses an item the way a C button would, whatever the C buttons
 * hold: up the Goron Mask, left the Deku Mask, right the Zora Mask, down the ocarina. The item is
 * lent to C-left: it and its inventory slot go on the save's C-left, one game update passes (so
 * the HUD has the button usable for it), C-left is held through two more, then the button gets
 * its own item back. The game updates every third frame; the GameState's update count says when
 * one has run. Only items in the inventory, only in play (no text, pause, cutscene or scene
 * change); the game decides the rest, as for a real C button (a mask Link can't put on there
 * does nothing). Seen in RAM: C-left is the same button for every form (buttonItems[0]). */
#define MM_BTN_ITEMS 0x4Cu       /* u8 buttonItems[4][4]: B, C-left, C-down, C-right per form */
#define MM_BTN_SLOTS 0x5Cu       /* u8 [4][4]: the inventory slot of each */
#define MM_INV       0x70u       /* u8 items[24], then masks[24] */
#define MM_INV_SLOTS 48u
#define MM_UPDATES   0x9Cu       /* GameState: u32 count of updates run */
#define ITEM_TIMEOUT 40u         /* frames: give C-left back even if the game stopped updating */

static const u8 DPAD_ITEM[4] = { 0x33, 0x00, 0x32, 0x34 };   /* up, down, left, right */

static void item_give_back(n64 *n, oot_enh *e) {
    u8 *sv = ram(n, e->ver->save, 0x100);
    if (sv && sv[MM_BTN_ITEMS + 1] == e->item_new[0] && sv[MM_BTN_SLOTS + 1] == e->item_new[1]) {
        sv[MM_BTN_ITEMS + 1] = e->item_old[0];
        sv[MM_BTN_SLOTS + 1] = e->item_old[1];
    }
    if (e->item_phase == 2) n->buttons[0] = (u16)(e->pad & 0xFFFF & ~0xC0u);
    e->item_phase = 0;
}

static void dpad_item(n64 *n, oot_enh *e) {
    const oot_ver *v = e->ver;
    if (e->item_phase) {
        const u8 *p = ram(n, e->item_play, v->ps_size);
        u32 g = p ? rd32(p + MM_UPDATES) : e->item_g;
        e->item_t++;
        if (e->item_phase == 1 && g != e->item_g) {
            e->item_phase = 2; e->item_g = g;
            n->buttons[0] |= N64_CL;
        } else if ((e->item_phase == 2 && g - e->item_g >= 2) || e->item_t > ITEM_TIMEOUT)
            item_give_back(n, e);
        return;
    }
    unsigned req = e->item_req;
    e->item_req = 0;
    u32 play = e->text_play;
    if (!req || !v->dpad_items || !e->v[OOT_ENH_DPAD_ITEMS] || e->own_dpad || !play) return;
    const u8 *p = ram(n, play, v->ps_size);
    u8 *sv = ram(n, v->save, 0x100);
    if (!p || !sv || rd16s(p + v->active_cam_id) != 0) return;
    if (p[v->cs_state] || p[v->msg_mode] || p[v->pause_state] || p[v->pause_state + 1]) return;
    if (p[v->trans_mode] || p[v->trans_trigger]) return;
    const u8 *pl = ram(n, rd32(p + v->player_head), 4);
    if (!pl || rd16s(pl) != 0 || pl[2] != 2) return;              /* actor 0 in list 2: Link */
    u8 item = DPAD_ITEM[req == N64_DU ? 0 : req == N64_DD ? 1 : req == N64_DL ? 2 : 3];
    u32 slot = 0;
    while (slot < MM_INV_SLOTS && sv[MM_INV + slot] != item) slot++;
    if (slot == MM_INV_SLOTS) return;                              /* not had */
    e->item_old[0] = sv[MM_BTN_ITEMS + 1]; e->item_old[1] = sv[MM_BTN_SLOTS + 1];
    e->item_new[0] = item; e->item_new[1] = (u8)slot;
    sv[MM_BTN_ITEMS + 1] = item; sv[MM_BTN_SLOTS + 1] = (u8)slot;
    e->item_phase = 1; e->item_play = play; e->item_g = rd32(p + MM_UPDATES); e->item_t = 0;
    e->item_uses++;
}

/* A state was loaded: what a lent item had changed is in the past (or never happened there) */
void oot_enh_state_loaded(oot_enh *e) {
    if (!e) return;
    e->far_n = 0; e->rng_held = 0;
    e->item_phase = 0; e->item_req = 0; e->equip_req = 0; e->eq_seen = 0;
    if (e->vol_used) e->vol_left = 0xFF;    /* the state may hold other volumes: check them all */
    e->as_skip = 1; e->as_main_known = 0;
    e->rush = 0; e->csk_press = 0; e->csk_play = 0; e->cs_later = 1;
    e->sz_actor = 0; e->ml_mtx = 0;
    e->bn_reg = 0; e->blast_req = 0; e->blast_cool = 0; e->blast_ok = 0;
}

/* A state is being saved (rdram is the copy going into it): if C-left holds a lent item, the copy
   gets C-left's own item back, so loading it later never leaves the lent one there */
void oot_enh_state_saving(const oot_enh *e, u8 *rdram) {
    if (!e || !e->installed) return;
    /* Link at the size the game gave him, so loading it with another size set starts from that */
    u32 sc = 0x50u + e->ver->actor_shift;
    if (e->sz_actor && (e->sz_actor & 0x1FFFFFFFu) + sc + 12u <= RDRAM_SIZE) {
        u8 *a = rdram + (e->sz_actor & 0x1FFFFFFFu);
        for (int i = 0; i < 3; i++)
            if (rdf(a + sc + 4 * i) == e->sz_wrote[i]) wrf(a + sc + 4 * i, e->sz_base[i]);
    }
    /* the run's top speed as the game has it */
    u32 gi = e->bn_reg ? MASK_AT[e->ver - VERSIONS].game_info & 0x1FFFFFFFu : 0;
    u32 gp = gi && gi + 4 <= RDRAM_SIZE ? rd32(rdram + gi) & 0x1FFFFFFFu : 0;
    if (gp && gp + REG_RUN_LIMIT + 2 <= RDRAM_SIZE && rd16s(rdram + gp + REG_RUN_LIMIT) == (int)e->bn_reg)
        wr16(rdram + gp + REG_RUN_LIMIT, (int)e->bn_base);
    if (!e->item_phase) return;
    u8 *sv = rdram + (e->ver->save & 0x1FFFFFFFu);
    if (sv[MM_BTN_ITEMS + 1] == e->item_new[0] && sv[MM_BTN_SLOTS + 1] == e->item_new[1]) {
        sv[MM_BTN_ITEMS + 1] = e->item_old[0];
        sv[MM_BTN_SLOTS + 1] = e->item_old[1];
    }
}

/* Back from a routine the hook called (the equipment one, or Actor_Spawn for the Blast Mask):
 * Camera_Update's registers as they were. 1 when it was one of ours. */
static void blast_back(n64 *n, oot_enh *e, u32 bomb);
static int equip_return(n64 *n, oot_enh *e) {
    if ((u32)n->cpu.gpr[31] != e->ver->camera_update.addr) return 0;
    u32 sp = (u32)n->cpu.gpr[29], len = EQUIP_FRAME, at = 16;
    const u8 *st = ram(n, sp, BLAST_FRAME);
    if (!st) return 0;
    if (rd32(st + 16) != EQUIP_MARK) {
        if (rd32(st + BLAST_ARGS) != BLAST_MARK) return 0;
        len = BLAST_FRAME; at = BLAST_ARGS;
        blast_back(n, e, (u32)n->cpu.gpr[2]);
    }
    n->cpu.gpr[31] = (u64)(s64)(s32)rd32(st + at + 4);
    for (int r = 0; r < 4; r++) n->cpu.gpr[4 + r] = (u64)(s64)(s32)rd32(st + at + 8 + 4 * (u32)r);
    n->cpu.gpr[29] = (u64)(s64)(s32)(sp + len);
    return 1;
}

static void mask_powers(n64 *n, oot_enh *e, u32 play);
static void navi_optional(n64 *n, oot_enh *e, u32 play);
static void tatl_optional(n64 *n, oot_enh *e, u32 play);
static int blast_start(n64 *n, oot_enh *e, u32 play);
static int h_camera_update(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    int back = equip_return(n, e);
    u8 *cam = ram(n, (u32)n->cpu.gpr[5], 0x170);
    if (!cam) return 0;
    e->explore_cam = 0;
    e->call_sp = 0;
    unflip(n, e);
    int id = rd16s(cam + 0x164);
    /* the PlayState, for the text between frames; any camera will do (a conversation often has
     * its own, and then the main one may not update) */
    u32 play = play_of(n, e, cam);
    if (play) { e->text_play = play; e->text_age = 0; }
    e->nocam = 0;
    if (id != 0) return 0;                          /* the rest only for the main camera */
    if (!back) mask_powers(n, e, play);
    if (e->v[OOT_ENH_NO_NAVI_CALL] && e->ver->intro_game == 1) navi_optional(n, e, play);
    if (e->v[OOT_ENH_NO_NAVI_CALL] && e->ver->intro_game == 2) tatl_optional(n, e, play);
    if (e->equip_req && equip_start(n, e, (u32)n->cpu.gpr[5], play)) return 1;
    if (e->blast_req && blast_start(n, e, play)) return 1;
    equip_seen(n, e);
    e->ticks++;
    e->aim = aim_allowed(n, e, (u32)n->cpu.gpr[5], cam);
    return 0;
}

static int h_normal(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    e->explore_cam = (u32)n->cpu.gpr[4];
    return 0;
}

/* ── the free camera ── */

static int free_look_allowed(n64 *n, oot_enh *e, u32 camaddr, const u8 *cam) {
    if (!e->v[OOT_ENH_FREECAM] || e->explore_cam != camaddr) return 0;
    if (rd16s(cam + 0x164) != 0 || rd16s(cam + 0x140) != 7) return 0;   /* main camera, active */
    const oot_ver *v = e->ver;
    u32 play = play_of(n, e, cam);
    if (!play) return 0;
    const u8 *p = ram(n, play, v->ps_size);
    int act = rd16s(p + v->active_cam_id);
    if (act != 0 || rd32(p + v->cam_ptrs) != camaddr) return 0;          /* a cutscene's camera is on */
    if (p[v->cs_state] != 0) return 0;                                   /* cutscene */
    if (p[v->msg_mode] != 0) return 0;                                   /* a text box */
    if (p[v->pause_state] || p[v->pause_state + 1]) return 0;            /* the pause menu (u16) */
    if (p[v->trans_mode] != 0 || p[v->trans_trigger] != 0) return 0;     /* a screen transition */
    return 1;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The scene's own walls, so the free camera doesn't look through them: PlayState colCtx starts with the scene's CollisionHeader: vertex count +0x0C, vertices (s16 x,y,z) +0x10,
 * polygon count +0x14, polygons +0x18. A polygon is 16 bytes: type, three vertex indices (low 13
 * bits; bit 13 of the first one is "the camera ignores this"), a normal in 1/32767 units and the
 * plane's distance. Actors' collision (doors, moving platforms) isn't checked.
 *
 * Returns how far along a->b the first wall facing a is, 0..1, or 1 when there's none. */
#define CAM_GAP 10.0f                                /* how far the eye stays off a wall */
static float wall_along(n64 *n, const oot_ver *v, u32 play, const float a[3], const float b[3]) {
    const u8 *ps = ram(n, play + v->col_header, 4);
    const u8 *h = ps ? ram(n, rd32(ps), 0x1C) : NULL;
    if (!h) return 1.0f;
    u32 nv = (u32)rd16s(h + 0x0C) & 0xFFFF, np = (u32)rd16s(h + 0x14) & 0xFFFF;
    const u8 *vtx = ram(n, rd32(h + 0x10), nv * 6), *poly = ram(n, rd32(h + 0x18), np * 16);
    if (!vtx || !poly || !nv) return 1.0f;
    float lo[3], hi[3], best = 1.0f;
    for (int k = 0; k < 3; k++) { lo[k] = fminf(a[k], b[k]) - 1; hi[k] = fmaxf(a[k], b[k]) + 1; }
    for (u32 i = 0; i < np; i++) {
        const u8 *p = poly + i * 16;
        u32 ia = (u32)rd16s(p + 2) & 0xFFFF;
        if (ia & 0x2000) continue;                                   /* the camera ignores it */
        u32 iv[3] = { ia & 0x1FFF, (u32)rd16s(p + 4) & 0x1FFF, (u32)rd16s(p + 6) & 0x1FFF };
        if (iv[0] >= nv || iv[1] >= nv || iv[2] >= nv) continue;
        float nx = rd16s(p + 8) / 32767.0f, ny = rd16s(p + 10) / 32767.0f, nz = rd16s(p + 12) / 32767.0f;
        float d = (float)rd16s(p + 14);
        float da = nx * a[0] + ny * a[1] + nz * a[2] + d, db = nx * b[0] + ny * b[1] + nz * b[2] + d;
        if (!(da >= 0.0f && db < 0.0f)) continue;                    /* crosses its face, from the front */
        float t = da / (da - db);
        if (t >= best) continue;
        float q[3] = { a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t };
        float v[3][3];
        int out = 0;
        for (int k = 0; k < 3; k++) {
            const u8 *w = vtx + iv[k] * 6;
            v[k][0] = (float)rd16s(w); v[k][1] = (float)rd16s(w + 2); v[k][2] = (float)rd16s(w + 4);
        }
        /* a cheap box test first: most polygons are nowhere near the line */
        for (int k = 0; k < 3 && !out; k++)
            out = (v[0][k] < lo[k] && v[1][k] < lo[k] && v[2][k] < lo[k]) ||
                  (v[0][k] > hi[k] && v[1][k] > hi[k] && v[2][k] > hi[k]);
        if (out) continue;
        /* inside the triangle: q is on the inner side of all three edges (seen along the normal) */
        int inside = 1;
        for (int k = 0; k < 3 && inside; k++) {
            const float *e0 = v[k], *e1 = v[(k + 1) % 3];
            float ex = e1[0] - e0[0], ey = e1[1] - e0[1], ez = e1[2] - e0[2];
            float qx = q[0] - e0[0], qy = q[1] - e0[1], qz = q[2] - e0[2];
            float cx = ey * qz - ez * qy, cy = ez * qx - ex * qz, cz = ex * qy - ey * qx;
            if (cx * nx + cy * ny + cz * nz < -1.0f) inside = 0;     /* a unit of slack on the edges */
        }
        if (inside) best = t;
    }
    return best;
}

/* Where the eye goes for a yaw and pitch, d from at: above the floor under Link, and in front of
 * any wall between Link and it. Returns its distance from at. */
static float place(n64 *n, oot_enh *e, u8 *cam, const float at[3], float d, float yaw, float pitch,
                   float ne[3]) {
    float cp = cosf(pitch);
    ne[0] = at[0] + d * cp * sinf(yaw); ne[1] = at[1] + d * sinf(pitch); ne[2] = at[2] + d * cp * cosf(yaw);
    float floor_y = rdf(cam + 0x104) + 12.0f;         /* stay above the floor under Link */
    if (ne[1] < floor_y) ne[1] = floor_y;
    /* a wall between Link and the camera: the camera comes in to stay CAM_GAP in front of it. The
     * ray runs CAM_GAP past the eye, so a wall just behind an eye already pulled in still counts. */
    u32 play = play_of(n, e, cam);
    float dn = sqrtf((ne[0] - at[0]) * (ne[0] - at[0]) + (ne[1] - at[1]) * (ne[1] - at[1]) +
                     (ne[2] - at[2]) * (ne[2] - at[2]));
    if (play && dn > 1.0f) {
        float k = (dn + CAM_GAP) / dn, far[3];
        for (int i = 0; i < 3; i++) far[i] = at[i] + (ne[i] - at[i]) * k;
        float t = wall_along(n, e->ver, play, at, far);
        if (t < 1.0f) {
            float keep = fmaxf(t * (dn + CAM_GAP) - CAM_GAP, CAM_GAP) / dn;
            for (int i = 0; i < 3; i++) ne[i] = at[i] + (ne[i] - at[i]) * keep;
            dn *= keep;
        }
    }
    return dn;
}

/* Closer than this to Link, the eye would be in his head. The stick doesn't turn the camera
 * into a wall past that point: it stops there, and turning back or up still works. */
#define CAM_MIN_REACH 45.0f

static void steer(n64 *n, oot_enh *e, u8 *cam) {
    float at[3] = { rdf(cam + 0x50), rdf(cam + 0x54), rdf(cam + 0x58) };
    float eye[3] = { rdf(cam + 0x5C), rdf(cam + 0x60), rdf(cam + 0x64) };
    float o[3] = { eye[0] - at[0], eye[1] - at[1], eye[2] - at[2] };
    float d = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
    if (!(d > 20.0f) || d > 5000.0f) { e->active = 0; return; }

    float sx = clampf(e->ax / 80.0f, -1.0f, 1.0f), sy = clampf(e->ay / 80.0f, -1.0f, 1.0f);
    float mag = sqrtf(sx * sx + sy * sy);
    int moved = mag > 0.15f;
    if (!e->active) {
        if (!moved) return;                           /* nothing to take over yet */
        e->active = 1;
        e->yaw = atan2f(o[0], o[2]);
        e->pitch = asinf(clampf(o[1] / d, -1.0f, 1.0f));
        e->idle = 0;
        e->reach = 0.0f;
    }
    float ne[3], len;
    if (moved) {
        /* a deadzone that rescales, so the speed starts at zero */
        float k = (mag - 0.15f) / 0.85f / mag;
        float spd = 2.6f * (float)e->v[OOT_ENH_CAM_SPEED] / 100.0f * 0.05f;   /* radians per update */
        float dx = sx * k * (e->v[OOT_ENH_CAM_INVERT_X] ? -1.0f : 1.0f);
        float dy = sy * k * (e->v[OOT_ENH_CAM_INVERT_Y] ? -1.0f : 1.0f);
        float yaw = e->yaw - dx * spd;                /* stick right turns the view right */
        float pitch = clampf(e->pitch - dy * spd * 0.7f, -0.10f, 1.35f);   /* stick up tilts it up */
        if (yaw > 3.14159265f) yaw -= 6.2831853f;
        if (yaw < -3.14159265f) yaw += 6.2831853f;
        /* the turn as asked, then without the part that runs into a wall: only the new pitch,
         * only the new yaw, neither. The first that keeps its distance, else the farthest. */
        const float try_yaw[4] = { yaw, e->yaw, yaw, e->yaw }, try_pitch[4] = { pitch, pitch, e->pitch, e->pitch };
        float best = -1.0f;
        for (int i = 0; i < 4; i++) {
            float c[3], l = place(n, e, cam, at, d, try_yaw[i], try_pitch[i], c);
            if (l > best + 0.01f) {
                best = l; memcpy(ne, c, sizeof c);
                e->yaw = try_yaw[i]; e->pitch = try_pitch[i];
            }
            if (l >= CAM_MIN_REACH) break;
        }
        len = best;
        e->idle = 0;
    } else if (e->v[OOT_ENH_CAM_IDLE] > 0 && ++e->idle >= (unsigned)e->v[OOT_ENH_CAM_IDLE]) {
        e->active = 0;                                /* the game's camera takes over again */
        return;
    } else {
        len = place(n, e, cam, at, d, e->yaw, e->pitch, ne);
    }
    /* coming in is instant (no clipping); going back out after a wall eases, 30% of the gap per
     * update, so the view doesn't jump */
    if (e->reach > 0.0f && len > e->reach + 1.0f) {
        float keep = (e->reach + (len - e->reach) * 0.3f) / len;
        for (int i = 0; i < 3; i++) ne[i] = at[i] + (ne[i] - at[i]) * keep;
        len *= keep;
    }
    e->reach = len;
    for (int i = 0; i < 3; i++) { wrf(cam + 0x5C + 4 * i, ne[i]); wrf(cam + 0x74 + 4 * i, ne[i]); }
    e->steered++;
}

/* Whether the function at fn builds the address target in its first nw words: a lui, then an
 * addiu, load or store off that register within the next 11 words. Data that is only written
 * (never matched by an expected word) is checked this way before the first write. */
static int code_refs(n64 *n, u32 fn, int nw, u32 target) {
    const u8 *c = ram(n, fn, (u32)nw * 4);
    if (!c) return 0;
    for (int i = 0; i < nw; i++) {
        u32 w = rd32(c + 4 * i);
        if (w >> 26 != 0x0F) continue;                               /* lui */
        u32 rt = w >> 16 & 31, hi = w << 16;
        for (int j = i + 1; j < nw && j < i + 12; j++) {
            u32 x = rd32(c + 4 * j), op = x >> 26;
            if ((x >> 21 & 31) != rt) continue;
            if (op == 0x09 || (op >= 0x20 && op <= 0x25) || (op >= 0x28 && op <= 0x2B))
                if (hi + (u32)(s32)(s16)(x & 0xFFFF) == target) return 1;
        }
    }
    return 0;
}

static int h_quake_update(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    u32 camaddr = (u32)n->cpu.gpr[4];
    u8 *cam = ram(n, camaddr, 0x170);
    if (cam) {
        if (free_look_allowed(n, e, camaddr, cam)) steer(n, e, cam);
        else e->active = 0;
    }
    e->explore_cam = 0;
    if (e->v[OOT_ENH_NO_SHAKE] && !e->quake_ok)   /* the loop's end, sQuakeRequests + 4 * 0x24 */
        e->quake_ok = code_refs(n, e->ver->quake_update.addr, 320, e->ver->quake_requests + 0x90) ? 1 : -1;
    if (e->v[OOT_ENH_NO_SHAKE] && e->quake_ok > 0) {
        /* sQuakeRequests[4] (0x24 bytes each): zero the amplitude fields
         * (y, x, fov, upPitchOffset) and let the game run its timers. */
        u8 *q = ram(n, e->ver->quake_requests, 4 * 0x24);
        if (q)
            for (int i = 0; i < 4; i++) memset(q + i * 0x24 + 0x0C, 0, 8);
    }
    return 0;
}

/* ── no low-health beep ── */

static int h_health_critical(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    if (!e->v[OOT_ENH_NO_LOWHP_BEEP]) return 0;
    /* only step in when the game would say "critical" (healthCapacity, then health, in
     * gSaveContext), so every other call runs the real function untouched */
    const u8 *sv = ram(n, e->ver->save + e->ver->hp_cap, 4);
    if (!sv) return 0;
    int cap = rd16s(sv), hp = rd16s(sv + 2);
    int crit = cap <= 0x50 ? 0x10 : cap <= 0xA0 ? 0x18 : cap <= 0xF0 ? 0x20 : 0x2C;
    if (!(crit >= hp && hp > 0)) return 0;
    n->cpu.gpr[2] = 0;
    rec_return(n);
    return 1;
}

/* ── no call from Navi (Tatl) ──
 * The voice is a plain sound effect with ids other things share (the fairy's own actor plays them
 * too), so it is only kept quiet when the HUD's call asked for it: the HUD's entry notes its stack
 * pointer, and a sound with one of the two ids that starts from deeper in that call's stack (it
 * plays it itself or through one helper) is skipped. The note is gone after one sound or by the
 * next camera update, whichever is first; the icon still flashes. */
#define VOICE_HEY    0x685Fu
#define VOICE_LISTEN 0x6843u

static int h_navi_call(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    u32 st = (u32)n->cpu.gpr[5] & 0xFFFF;
    e->call_sp = e->v[OOT_ENH_NO_NAVI_CALL] &&
                 (st == e->ver->call_state[0] || st == e->ver->call_state[1]) ? (u32)n->cpu.gpr[29] : 0;
    return 0;
}

static int h_sfx(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    if (!e->call_sp) return 0;
    u32 sp = (u32)n->cpu.gpr[29], id = (u32)n->cpu.gpr[4] & 0xFFFF;
    if (!(sp < e->call_sp && e->call_sp - sp <= 0x100)) return 0;
    if (id != VOICE_HEY && id != VOICE_LISTEN) return 0;
    e->call_sp = 0;
    e->muted++;
    rec_return(n);                                  /* returns nothing */
    return 1;
}

/* Ocarina of Time's forced talks with Navi come from an invisible actor (ElfMsg, 0x011B) placed
 * where the game wants a word: while Link is in its area it gives him the message it holds as
 * Player's naviTextId, -(0x100 + (params & 0xFF)) when params bit 15 is clear, which makes him
 * stop and talk, or +(0x100 + ...) when it is set, which only flashes C-up. So once an update (after
 * the actors', from the main camera) each of them has the bit set: Navi still has the same thing
 * to say, on C-up, and saying it still sets the actor's switch flag (params bits 8-13) and ends
 * it, as a forced talk does. One that came this update may already have handed over its
 * negative id: that is turned positive too (Player+0x680, seen on N64 1.0; it is only rewritten
 * when it holds exactly that actor's negative id). */
#define OOT_ELF_MSG      0x011B
#define OOT_NAVI_TEXT    0x680u

static void navi_optional(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    const u8 *p = play ? ram(n, play, v->ps_size) : NULL;
    if (!p) return;
    u8 *pl = ram(n, rd32(p + v->player_head), OOT_NAVI_TEXT + 2);
    for (u32 cat = 0; cat < 12; cat++) {
        u32 a = rd32(p + 0x1C24u + 0xCu + cat * 8u + 4u);
        for (int k = 0; k < 256 && a; k++) {
            u8 *x = ram(n, a, 0x128);
            if (!x) break;
            if (rd16s(x) == OOT_ELF_MSG && !(x[0x1C] & 0x80)) {
                int text = 0x100 + x[0x1D];
                x[0x1C] |= 0x80;
                if (pl && rd16s(pl + OOT_NAVI_TEXT) == -text) { pl[OOT_NAVI_TEXT] = (u8)(text >> 8); pl[OOT_NAVI_TEXT + 1] = (u8)text; }
                e->unforced++;
            }
            a = rd32(x + 0x124);
        }
    }
}

/* Majora's Mask's forced talks with Tatl come from several actors (ElfMsg, ElfMsg3, ElfMsg4,
 * ElfMsg6 and others) that each update write Player's tatlTextId: negative makes Link stop and
 * talk, positive only flashes C-up. Player zeroes it at the end of its own update and reads it at
 * the start of the next, so once an update (after the actors', from the main camera) a negative
 * one is turned positive: Tatl still has the same thing to say, on C-up, and saying it still ends
 * the actor that asked, as a forced talk does. Tatl (EnElf, Player+0xA80) may already have taken
 * the negative id as "talk now" (her auto-accept flag, 1 << 16): that is cleared with it. */
#define MM_TATL_ACTOR 0xA80u
#define MM_TATL_TEXT  0xA84u
#define MM_TALK_AUTO  0x00010000u

static void tatl_optional(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    const u8 *p = play ? ram(n, play, v->ps_size) : NULL;
    u8 *pl = p ? ram(n, rd32(p + v->player_head), MM_TATL_TEXT + 2) : NULL;
    if (!pl) return;
    int text = rd16s(pl + MM_TATL_TEXT);
    if (text >= 0) return;
    wr16(pl + MM_TATL_TEXT, -text);
    u8 *tatl = ram(n, rd32(pl + MM_TATL_ACTOR), 8);
    if (tatl) wr32(tatl + 4, rd32(tatl + 4) & ~MM_TALK_AUTO);
    e->unforced++;                                  /* once an update while one is asking */
}

/* ── fast chests ──
 * An item from a chest comes with one of two ways of opening it: the long one (Link kneels while
 * the lid creaks open and the camera closes in, then the item rises) or the short one (he flips
 * the lid and holds the item up). The get-item table's draw id says which: positive is long,
 * negative short; every other reader of it takes its absolute value. Player's give-item function
 * runs each frame Link stands at a chest, with a0 = Player and the chest's (negative) getItemId in
 * Player. With the switch on, the hook makes that entry's draw id negative for the frame, so the
 * function takes the short way; the byte goes back at the next camera update or the end of the
 * frame, whichever is first, so the table is never left changed. The Player overlay is loaded at
 * run time, so the hook is an overlay hook and checks entry 0 of the table as well. */
static void unflip(n64 *n, oot_enh *e) {
    if (!e->flipped) return;
    u8 *d = ram(n, e->flipped, 1);
    if (d && (s8)*d < 0) *d = (u8)-(s8)*d;
    e->flipped = 0;
}

static int h_give_item(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    const oot_ver *v = e->ver;
    if (!e->v[OOT_ENH_FAST_CHESTS] || e->flipped) return 0;
    u8 *pl = ram(n, (u32)n->cpu.gpr[4], v->gi_id + 2u);
    u8 *t = ram(n, v->gi_table, v->gi_count * 6u);
    if (!pl || !t || memcmp(t, v->gi_first, 6)) return 0;
    int id = v->gi_wide ? rd16s(pl + v->gi_id) : (s8)pl[v->gi_id];
    if (id >= 0 || -id > v->gi_count) return 0;
    u8 *d = t + (u32)(-id - 1) * 6u + 2u;
    if ((s8)*d <= 0) return 0;
    *d = (u8)-(s8)*d;
    e->flipped = v->gi_table + (u32)(-id - 1) * 6u + 2u;
    e->flips++;
    return 0;
}

/* ── the D-pad in menus ──
 * Both games move menu cursors with the stick only. While gameplay runs the cameras update
 * every frame; in the pause menu, on the title and the file select they don't. So a menu is up
 * when no camera has run for a few frames (the first frames after the hooks go in, before a
 * camera has had the chance, don't count). Text boxes don't count: the ocarina is one, and a
 * host may have the C buttons (its notes) on the D-pad. Outside menus the D-pad is left alone. */

static void menu_check(n64 *n, oot_enh *e) {
    (void)n;
    if (e->nocam < 1000) e->nocam++;
    e->menu = e->installed && e->v[OOT_ENH_DPAD_MENUS] && e->nocam > 4;
    if (e->nocam > 4 || !e->v[OOT_ENH_FREECAM]) e->aim = 0;   /* no camera for a while: paused, a menu */
}

int oot_enh_menu_up(const oot_enh *e) { return e && e->menu; }

int oot_enh_menu_stick(const oot_enh *e, unsigned buttons, int *x, int *y) {
    if (!e || !e->menu || !(buttons & (N64_DU | N64_DD | N64_DL | N64_DR))) return 0;
    if (*x < -16 || *x > 16 || *y < -16 || *y > 16) return 0;   /* the stick is in use */
    int dx = (buttons & N64_DR ? 1 : 0) - (buttons & N64_DL ? 1 : 0);
    int dy = (buttons & N64_DU ? 1 : 0) - (buttons & N64_DD ? 1 : 0);
    if (!dx && !dy) return 0;
    *x = dx * 80; *y = dy * 80;
    ((oot_enh *)e)->dpad_frames++;
    return 1;
}

/* ── the right stick aims ──
 * Where the main stick aims (first person, bow, slingshot, hookshot, boomerang) the right
 * stick, which the free camera has, adds to it: stick up looks up, unlike the game's own
 * flight-style main stick. The camera settings' invert switches apply. */
#define AIM_DEAD 12

int oot_enh_aim_stick(const oot_enh *e, int *x, int *y) {
    if (!e || !e->aim || !e->installed) return 0;
    int ax = e->ax, ay = e->ay;
    if (ax > -AIM_DEAD && ax < AIM_DEAD) ax = 0;
    if (ay > -AIM_DEAD && ay < AIM_DEAD) ay = 0;
    if (!ax && !ay) return 0;
    if (e->v[OOT_ENH_CAM_INVERT_X]) ax = -ax;
    if (!e->v[OOT_ENH_CAM_INVERT_Y]) ay = -ay;     /* the game's stick up looks down */
    int nx = *x + ax, ny = *y + ay;
    *x = nx < -80 ? -80 : nx > 80 ? 80 : nx;
    *y = ny < -80 ? -80 : ny > 80 ? 80 : ny;
    ((oot_enh *)e)->aim_frames++;
    return 1;
}

/* ── fast song playback ──
 * After Link plays a song, the game shows its notes and plays it back, then says which song it
 * was and does what the song does. The playback waits on a byte the audio code clears after the
 * last note; clearing it as soon as the playback starts ends it there, as if it had played out:
 * the game goes on to the song's name and its effect on the next update, and the audio, which
 * reads the same byte, doesn't play the notes. Only while the game is in that display. */
static void fast_song(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    u8 *p = ram(n, play, v->ps_size);
    u8 *b = ram(n, v->song_playback, 1);
    if (!p || !b || p[v->msg_mode] != v->song_shown || *b == 0) return;
    *b = 0;
    e->song_skips++;
}

/* ── short Song of Time swirl (MM) ──
 * Going back to the first day plays a cutscene of about 18 seconds: a swirl, then white, then
 * Link is sent to the clock tower. The cutscene's frame counter is moved from just past its start
 * (the swirl has begun) to one frame before the command that sends Link on, so the white screen
 * and the trip come about 14 seconds sooner. Only for that cutscene: its script is recognised by
 * its first four words. The save the game makes on arrival is the same either way. */
static void fast_sot(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    if (!v->sot_from) return;
    u8 *p = ram(n, play, v->ps_size);
    if (!p || p[v->cs_state] != 2) return;
    u8 *s = ram(n, rd32(p + v->cs_state - 4), 16);
    if (!s) return;
    for (int i = 0; i < 4; i++) if (rd32(s + 4 * i) != v->sot_script[i]) return;
    u8 *f = p + v->cs_state + 8;                  /* the cutscene's current frame, s16 */
    int cur = rd16s(f);
    if (cur < v->sot_from || cur >= v->sot_to) return;
    f[0] = v->sot_to >> 8; f[1] = (u8)v->sot_to;
    e->sot_skips++;
}

/* ── short Song of Double Time swirl (MM) ──
 * After the Song of Double Time and "Yes", the clock is set forward at once, then a swirl of
 * clocks plays for about 6 seconds before the trip to the new time. The swirl is an effect actor
 * with its own countdown to that trip (no cutscene). Once about a second of it has played, the
 * countdown is set to 2, so the trip comes about 4 seconds sooner. Only for that actor with the
 * params it has for Double Time. */
static void fast_double_time(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    if (!v->dt_list) return;
    u8 *p = ram(n, play, v->ps_size);
    if (!p) return;
    u32 a = rd32(p + v->dt_list);
    for (int k = 0; k < 64 && a; k++) {
        u8 *x = ram(n, a, v->dt_timer + 2);
        if (!x) return;
        if (rd16s(x) == v->dt_actor && rd16s(x + 0x1C) == v->dt_params) {
            int cur = rd16s(x + v->dt_timer);
            if (cur > 2 && cur <= v->dt_from) { x[v->dt_timer] = 0; x[v->dt_timer + 1] = 2; e->dt_skips++; }
            return;
        }
        a = rd32(x + v->actor_next);
    }
}

/* ── short Song of Soaring departure (MM) ──
 * After the Song of Soaring and "Yes", Link is lifted in a red void with feathers for about
 * 7 seconds before the trip. That is an effect actor counting its own frames up to the trip, each
 * step of the effect starting at a set count. Once the void has turned red (count 30; moving the
 * count faster before that leaves the void cyan), the count is moved on by one more each time the
 * game moves it, so every later step still comes, in order, at twice the pace, and the trip comes
 * sooner. The save is the same either way. */
static void fast_soaring(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    if (!v->dt_list || !v->sc_actor) return;
    u8 *p = ram(n, play, v->ps_size);
    if (!p) return;
    u32 a = rd32(p + v->dt_list);
    for (int k = 0; k < 64 && a; k++) {
        u8 *x = ram(n, a, v->sc_count + 4);
        if (!x) return;
        if (rd16s(x) == v->sc_actor && rd16s(x + 0x1C) == v->sc_params) {
            s32 cur = (s32)rd32(x + v->sc_count);
            if (cur >= v->sc_from && cur < v->sc_to - 1 && cur != e->sc_last) {
                if (!e->sc_on) { e->sc_on = 1; e->sc_skips++; }
                cur++;
                x[v->sc_count] = 0; x[v->sc_count + 1] = 0;
                x[v->sc_count + 2] = (u8)(cur >> 8); x[v->sc_count + 3] = (u8)cur;
                e->sc_last = cur;
            }
            return;
        }
        a = rd32(x + v->actor_next);
    }
    e->sc_on = 0; e->sc_last = -1;
}

/* ── short warp song arrival (OoT) ──
 * After a warp song, Link arrives in a cutscene of about five seconds: the camera circles the
 * warp pad, the screen flashes white, then he appears. Its frame counter is moved from just past
 * its start to one frame before its "stop the cutscene" command, so the game camera comes back at
 * once and Link appears in his column of light about three seconds sooner (the light is its own
 * actor and keeps its own timing). The arrival scripts of all six songs begin with the same two
 * screen fades, so they are known by those first ten words (the second word, the last frame, is
 * left out: the Prelude's differs); the stop command (misc type 0xC) is looked up in the script.
 * The departure is left alone: its length comes from the warp light actor, not the script. */
static const u32 warp_in_head[10] = {
    5, 0, 0x2D, 1, 0x00050024, 0x002E002E, 0x2D, 1, 0x0001001E, 0x00230023,
};

static void fast_warp_in(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    u8 *p = ram(n, play, v->ps_size);
    if (!p || p[v->cs_state] != 2) return;
    u8 *s = ram(n, rd32(p + v->cs_state - 4), 0x400);
    if (!s) return;
    for (int i = 0; i < 10; i++) if (i != 1 && rd32(s + 4 * i) != warp_in_head[i]) return;
    int stop = 0;
    for (int i = 10; i + 2 < 0x100; i++)          /* {3, 1 entry, type 0xC | start frame} */
        if (rd32(s + 4 * i) == 3 && rd32(s + 4 * i + 4) == 1 && rd16s(s + 4 * i + 8) == 0xC) {
            stop = rd16s(s + 4 * i + 10);
            break;
        }
    if (stop < 2) return;
    u8 *f = p + v->cs_state + 8;
    int cur = rd16s(f), to = stop - 1;
    if (cur < 1 || cur >= to) return;
    f[0] = to >> 8; f[1] = (u8)to;
    e->warp_skips++;
}

/* ── skipped area intros ──
 * The first time Link enters some areas, the camera pans over the place for 4 to 10 seconds,
 * with the area's name, before he has control. Each pan is a cutscene; its frame counter is
 * moved from just past its start to one frame before its end, so the game ends it the way it
 * would have: the game camera comes back and Link can move. The area's name card, which shows
 * during the pan, isn't shown. Only the pans listed here, each known by its game, scene, its
 * script's command count and last frame (watched for each one; the save after the skip is the
 * same as after the whole pan). Every other cutscene, story scenes included, plays as is.
 * In Ocarina of Time a pan's script holds a "stop the cutscene" command (misc type 0xC), and its
 * frame is in the table; the jump goes to one frame before it. In Majora's Mask a pan just runs
 * to its last frame (stop is 0 there), so the jump goes to one frame before that. */
static const struct { u8 game, scene, cmds; u16 last, stop; } area_intros[] = {
    { 1, 0x02, 4, 0x12C, 130 },   /* Inside Jabu-Jabu's Belly */
    { 1, 0x43, 4, 0x118, 135 },   /* Temple of Time */
    { 1, 0x52, 7, 0x4DF, 170 },   /* Kakariko Village */
    { 1, 0x53, 4, 0x10E, 130 },   /* Graveyard */
    { 1, 0x57, 4, 0x12C, 130 },   /* Lake Hylia */
    { 1, 0x58, 4, 0x127, 130 },   /* Zora's Domain */
    { 1, 0x59, 4, 0x186, 200 },   /* Zora's Fountain */
    { 1, 0x5A, 4, 0x1CC, 185 },   /* Gerudo Valley */
    { 1, 0x5C, 6, 0x186, 260 },   /* Desert Colossus */
    { 1, 0x5D, 4, 0x118, 150 },   /* Gerudo's Fortress */
    { 1, 0x5F, 4, 0x4BF, 125 },   /* Hyrule Castle */
    { 1, 0x60, 6, 0x50B, 190 },   /* Death Mountain Trail */
    { 1, 0x62, 4, 0x10E, 125 },   /* Goron City */
    { 1, 0x63, 4, 0x12C, 135 },   /* Lon Lon Ranch */
    { 2, 0x13, 3, 0x0BE, 0 },     /* Ikana Canyon */
    { 2, 0x16, 3, 0x0A0, 0 },     /* Stone Tower Temple */
    { 2, 0x18, 2, 0x0A0, 0 },     /* Stone Tower Temple, inverted */
    { 2, 0x1B, 3, 0x078, 0 },     /* Woodfall Temple */
    { 2, 0x21, 3, 0x078, 0 },     /* Snowhead Temple */
    { 2, 0x2B, 3, 0x0BE, 0 },     /* Deku Palace */
    { 2, 0x32, 2, 0x0BE, 0 },     /* Goron Shrine */
    { 2, 0x33, 3, 0x0DC, 0 },     /* Zora Hall */
    { 2, 0x35, 3, 0x0BE, 0 },     /* Romani Ranch */
    { 2, 0x37, 3, 0x0BE, 0 },     /* Great Bay Coast */
    { 2, 0x43, 3, 0x0B4, 0 },     /* Ikana Graveyard */
    { 2, 0x45, 2, 0x0B4, 0 },     /* Southern Swamp */
    { 2, 0x46, 2, 0x0B4, 0 },     /* Woodfall */
    { 2, 0x4A, 2, 0x0AA, 0 },     /* Waterfall Rapids */
    { 2, 0x58, 2, 0x0B3, 0 },     /* Stone Tower */
    { 2, 0x5C, 3, 0x0BE, 0 },     /* Snowhead */
    { 2, 0x6A, 2, 0x0BE, 0 },     /* Gorman Track */
};

static void skip_area_intro(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    if (!v->scene_num) return;
    u8 *p = ram(n, play, v->ps_size);
    if (!p || p[v->cs_state] != 2) return;
    u8 *s = ram(n, rd32(p + v->cs_state - 4), 0x400);
    if (!s) return;
    int scene = rd16s(p + v->scene_num), cmds = (int)rd32(s), last = (int)rd32(s + 4), want = -1;
    for (unsigned i = 0; i < sizeof area_intros / sizeof *area_intros; i++)
        if (area_intros[i].game == v->intro_game && area_intros[i].scene == scene &&
            area_intros[i].cmds == cmds && area_intros[i].last == last)
            want = area_intros[i].stop;
    if (want < 0) return;
    int stop = last;
    if (want) {
        stop = 0;
        for (int i = 2; i + 2 < 0x100; i++)       /* {3, 1 entry, type 0xC | start frame} */
            if (rd32(s + 4 * i) == 3 && rd32(s + 4 * i + 4) == 1 && rd16s(s + 4 * i + 8) == 0xC) {
                stop = rd16s(s + 4 * i + 10);
                break;
            }
        if (stop != want) return;
    }
    u8 *f = p + v->cs_state + 8;
    int cur = rd16s(f), to = stop - 1;
    if (cur < 1 || cur >= to) return;
    f[0] = (u8)(to >> 8); f[1] = (u8)to;
    e->intro_skips++;
}

/* ── skip cutscenes with Start (OoT) ──
 * Pressing Start while a cutscene plays (the game itself ignores Start then) jumps it to its end.
 * The script is read, with every command bounds-checked: the end is one frame before its
 * "go to an area" command (0x3E8) or its "stop the cutscene" command (misc type 0xC), whichever
 * the script has, the destination first. Scripts with neither are left alone: those are ended by
 * an actor or a timer, and jumping them was seen to lose flags the actor sets on the way. On the
 * way the frame is stepped onto the start of each misc command (type 3) one game update at a
 * time, so the flags and settings they set are set; then it goes to the end, and the game ends
 * the cutscene its own way. Not while a text box with a choice or an ocarina prompt is up or
 * still to come before the end, not in the title's demo, and only with a file loaded. Watched for
 * the entrance cutscenes of the US GameCube build: the save after a skip is the same as after the
 * whole cutscene, Link ends up in the same place, and the next area is the same. Only those are
 * jumped. One that starts later in an area is run through instead (below): a Great Fairy's script
 * says where it stops, and jumping there loses what she gives. */
#define CS_FRAME 8                  /* s16 frame counter, after the cutscene state byte */

static int cs_plan(const u8 *s, u32 len, int cur, int *ev, int *target) {
    if (len < 8) return -1;
    int cmds = (int)rd32(s), dest = -1, stop = -1, nm = 0, misc[CSK_MAX];
    int ask_from[8], ask_to[8], nask = 0;
    if (cmds < 1 || cmds > 512) return -1;
    u32 a = 8;
    for (int c = 0; c < cmds; c++) {
        if (a + 8 > len) return -1;
        u32 t = rd32(s + a);
        if (t == 0xFFFFFFFFu) break;
        if (t == 1 || t == 2 || t == 5 || t == 6 || t == 7 || t == 8) {   /* camera: points to the 0xFF one */
            a += 12;
            for (int k = 0;; k++) {
                if (k > 1000 || a + 16 > len) return -1;
                u8 last = s[a];
                a += 16;
                if (last == 0xFF) break;
            }
            continue;
        }
        u32 cnt = rd32(s + a + 4), sz = (t == 9 || t == 0x8C || t == 0x13) ? 12 : (t == 0x2D || t == 0x3E8) ? 8 : 0x30;
        a += 8;
        if (cnt > 100 || a + cnt * sz > len) return -1;
        for (u32 k = 0; k < cnt; k++) {
            const u8 *en = s + a + k * sz;
            int ty = rd16s(en) & 0xFFFF, st = rd16s(en + 2), end = rd16s(en + 4);
            if (t == 0x3E8 && dest < 0) dest = st;
            if (t == 3 && ty == 0xC && stop < 0) stop = st;
            if (t == 3 && nm < CSK_MAX - 1) misc[nm++] = st;
            if (t == 0x13 && ty != 0xFFFF && (rd16s(en + 6) == 1 || rd16s(en + 6) == 2)) {
                if (nask == 8) return -1;
                ask_from[nask] = st; ask_to[nask++] = end;
            }
        }
        a += cnt * sz;
    }
    int to = (dest >= 0 ? dest : stop) - 1;
    if ((dest < 0 && stop < 0) || cur < 1 || cur >= to) return -1;
    for (int i = 0; i < nask; i++) if (ask_to[i] >= cur && ask_from[i] <= to) return -1;
    int n = 0;
    for (int i = 0; i < nm; i++) {                 /* the misc starts in (cur, to), in order, once each */
        if (misc[i] <= cur || misc[i] >= to) continue;
        int j = n;
        while (j > 0 && ev[j - 1] > misc[i]) { ev[j] = ev[j - 1]; j--; }
        if (j > 0 && ev[j - 1] == misc[i]) { memmove(ev + j, ev + j + 1, (size_t)(n - j) * sizeof *ev); continue; }
        ev[j] = misc[i]; n++;
    }
    ev[n++] = to + 1;
    *target = to;
    return n;
}

static void skip_cutscene(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    int press = e->csk_press;
    e->csk_press = 0;
    u8 *p = ram(n, play, v->ps_size);
    if (!p || p[v->cs_state] != 2) { e->csk_play = 0; return; }
    u32 sa = rd32(p + v->cs_state - 4);
    u8 *f = p + v->cs_state + CS_FRAME;
    if (e->csk_play) {
        if (e->csk_play != play || e->csk_script != sa) { e->csk_play = 0; return; }
        int cur = rd16s(f);
        if (cur == e->csk_wrote) return;           /* no game update since: wait for one */
        while (e->csk_i < e->csk_n && e->csk_ev[e->csk_i] - 1 <= cur) e->csk_i++;
        if (e->csk_i == e->csk_n) { e->csk_play = 0; return; }
        int to = e->csk_ev[e->csk_i++] - 1;
        f[0] = (u8)(to >> 8); f[1] = (u8)to;
        e->csk_wrote = to;
        return;
    }
    if (!press) return;
    const u8 *sv = ram(n, v->save, 0x1400);         /* a file is being played, not the title's demo */
    if (!sv || rd32(sv + 0x135C) != 0 || rd32(sv + 0x1354) > 2) return;
    if ((sa & 0xE0000000u) != 0x80000000u || (sa & 0x1FFFFFFFu) >= RDRAM_SIZE) return;
    u32 len = RDRAM_SIZE - (sa & 0x1FFFFFFFu);
    int target, cnt = cs_plan(n->rdram + (sa & 0x1FFFFFFFu), len > 0x8000 ? 0x8000 : len, rd16s(f), e->csk_ev, &target);
    if (cnt <= 0) return;
    e->csk_play = play; e->csk_script = sa; e->csk_n = cnt; e->csk_i = 0; e->csk_wrote = -0x10000;
    e->cs_skips++;
    skip_cutscene(n, e, play);                     /* the first step now */
}

/* ── run through cutscenes with Start (MM, and the ones OoT can't jump) ──
 * Majora's Mask's cutscenes are run by their actors as much as by their scripts, so jumping the
 * script loses things, and some of Ocarina of Time's are too (the ones above leaves alone, and
 * the scenes with no script, where Link is only held still). Start runs the whole cutscene instead, as fast as the host can: while
 * oot_enh_rushing() the host runs frames without pacing, sound or (mostly) drawing (n->draw_skip).
 * Nothing in the game is changed, only its pad: A is tapped while an ordinary text box is up. It
 * goes on through the areas a cutscene leads to, and ends once the game has been out of cutscenes
 * and scene changes for a few updates; on a text box that asks something (a choice, an ocarina, a
 * number: the player answers); on another press of Start; or after five minutes of game time. */
#define RUSH_MAX   (60 * 300)
#define RUSH_QUIET 18               /* frames: six updates */
#define MM_FILE    0x3CA0u          /* save: s32 file number (0xFF at the title), s32 game mode at +8 (0 playing) */

#define OOT_LINK_FLAGS 0x66Cu       /* Link's first flags word: */
#define LINK_HELD  0x20000000u      /* held still: a scene, a door, an item held up, the ocarina, talking */
#define LINK_TALKS 0x00000040u

static int oot_file(n64 *n, const oot_ver *v) {  /* a file is being played, not the title's demo; Link's alive */
    const u8 *sv = ram(n, v->save, 0x1400);
    return sv && rd32(sv + 0x135C) == 0 && rd32(sv + 0x1354) <= 2 && rd16s(sv + v->hp_cap + 2) > 0;
}

/* OoT: Link is held by something that isn't a conversation */
static int link_held(n64 *n, const oot_ver *v, const u8 *p) {
    const u8 *l = ram(n, rd32(p + v->player_head), OOT_LINK_FLAGS + 4);
    return l && (rd32(l + OOT_LINK_FLAGS) & (LINK_HELD | LINK_TALKS)) == LINK_HELD;
}

static int rush_asks(const oot_ver *v, const u8 *p) {
    int m = p[v->msg_mode];
    if (!m) return 0;
    if (v->intro_game == 1) {
        /* 1 to 6 opening and drawing, 0x34 more to come, 0x35 waiting to be closed, 0x36 closing;
         * 0x13 to 0x17 a song that's been played: the rest are the ocarina's */
        if (m > 6 && (m < 0x13 || m > 0x17) && (m < 0x34 || m > 0x36)) return 1;
        for (u32 i = 0; i < 200 && m >= 6; i++) {
            u8 t = p[v->msg_text + i];
            if (t == 0x1B || t == 0x1C) return 1;   /* two or three choices */
            if (t == 2) break;                      /* the end of the text */
            i += t == 0x07 || t == 0x11 || t == 0x12 ? 2 : t == 0x15 ? 3 :       /* codes with arguments */
                 t == 0x05 || t == 0x06 || t == 0x0C || t == 0x0E || t == 0x13 || t == 0x14 || t == 0x1E ? 1 : 0;
        }
        return 0;
    }
    /* opening and drawing (to 7), more to come, waiting to be closed, closing: the rest ask */
    if (m > 7 && (m < 0x41 || m > 0x43)) return 1;
    /* the text has a code that asks: two or three choices, a bank sum, a dog's bet, the Bombers' code and such */
    for (u32 i = 0; i < 200 && m >= 4; i++) {
        u8 t = p[v->msg_text + i];
        if (t == 0xBF) break;                       /* the end of the text */
        if (t == 0xC2 || t == 0xC3 || t == 0xCC || (t >= 0xD0 && t <= 0xD2) || t == 0xDD || t == 0xDE) return 1;
    }
    return 0;
}

static void rush_cutscene(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    int press = e->csk_press, was = e->rush;
    e->csk_press = 0;
    const u8 *p = play ? ram(n, play, v->ps_size) : NULL;
    int file, cs, held = 0;
    if (v->intro_game == 1) {
        file = oot_file(n, v) && !(p && p[v->pause_state + 1]);
        held = p && link_held(n, v, p);
        cs = p && (p[v->cs_state] || held);
    } else {
        const u8 *sv = ram(n, v->save, MM_FILE + 12);
        file = sv && rd32(sv + MM_FILE) < 0xFF && rd32(sv + MM_FILE + 8) == 0;
        cs = p && p[v->cs_state] == 2;
    }
    if (!e->rush) {
        if (!press || !file || !cs || rush_asks(v, p)) return;
        e->rush = 1; e->rush_quiet = 0;
        e->cs_skips++;
    } else {
        int busy = !p || held || p[v->cs_state] || p[v->trans_mode] || p[v->trans_trigger];
        e->rush_quiet = busy ? 0 : e->rush_quiet + 1;
        if (press || !file || e->rush_quiet > RUSH_QUIET || ++e->rush > RUSH_MAX || (p && rush_asks(v, p))) e->rush = 0;
    }
    if (!e->rush && !was) return;
    n->buttons[0] = e->rush && p && p[v->msg_mode] >= 6 && e->rush % 12 < 3 ? N64_A : 0;
    n->stick_x[0] = n->stick_y[0] = 0;
}

/* Ocarina of Time: Start jumps the cutscene if it can be jumped, and runs through it if not */
static void skip_or_rush(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    const u8 *p = play ? ram(n, play, v->ps_size) : NULL;
    if (!p || p[v->trans_trigger] == 0x14) e->cs_later = 0;       /* off to another area */
    else if (!p[v->cs_state] && !p[v->trans_mode] && !link_held(n, v, p)) e->cs_later = 1;
    if (!e->rush) {
        int press = e->csk_press, jumping = e->csk_play != 0;
        if (p && (jumping || !e->cs_later)) skip_cutscene(n, e, play);
        e->csk_press = 0;
        if (!p) e->csk_play = 0;
        if (!p || !press || jumping || e->csk_play) return;
        e->csk_press = 1;
    }
    rush_cutscene(n, e, play);
}

/* ── fast mask transformation (MM) ──
 * Putting on the Deku, Goron or Zora Mask (or taking one off) holds Link still for about ten
 * seconds: a first part where a counter in the player runs up while the game's own camera zooms
 * in, then a short part that hands control back. The first part is found by its action function
 * (an address in the Player overlay, so moved by where the overlay was loaded). Once its camera
 * has taken over, the counter is put at its last step and that camera at the start of its last
 * stage (the view from behind Link), so the game finishes both on the next updates the way it
 * would have: the mask's flash, the new form and the sound all still happen. */
static void fast_transform(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    if (!v->player_ovl) return;
    u8 *p = ram(n, play, v->ps_size), *ovl = ram(n, v->player_ovl, 0x10);
    if (!p || !ovl) return;
    u32 loaded = rd32(ovl), vram = rd32(ovl + 0xC);
    u8 *main = ram(n, rd32(p + v->cam_ptrs), 0x100);
    if (!loaded || !main) return;
    u8 *pl = ram(n, rd32(main + 0x90), v->xf_count + 1u);
    if (!pl || rd32(pl + 0x748) != v->xf_action - vram + loaded) { e->xf_done = 0; return; }
    u8 *ctr = pl + v->xf_count;
    /* once per change: after its last step the counter starts again from 0 while the same
     * function waits for the flash to end */
    if (e->xf_done || *ctr >= v->xf_end - 1) return;
    int id = rd16s(p + v->active_cam_id);
    u8 *sub = id > 0 && id < 4 ? ram(n, rd32(p + v->cam_ptrs + 4u * (u32)id), 0x160) : NULL;
    if (!sub && *ctr < 0x10) return;                 /* its camera isn't up yet */
    if (sub) {
        int stage = rd16s(sub + 0x15E);
        if (stage == 1 || stage == 2) { sub[0x15E] = 0; sub[0x15F] = 3; sub[0x26] = 0; sub[0x27] = 0x23; }
    }
    *ctr = (u8)(v->xf_end - 1);
    e->xf_done = 1;
    e->xf_skips++;
}

/* ── install ── */

/* ── full-detail Link ──
 * The draw function gets the level of detail as its fifth argument, which the caller left in its
 * outgoing argument word at sp+0x10. With the switch on, a 1 there becomes 0 before the function
 * reads it; index 0 is the full model, which every limb has. */
static int h_player_draw(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    if (!e->v[OOT_ENH_FULL_DETAIL_LINK]) return 0;
    u8 *lod = ram(n, (u32)n->cpu.gpr[29] + 0x10u, 4);
    if (lod && rd32(lod) == 1) { wr32(lod, 0); e->lod_forced++; }
    return 0;
}

unsigned oot_enh_lod_forced(const oot_enh *e) { return e ? e->lod_forced : 0; }

/* ── Majora's Mask's masks on Link (OoT) ──
 * Player's post-limb draw function (a0 = play, a1 = the limb's number) runs after each of Link's
 * 21 limbs is put in the display list, in order; limb 11 is the head and 21 the last. It was found
 * as the post-limb argument Player's draw passes to the skeleton draw (its sp+0x24 word). Each limb
 * the skeleton draws adds a matrix load and a display list call (16 bytes) to polyOpa. So when the
 * head's call starts with exactly those 16 bytes added since limb 10's call, they are the head's
 * matrix and model; in first person the head isn't drawn and nothing is. At the last limb the mask
 * goes in: the head's matrix again, for adult Link a scale-and-move to fit his larger head, and the
 * mask's display list (mm_masks.c put it in the expansion pak's RAM). Then the last limb's own
 * matrix is loaded back, so whatever is drawn after it sees what it would have.
 * polyOpa's head pointer is at gfxCtx +0x2C0 and its end at +0x2C4; the graphics context is the
 * PlayState's first word. Link's own mask (Player +0x14F) wins: with one on, nothing is added. The
 * save's age (+4) is 0 for adult. Majora's Mask has no entry: it draws its own masks. */
static const hook_at POST_LIMB[] = {
    { 0x8007B2ACu, { 0x27BDFE90u, 0xAFBF0024u, 0xAFB00020u, 0xAFA40170u } },   /* oot_gc_us */
    { 0x8007B2ACu, { 0x27BDFE90u, 0xAFBF0024u, 0xAFB00020u, 0xAFA40170u } },   /* oot_mq_gc_us */
    { 0x8007B734u, { 0x27BDFE90u, 0xAFBF0024u, 0xAFB00020u, 0xAFA40170u } },   /* oot_n64_10 */
    { 0, { 0 } },                                                             /* mm_us */
};
_Static_assert(sizeof POST_LIMB / sizeof *POST_LIMB == sizeof VERSIONS / sizeof *VERSIONS, "one entry a build");
#define LIMB_HEAD 11
#define LIMB_LAST 21
#define OOT_PLAYER_MASK 0x14F

/* the N64's fixed-point matrix (s15.16, integer halves then fractions): scale s, moved by t */
static void mtx_scale_move(u8 *m, float s, float tx, float ty, float tz) {
    float f[16] = { s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, tx, ty, tz, 1 };
    for (int i = 0; i < 16; i++) {
        s32 v = (s32)lrintf(f[i] * 65536.0f);
        wr16(m + 2 * i, (int)((u32)v >> 16));
        wr16(m + 32 + 2 * i, (int)((u32)v & 0xFFFFu));
    }
}

static const hook_at *post_limb_of(const oot_ver *v);

static int h_post_limb(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    int mask = e->v[OOT_ENH_MM_MASK];
    if (!mask || mask > MM_MASK_COUNT || !e->masks.dl[mask - 1]) return 0;
    u32 play = (u32)n->cpu.gpr[4], limb = (u32)n->cpu.gpr[5];
    const u8 *ps = ram(n, play, 4);
    u8 *gfx = ps ? ram(n, rd32(ps), 0x2C8) : NULL;
    if (!gfx) return 0;
    u32 p = rd32(gfx + 0x2C0), d = rd32(gfx + 0x2C4);
    if (limb == 1) e->ml_mtx = 0;
    if (limb == LIMB_HEAD) {
        e->ml_mtx = 0;
        const u8 *c = ram(n, p - 16, 16);
        if (c && p == e->ml_lastp + 16 && c[0] == 0xDA && c[8] == 0xDE) { e->ml_w0 = rd32(c); e->ml_mtx = rd32(c + 4); }
    }
    e->ml_lastp = p;
    if (limb != LIMB_LAST || !e->ml_mtx) return 0;
    u32 hw0 = e->ml_w0, hmtx = e->ml_mtx;
    e->ml_mtx = 0;
    const u8 *pl = ram(n, rd32(ps + e->ver->player_head), OOT_PLAYER_MASK + 1);
    const u8 *sv = ram(n, e->ver->save, 8);
    if (!pl || !sv || pl[OOT_PLAYER_MASK]) return 0;
    int adult = rd32(sv + 4) == 0;
    const u8 *last = ram(n, p - 16, 16);
    int restore = last && last[0] == 0xDA && last[8] == 0xDE;
    u32 need = 16 + (adult ? 8 : 0) + (restore ? 8 : 0);
    u8 *out = ram(n, p, need);
    if (!out || p + need > d || !mm_masks_place(n, &e->masks)) return 0;
    u32 lw0 = restore ? rd32(last) : 0, lmtx = restore ? rd32(last + 4) : 0;
    wr32(out, hw0); wr32(out + 4, hmtx); out += 8;
    if (adult) {
        /* measured on the ten masks with a front: they sit as on child Link */
        mtx_scale_move(n->rdram + e->masks.scale_mtx, 1.12f, 150.0f, -200.0f, 0.0f);
        wr32(out, 0xDA380001u); wr32(out + 4, 0x80000000u | e->masks.scale_mtx); out += 8;  /* multiply */
    }
    wr32(out, 0xDE000000u); wr32(out + 4, e->masks.dl[mask - 1]); out += 8;
    if (restore) { wr32(out, lw0); wr32(out + 4, lmtx); }
    wr32(gfx + 0x2C0, p + need);
    e->mask_draws++;
    return 0;
}

/* ── Link's size ──
 * The actor's scale (x, y, z floats at +0x50 in OoT; +0x58 in MM, where the fields from there on
 * sit 8 later, as actor_shift says) is set when Link is made (and, in Majora's Mask, when
 * he changes form) and kept after. The game's own value is remembered and the setting's multiple
 * of it written; a scale other than the one last written is the game's again. Set back to 100,
 * the game's own is put back. */
static int mm_mask(const oot_enh *e);
static void link_size(n64 *n, oot_enh *e, u32 play) {
    const u8 *ps = ram(n, play, e->ver->player_head + 4u);
    u32 link = ps ? rd32(ps + e->ver->player_head) : 0;
    u32 sc = 0x50u + e->ver->actor_shift;
    u8 *a = link ? ram(n, link, sc + 12u) : NULL;
    if (!a) return;
    int pct = e->v[OOT_ENH_LINK_SIZE];
    if (mm_mask(e) == MM_GIANT) pct = pct * 2 > 300 ? 300 : pct * 2;   /* the Giant's Mask */
    float cur[3];
    for (int i = 0; i < 3; i++) cur[i] = rdf(a + sc + 4 * i);
    int fresh = link != e->sz_actor;
    for (int i = 0; i < 3 && !fresh; i++) fresh = cur[i] != e->sz_wrote[i];
    if (fresh) {
        if (pct == 100) { e->sz_actor = 0; return; }
        for (int i = 0; i < 3; i++) {
            if (!(cur[i] > 0.0f && cur[i] < 1.0f)) return;   /* not a scale Link has */
            e->sz_base[i] = cur[i];
        }
        e->sz_actor = link;
    }
    for (int i = 0; i < 3; i++) {
        e->sz_wrote[i] = pct == 100 ? e->sz_base[i] : e->sz_base[i] * (float)pct / 100.0f;
        wrf(a + sc + 4 * i, e->sz_wrote[i]);
    }
    if (pct == 100) e->sz_actor = 0;
}

/* ── what Majora's Mask's masks do in Ocarina of Time ──
 * Three of them do what they do there.
 * Bunny Hood: Link runs half again as fast. The run's top speed is the game's register
 * R_RUN_SPEED_LIMIT (REG(45), 550 = 5.5 units an update for child Link in a field; gGameInfo is a
 * pointer, its registers s16 from +0x14; the game sets it by the situation, 600 on the title).
 * Raised alone it gives little: the speed the stick asks for tops out lower. So while the stick is
 * pushed well over and Link runs near his top speed, his speed (Player +0x828) is set to the
 * raised top once an update, and the game moves him at that. The game's value is remembered and
 * put back when the mask comes off or Link is held (a scene, a door, the pause menu); a value the
 * game writes after ours is its again.
 * Blast Mask: B makes an explosion at Link's face, as in Majora's Mask (it hurts him there too).
 * Actor_Spawn makes a bomb (actor 0x10, EnBom) there from the camera hook, by the same call as the
 * equipment swap; back from it, the bomb's fuse is cut short so it goes off at once. B is the
 * mask's while it is on and Link is free, then waits a while before it works again.
 * Giant's Mask: Link at twice the size the size setting gives, up to its 300% (link_size).
 * Majora's Mask has no entry: the setting is for Ocarina of Time. */

static int mm_mask(const oot_enh *e) {
    return e->ver && MASK_AT[e->ver - VERSIONS].spawn.addr ? e->v[OOT_ENH_MM_MASK] : 0;
}

static u8 *run_limit(n64 *n, const oot_ver *v) {
    u32 gi = MASK_AT[v - VERSIONS].game_info;
    const u8 *gp = gi ? ram(n, gi, 4) : NULL;
    return gp ? ram(n, rd32(gp) + REG_RUN_LIMIT, 2) : NULL;
}

/* once an update, from the main camera's hook */
static void mask_powers(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    int mask = mm_mask(e);
    if (e->blast_cool) e->blast_cool--;
    e->blast_ok = 0;
    if (!mask && !e->bn_reg) return;
    const u8 *p = play ? ram(n, play, v->ps_size) : NULL;
    u8 *pl = p ? ram(n, rd32(p + v->player_head), OOT_LINK_SPEED + 4) : NULL;
    int free = pl && rd16s(pl) == 0 && pl[2] == 2 && !pl[OOT_PLAYER_MASK] && oot_file(n, v) &&
               !p[v->cs_state] && !p[v->msg_mode] && !p[v->pause_state] && !p[v->pause_state + 1] &&
               !p[v->trans_mode] && !p[v->trans_trigger] && !link_held(n, v, p);
    u8 *reg = run_limit(n, v);
    int bunny = mask == MM_BUNNY && free;
    if (reg) {
        int cur = rd16s(reg);
        if (bunny && cur != (int)e->bn_reg && cur >= 300 && cur <= 1000) {   /* the game's own */
            e->bn_base = (u32)cur; e->bn_reg = (u32)(cur * 3 / 2);
            wr16(reg, (int)e->bn_reg);
        } else if (!bunny && e->bn_reg) {
            if (cur == (int)e->bn_reg) wr16(reg, (int)e->bn_base);
            e->bn_reg = 0;
        }
    }
    if (bunny && reg && e->bn_reg && rd16s(reg) == (int)e->bn_reg) {
        int sx = n->stick_x[0], sy = n->stick_y[0];
        float top = (float)e->bn_reg / 100.0f, sp = rdf(pl + OOT_LINK_SPEED);
        if (sx * sx + sy * sy >= BUNNY_STICK * BUNNY_STICK && sp > top * 0.6f && sp < top) {
            wrf(pl + OOT_LINK_SPEED, top);
            e->bn_boosts++;
        }
    }
    e->blast_ok = mask == MM_BLAST && free;
}

static int blast_start(n64 *n, oot_enh *e, u32 play) {
    e->blast_req = 0;
    const oot_ver *v = e->ver;
    const hook_at *sp_at = &MASK_AT[v - VERSIONS].spawn;
    if (!e->blast_ok || e->blast_cool || !sp_at->addr || !play) return 0;
    const u8 *fn = ram(n, sp_at->addr, 16);
    if (!fn) return 0;
    for (u32 i = 0; i < 4; i++) if (rd32(fn + 4 * i) != sp_at->expect[i]) return 0;
    const u8 *p = ram(n, play, v->ps_size);
    u32 link = p ? rd32(p + v->player_head) : 0;
    const u8 *pl = link ? ram(n, link, 0x44) : NULL;
    if (!pl) return 0;
    float yaw = (float)rd16s(pl + 0x32) * (3.14159265f / 32768.0f);   /* world.rot.y */
    float x = rdf(pl + 0x38) + sinf(yaw) * 12.0f, y = rdf(pl + 0x3C), z = rdf(pl + 0x40) + cosf(yaw) * 12.0f;
    u32 sp = (u32)n->cpu.gpr[29] - BLAST_FRAME;
    u8 *st = (sp & 7) ? NULL : ram(n, sp, BLAST_FRAME);
    if (!st) return 0;
    memset(st, 0, BLAST_FRAME);
    wrf(st + 0x10, y); wrf(st + 0x14, z);
    wr32(st + 0x1C, (u32)(s32)rd16s(pl + 0x32));                       /* rotations, then params 0 */
    wr32(st + BLAST_ARGS, BLAST_MARK);
    wr32(st + BLAST_ARGS + 4, (u32)n->cpu.gpr[31]);
    for (int r = 0; r < 4; r++) wr32(st + BLAST_ARGS + 8 + 4 * (u32)r, (u32)n->cpu.gpr[4 + r]);
    u32 xb; memcpy(&xb, &x, 4);
    n->cpu.gpr[29] = (u64)(s64)(s32)sp;
    n->cpu.gpr[4] = (u64)(s64)(s32)(play + 0x1C24u);                   /* the actor context */
    n->cpu.gpr[5] = (u64)(s64)(s32)play;
    n->cpu.gpr[6] = EN_BOM;
    n->cpu.gpr[7] = (u64)(s64)(s32)xb;
    n->cpu.gpr[31] = (u64)(s64)(s32)v->camera_update.addr;
    n->cpu.pc = (u64)(s64)(s32)sp_at->addr;
    e->blast_cool = BLAST_COOL;
    return 1;
}

static void blast_back(n64 *n, oot_enh *e, u32 bomb) {
    u8 *b = bomb ? ram(n, bomb, BOMB_FUSE + 2) : NULL;
    if (!b || rd16s(b) != EN_BOM) return;
    if (BOMB_FUSE) wr16(b + BOMB_FUSE, 1);
    e->blast_bomb = bomb;
    e->blasts++;
}

/* ── far actors ──
 * The culling check takes the actor's position as the camera sees it (x, y, z at +0xE4, w at
 * +0xF0) and the actor's own limits: forward (+0xF4), radius (+0xF8) and downward (+0xFC). It
 * answers 1 when all of these hold, with 1/w as the scale (1 when w < 1):
 *   -radius < z < forward + radius,  (|x| - radius) / w < 1,  -1 < (y + downward) / w,
 *   (y - radius) / w < 1
 * With the switch on, the hook makes the same test without the forward limit. An actor that only
 * passes that way gets a 1, so the pass draws it, and is noted; when the pass's loop is done, its
 * in-view flag (0x40) and its drawn byte (+0x115) are put back to what the game's answer gave
 * (0), before anything else reads them. So the update rules, targeting and the rest see the game
 * as it was.
 * A draw can change more than the picture: some take random numbers, and some write into their
 * own actor (an actor's focus point, at +0x38, is often set while it is drawn). So before a far
 * actor's draw the random generator's state and the whole actor are copied, and both are put
 * back at the next culling check or the end of the loop. Between a draw and that point the pass
 * only projects the next actor's position and plays its sound, and neither touches the generator
 * or the actor drawn before. The actor's size comes from its init info (instance size at +0xC),
 * which its overlay entry (actor +0x138) points to: in the overlay's own addresses (vram at +8)
 * when the overlay is loaded (at +0x10), else directly.
 * Actors flagged 0x20 are drawn whatever the answer (Link is one), so they are left alone; ones
 * flagged 0x80 (seen only through the Lens of Truth) are drawn later from a list of their own,
 * so they are never let through either.
 * Majora's Mask (read from its own draw pass, at 0x800BA42C): the same pass and the same flags,
 * with the fields from the projected position on 8 bytes later (oot_ver.actor_shift) and a check
 * that differs in two ways. The side and height limits are not divided by w: x, y and the downward
 * limit are compared with w itself (1 when w < 1). And unless the field of view (play +0xD0) is
 * 60 degrees, the radius and the downward limit are first scaled by it: side radius
 * radius * (play +0x187F0) * 0.76980036, and with t = (play +0x187F4) * 0.57735026, height radius
 * radius * t and downward limit downward * t. Actors flagged 0x200000 are drawn whatever the
 * answer too. There the hook only steps in when the forward limit is the one check that fails; in
 * every other case the game's own check runs and gives its own answer. */
#define ACTOR_FLAGS 0x004u
#define ACTOR_IN_VIEW 0x40u
#define ACTOR_DRAWN 0x115u
#define ACTOR_LENS 0x80u
#define ACTOR_ALWAYS_DRAWN 0x20u
#define MM_ACTOR_ALWAYS_DRAWN 0x200000u

#define ACTOR_OVERLAY 0x138u

static void far_put_back(n64 *n, oot_enh *e) {
    if (!e->rng_held) return;
    e->rng_held = 0;
    u8 *s = ram(n, e->ver->rng_seed, 4), *f = ram(n, e->ver->rng_float, 4);
    u8 *a = ram(n, e->snap_at, e->snap_len);
    if (s) wr32(s, e->rng[0]);
    if (f) wr32(f, e->rng[1]);
    if (a) memcpy(a, e->snap, e->snap_len);
}

/* the actor's instance size, or 0 if it can't be read */
static u32 actor_size(n64 *n, const u8 *a, unsigned sh) {
    const u8 *ov = ram(n, rd32(a + ACTOR_OVERLAY + sh), 0x18);
    if (!ov) return 0;
    u32 init = rd32(ov + 0x14), vram = rd32(ov + 8), loaded = rd32(ov + 0x10);
    if (loaded) init = init - vram + loaded;
    const u8 *in = ram(n, init, 0x10);
    return in ? rd32(in + 0xC) : 0;
}

/* MM: 1 when the forward limit is the only one of the culling check's tests the actor fails */
static int mm_only_too_far(n64 *n, u32 play, const u8 *a) {
    float x = rdf(a + 0xEC), y = rdf(a + 0xF0), z = rdf(a + 0xF4), w = rdf(a + 0xF8);
    float fwd = rdf(a + 0xFC), r = rdf(a + 0x100), down = rdf(a + 0x104);
    if (!(-r < z) || z < fwd + r) return 0;
    const u8 *p = ram(n, play, 0x187F8);
    if (!p) return 0;
    float lim = w < 1.0f ? 1.0f : w, xr = r, yr = r, d = down;
    if (rdf(p + 0xD0) != 60.0f) {
        float t = rdf(p + 0x187F4) * 0.57735026f;
        xr = (r * rdf(p + 0x187F0)) * 0.76980036f;
        yr = r * t; d = t * down;
    }
    return fabsf(x) - xr < lim && -lim < y + d && y - yr < lim;
}

static int h_actor_cull(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    /* actors call the check too, for their own parts, some while being drawn: only the draw
     * pass's own call counts */
    if ((u32)n->cpu.gpr[31] != e->ver->cull_from) return 0;
    far_put_back(n, e);
    if (!e->v[OOT_ENH_FAR_ACTORS]) return 0;
    unsigned sh = e->ver->actor_shift;
    u32 actor = (u32)n->cpu.gpr[5];
    const u8 *a = ram(n, actor, 0x120);
    if (!a) return 0;
    int seen, far;
    if (sh) {                                   /* MM: else the game's own check answers */
        if (!mm_only_too_far(n, (u32)n->cpu.gpr[4], a)) return 0;
        seen = 0; far = 1;
    } else {
        float x = rdf(a + 0xE4), y = rdf(a + 0xE8), z = rdf(a + 0xEC), w = rdf(a + 0xF0);
        float fwd = rdf(a + 0xF4), r = rdf(a + 0xF8), down = rdf(a + 0xFC);
        float iw = w < 1.0f ? 1.0f : 1.0f / w;
        seen = -r < z && (fabsf(x) - r) * iw < 1.0f && -1.0f < (y + down) * iw && (y - r) * iw < 1.0f;
        far = seen && !(z < fwd + r);
    }
    if (far) {
        const u8 *s = ram(n, e->ver->rng_seed, 4), *f = ram(n, e->ver->rng_float, 4);
        u32 size = actor_size(n, a, sh);
        const u8 *whole = size >= 0x140 && size <= FAR_SNAP ? ram(n, actor, size) : NULL;
        u32 keep_out = ACTOR_LENS | ACTOR_ALWAYS_DRAWN | (sh ? MM_ACTOR_ALWAYS_DRAWN : 0);
        if (e->far_n >= FAR_MAX || !s || (e->ver->rng_float && !f) || !whole || (rd32(a + ACTOR_FLAGS) & keep_out)) {
            if (sh) return 0;                   /* the game's answer */
            seen = 0;
        } else {
            e->far[e->far_n++] = actor; e->far_drawn++;
            e->rng[0] = rd32(s); e->rng[1] = f ? rd32(f) : 0;
            e->snap_at = actor; e->snap_len = size; memcpy(e->snap, whole, size);
            e->rng_held = 1;
            seen = 1;
        }
    }
    n->cpu.gpr[2] = (u64)seen;
    rec_return(n);
    return 1;
}

static int h_cull_done(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    far_put_back(n, e);
    for (unsigned i = 0; i < e->far_n; i++) {
        u8 *a = ram(n, e->far[i], 0x140);
        if (!a) continue;
        wr32(a + ACTOR_FLAGS, rd32(a + ACTOR_FLAGS) & ~ACTOR_IN_VIEW);
        a[ACTOR_DRAWN + e->ver->actor_shift] = 0;
    }
    e->far_n = 0;
    return 0;
}

unsigned oot_enh_far_drawn(const oot_enh *e) { return e ? e->far_drawn : 0; }

/* ── fast block push ──
 * A push block (actor 0x00FF) moves 20 units a push. Its push update raises its speed by 0.5 up
 * to 2.0, steps the distance moved toward 20 by that speed through the shared step function,
 * and puts the block at its start plus that distance. When the distance gets to 20 it rests 10
 * updates (an s16 countdown at +0x15A), in which Link can't push it, then waits for the next
 * push; each push update ends with the scraping sound. Pulling runs the same update. With the
 * switch on, the step is multiplied (the speed the block keeps is the game's), and the rest set
 * at the end of a push is cut. Both calls are told apart from every other caller by the words
 * around their return address and the actor's id.
 *
 * Majora's Mask's push blocks step the same way through the shared function, with the actor in
 * s0: 0x7A (Snowhead Temple's, the one like Ocarina's: 60 units a push at 2.0, resting 10 updates
 * at +0x162; Goron Link pushes it) and 0x102 (Woodfall Temple's and Sakon's Hideout's: 60 units a
 * push, which starts after Link has leaned on it a while). Its others are left alone. */
#define PUSH_ACTOR 0x00FFu
#define PUSH_SPEEDUP 3.0f
#define PUSH_REST 2
static int push_block(n64 *n, u32 actor) {
    const u8 *a = ram(n, actor, 0x170);
    return a && (rd32(a) >> 16) == PUSH_ACTOR;
}
/* Whether a step toward a target is one of Majora's Mask's blocks moving: the block in s0, the
 * float being stepped (in the block, its distance or its place along x or z), and the call's
 * delay slot */
static int mm_push(n64 *n, u32 s0, u32 what, u32 slot) {
    const u8 *a = ram(n, s0, 0x268);
    if (!a || (s0 & 3)) return 0;
    switch (rd32(a) >> 16) {
    case 0x07A: return what == s0 + 0x170u && slot == 0x8E06016Cu;   /* lw a2,0x16C(s0) */
    case 0x102: return (what == s0 + 0x24u || what == s0 + 0x2Cu) && slot == 0x8E050168u;   /* lw a1,0x168(s0) */
    }
    return 0;
}
static int h_step_to(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    if (!e->v[OOT_ENH_FAST_PUSH]) return 0;
    u32 ra = (u32)n->cpu.gpr[31];
    const u8 *at = ram(n, ra - 12, 20);
    if (!at) return 0;
    if (e->ver->intro_game == 2) {
        if (!mm_push(n, (u32)n->cpu.gpr[16], (u32)n->cpu.gpr[4], rd32(at + 8))) return 0;
    }
    /* lw a2,0x164(s0); jal; (delay); mtc1 zero,f12; lwc1 f10,0x16C(s0) */
    else if (rd32(at) != 0x8E060164u || rd32(at + 12) != 0x44806000u || rd32(at + 16) != 0xC60A016Cu ||
             !push_block(n, (u32)n->cpu.gpr[4] - 0x168u))
        return 0;
    u32 bits = (u32)n->cpu.gpr[6];
    float step;
    memcpy(&step, &bits, 4);
    if (!(step > 0.0f && step <= 2.5f)) return 0;
    step *= PUSH_SPEEDUP;
    memcpy(&bits, &step, 4);
    n->cpu.gpr[6] = (u64)(s64)(s32)bits;
    e->push_steps++;
    return 0;
}
static int h_actor_sfx(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    if (!e->v[OOT_ENH_FAST_PUSH] || ((u32)n->cpu.gpr[5] & 0xFFFFu) != 0x200Au) return 0;
    u32 ra = (u32)n->cpu.gpr[31];
    const u8 *at = ram(n, ra - 4, 8);
    /* addiu a1,zero,0x200A (the delay slot); lw ra,0x1C(sp) (0x24 in Majora's Mask) */
    u32 actor = (u32)n->cpu.gpr[4];
    int mm = e->ver->intro_game == 2;
    if (!at || rd32(at) != 0x2405200Au || rd32(at + 4) != (mm ? 0x8FBF0024u : 0x8FBF001Cu)) return 0;
    const u8 *a = ram(n, actor, 0x170);
    if (!a || (rd32(a) >> 16) != (mm ? 0x07Au : PUSH_ACTOR)) return 0;
    u8 *rest = ram(n, actor + (mm ? 0x162u : 0x15Au), 2);
    if (rest[0] == 0 && rest[1] == 10) rest[1] = PUSH_REST;
    return 0;
}
unsigned oot_enh_push_steps(const oot_enh *e) { return e ? e->push_steps : 0; }

/* ── music and effects volume ──
 * Each sequence player's channels take its volume at +0x30, which the game sets to fade * scale
 * whenever it sets the player's bit 0x04, just before the loop that updates the 16 channels.
 * Two hooks: one on that multiply (it runs only with 0x04 set) puts the scaled volume there
 * instead; one on the loop head, for the first channel, catches a volume that isn't the wanted
 * one (the setting changed, or a state was loaded) and sets 0x04 so every channel takes it in on
 * this pass. The game clears 0x04 after the loop. The setting is a percent, squared, so the
 * slider's middle sounds about half as loud. At 100% nothing is touched once the game's own
 * volumes are back. */
#define SEQ_VOL_MUL { 0xC64A001Cu, 0xC650002Cu, 0x46105482u, 0xE6520030u }
static const u32 seq_mul_words[4] = SEQ_VOL_MUL;

static int seq_pct(const oot_enh *e, int idx) {
    return e->v[idx == 2 || idx == 4 ? OOT_ENH_SFX_VOL : OOT_ENH_MUSIC_VOL];
}
static float seq_want(const u8 *p, int pct) {
    float v = rdf(p + 0x1C) * rdf(p + 0x2C);
    if (pct < 100) v *= (float)(pct * pct) / 10000.0f;
    return v;
}
static void set_fpr(n64 *n, int f, float x) {   /* an even register: its low word in either mode */
    u32 b; memcpy(&b, &x, 4);
    n->cpu.fpr[f] = (n->cpu.fpr[f] & ~0xFFFFFFFFull) | b;
}
/* on the multiply: a0..a3 aren't used, s2 is the player */
static int h_seq_mul(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    u8 *p = ram(n, (u32)n->cpu.gpr[18], 0x38);
    if (!p) return 0;
    int idx = (s8)p[7];
    if (idx < 0 || idx > 7) return 0;
    int pct = seq_pct(e, idx);
    if (pct >= 100) { e->vol_left &= (u8)~(1u << idx); return 0; }   /* the game's own, to every channel */
    float want = seq_want(p, pct);
    set_fpr(n, 10, rdf(p + 0x1C)); set_fpr(n, 16, rdf(p + 0x2C)); set_fpr(n, 18, want);
    wrf(p + 0x30, want);
    e->vol_left |= (u8)(1u << idx);
    e->vol_writes++;
    u32 head = (u32)n->cpu.pc + 16u;
    n->cpu.pc = (u64)(s64)(s32)head; n->cpu.next_pc = n->cpu.pc + 4;
    return 1;
}
/* on the loop head: s0 counts 0..0x3C, s1 = s2 + s0 */
static int h_seq_vol(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    if ((u32)n->cpu.gpr[16] != 0 || (u32)n->cpu.gpr[17] != (u32)n->cpu.gpr[18]) return 0;
    u8 *p = ram(n, (u32)n->cpu.gpr[18], 0x38);
    if (!p) return 0;
    int idx = (s8)p[7];
    if (idx < 0 || idx > 7) return 0;
    e->vol_seen[idx] = (u32)n->cpu.gpr[18];
    int pct = seq_pct(e, idx);
    if (pct >= 100 && !(e->vol_left & (1u << idx))) return 0;
    float want = seq_want(p, pct);
    if (rdf(p + 0x30) != want) {
        wrf(p + 0x30, want);
        p[0] |= 0x04;
        e->vol_writes++;
    }
    if (pct >= 100) e->vol_left &= (u8)~(1u << idx);
    else e->vol_left |= (u8)(1u << idx);
    return 0;
}
u32 oot_enh_seq_player(const oot_enh *e, int idx) { return e && idx >= 0 && idx < 8 ? e->vol_seen[idx] : 0; }
unsigned oot_enh_vol_writes(const oot_enh *e) { return e ? e->vol_writes : 0; }

static int h_owl_wipe(n64 *n, void *ctx);
static const hook_at *post_limb_of(const oot_ver *v) { return &POST_LIMB[v - VERSIONS]; }

static int install(n64 *n, oot_enh *e) {
    if (e->installed) return 1;
    const oot_ver *v = version_of(n);
    if (!v) return 0;
    /* lui a0 / addiu a0 of gSaveContext, then the healthCapacity load and compare */
    u32 critical[4] = { 0x3C040000u | ((v->save + 0x8000u) >> 16), 0x24840000u | (v->save & 0xFFFFu),
                        0x84820000u | v->hp_cap, 0x28410051u };
    /* the names outlive this call (the hook keeps the pointer); one set per build */
    static char names[sizeof VERSIONS / sizeof *VERSIONS][16][48];
    char (*nm)[48] = names[v - VERSIONS];
    static const char *const fn[16] = { "Camera_Update", "Quake_Update", "Health_IsCritical",
                                       "Camera_follow1", "Camera_follow2", "Camera_follow3",
                                       "sound_effect", "navi_call", "give_item", "player_draw",
                                       "actor_cull", "actor_draw_done", "step_to", "actor_sfx",
                                       "seq_volume_mul", "seq_volume" };
    for (int i = 0; i < 16; i++) snprintf(nm[i], sizeof nm[i], "%s_%s", v->name, fn[i]);
    int bad = 0;
    bad |= rec_hook_add(n, v->camera_update.addr, v->camera_update.expect, 4, h_camera_update, e, nm[0]);
    bad |= rec_hook_add(n, v->quake_update.addr, v->quake_update.expect, 4, h_quake_update, e, nm[1]);
    bad |= rec_hook_add(n, v->health_critical, critical, 4, h_health_critical, e, nm[2]);
    for (int i = 0; i < 3; i++)
        if (v->follow[i].addr)
            bad |= rec_hook_add(n, v->follow[i].addr, v->follow[i].expect, 4, h_normal, e, nm[3 + i]);
    bad |= rec_hook_add(n, v->sfx_play.addr, v->sfx_play.expect, 4, h_sfx, e, nm[6]);
    bad |= rec_hook_add(n, v->navi_call.addr, v->navi_call.expect, 4, h_navi_call, e, nm[7]);
    bad |= rec_hook_add_ovl(n, v->give_item.addr, v->give_item.expect, 4, h_give_item, e, nm[8]);
    if (v->player_draw.addr)
        bad |= rec_hook_add(n, v->player_draw.addr, v->player_draw.expect, 4, h_player_draw, e, nm[9]);
    if (v->actor_cull.addr) {
        bad |= rec_hook_add(n, v->actor_cull.addr, v->actor_cull.expect, 4, h_actor_cull, e, nm[10]);
        bad |= rec_hook_add(n, v->cull_done.addr, v->cull_done.expect, 4, h_cull_done, e, nm[11]);
    }
    if (v->step_to.addr) {
        bad |= rec_hook_add(n, v->step_to.addr, v->step_to.expect, 4, h_step_to, e, nm[12]);
        bad |= rec_hook_add(n, v->actor_sfx.addr, v->actor_sfx.expect, 4, h_actor_sfx, e, nm[13]);
    }
    if (v->seq_vol.addr) {
        bad |= rec_hook_add(n, v->seq_vol.addr - 16u, seq_mul_words, 4, h_seq_mul, e, nm[14]);
        bad |= rec_hook_add(n, v->seq_vol.addr, v->seq_vol.expect, 4, h_seq_vol, e, nm[15]);
    }
    if (v->intro_game == 2) {
        static const u32 wipe[4] = { 0x27BDFFD0u, 0xAFB00018u, 0x3C10801Fu, 0x2610F670u };
        bad |= rec_hook_add(n, 0x80147314u, wipe, 4, h_owl_wipe, e, "mm_owl_wipe");
    }
    const hook_at *pl = post_limb_of(v);
    if (pl->addr) {
        static char pl_names[sizeof VERSIONS / sizeof *VERSIONS][48];
        snprintf(pl_names[v - VERSIONS], sizeof pl_names[0], "%s_player_post_limb", v->name);
        bad |= rec_hook_add(n, pl->addr, pl->expect, 4, h_post_limb, e, pl_names[v - VERSIONS]);
    }
    if (bad) return 0;
    e->ver = v;
    e->own_dpad = own_dpad(n);
    e->installed = 1;
    n->rec.hooks_on = 1;
    return 1;
}

/* ── skip the intro ──
 * The Nintendo logo hands over to the title setup through entry 4 of the game-state table. With
 * the switch on, entry 4 holds a copy of entry 5, so the game goes from the logo straight to the
 * file select (and so does anything else that would show the title). With it off, entry 4 gets its
 * own words back. The table is only touched while neither entry's overlay is loaded and entry 4
 * holds exactly one of the two known contents, so an unknown build or a half-loaded game is left
 * alone. This needs no hook. */
static int entry_is(const u8 *ent, const u32 w[11]) {
    for (int i = 0; i < 11; i++)
        if (rd32(ent + 4 + 4 * i) != w[i]) return 0;
    return 1;
}

static void skip_intro(n64 *n, const oot_ver *v, int on) {
    u8 *t = ram(n, v->states + 4 * 0x30, 2 * 0x30);
    if (!t) return;
    u8 *e4 = t, *e5 = t + 0x30;
    if (rd32(e4) || rd32(e5) || !entry_is(e5, v->file_select)) return;
    const u32 *from = on ? v->opening : v->file_select, *to = on ? v->file_select : v->opening;
    if (!entry_is(e4, from)) return;
    for (int i = 0; i < 11; i++) wr32(e4 + 4 + 4 * i, to[i]);
}

/* Remember save location. Loading a file, the file select copies the save from SRAM and then
 * replaces the entrance with Link's house (0x00BB, child) or the Temple of Time (0x05F4, adult)
 * unless the saved scene is a dungeon or a boss room. Play starts from that entrance a few frames
 * later. While the file select runs, an entrance just set to one of those two is put back to the
 * one in SRAM, when: exactly one of the three files in SRAM has a good checksum and the same
 * name, deaths, age and saved scene as the save in RAM; its entrance leads to its saved scene;
 * and that scene is neither one the game handles itself (0x00-0x1A, dungeons, boss rooms and
 * Ganon's castle) nor a grotto (0x3E) nor 0x4F. */
#define SAVE_SLOT(i) (0x20u + (i) * 0x1450u)
/* the file select is running: a loaded entry has its init and destroy relocated, so the ROM
 * range tells it */
static int file_select_up(n64 *n, const oot_ver *v) {
    const u8 *t = ram(n, v->states + 4 * 0x30, 2 * 0x30);
    int fs = 0;
    for (int k = 0; t && k < 2; k++)
        fs |= rd32(t + 0x30 * k) && rd32(t + 0x30 * k + 4) == v->file_select[0] && rd32(t + 0x30 * k + 8) == v->file_select[1];
    return fs;
}
#define SAVE_SUM_LEN 0x1352u
static void remember_save(n64 *n, const oot_ver *v) {
    if (!v->entr_table) return;
    u8 *sv = ram(n, v->save, 0x70);
    if (!sv) return;
    u32 ent = rd32(sv);
    if (!file_select_up(n, v) || (ent != 0x00BB && ent != 0x05F4)) return;
    u32 found = 0; int matches = 0;
    for (u32 i = 0; i < 3; i++) {
        const u8 *s = n->sram + SAVE_SLOT(i);
        u32 sum = 0;
        for (u32 k = 0; k < SAVE_SUM_LEN; k += 2) sum += (u32)s[k] << 8 | s[k + 1];
        if ((sum & 0xFFFF) != ((u32)s[SAVE_SUM_LEN] << 8 | s[SAVE_SUM_LEN + 1])) continue;
        if (memcmp(s + 4, sv + 4, 4) || memcmp(s + 0x1C, sv + 0x1C, 0x12) || memcmp(s + 0x66, sv + 0x66, 2)) continue;
        u32 se = rd32(s);
        if (matches && se != found) return;    /* two files alike that disagree: leave it */
        found = se; matches++;
    }
    if (!matches || found == ent || found >= 0x614) return;
    u32 scene = (u32)sv[0x66] << 8 | sv[0x67];
    const u8 *et = ram(n, v->entr_table + found * 4, 4);
    if (!et || et[0] != scene || scene <= 0x1A || scene == 0x3E || scene == 0x4F) return;
    wr32(sv, found);
}

/* Autosave (OoT). Once per area, a short time after Link comes into it and when the pause menu
 * could save (play, no cutscene, text, pause or transition, alive, B a sword or nothing so no
 * minigame), the file is written as the pause menu's save does it: the save in RAM with the
 * saved scene set to this one and the area's live chest, switch, clear and collectible flags put
 * into its scene flags, a new checksum, into the file's slot and its backup. The save in RAM is
 * left alone. Not in the area a file loads into or the title's, after a loaded state or turning
 * the switch on; not when the slot holds another file. */
#define SAVE_LEN 0x1354u
static int b_is_sword(u8 b) { return b == 0xFF || (b >= 0x3B && b <= 0x3D) || b == 0x55; }
static void autosave(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    const u8 *p = ram(n, play, v->ps_size);
    const u8 *sv = ram(n, v->save, 0x1360);
    if (!p || !sv || !v->scene_num) return;
    u32 frames = rd32(p + 0x9C), file = rd32(sv + 0x1354);
    int in_play = rd32(sv + 0x135C) == 0 && file < 3;
    if (play != e->as_play || frames < e->as_frames) {     /* a new area */
        e->as_done = e->as_skip || !e->as_was_play;
        e->as_play = play; e->as_skip = 0;
    }
    if (e->as_skip) { e->as_done = 1; e->as_skip = 0; }
    e->as_frames = frames; e->as_was_play = in_play;
    if (e->as_done || frames < 10 || !in_play) return;
    if (rd32(sv + 8) >= 0xFFF0 || rd16s(sv + v->hp_cap + 2) <= 0 || !b_is_sword(sv[0x68])) return;
    if (p[v->cs_state] || p[v->msg_mode] || p[v->pause_state] || p[v->pause_state + 1]) return;
    if (p[v->trans_mode] || p[v->trans_trigger]) return;
    e->as_done = 1;
    u32 scene = (u32)p[v->scene_num] << 8 | p[v->scene_num + 1];
    u8 *slot = n->sram + SAVE_SLOT(file);
    if (scene >= 0x65 || memcmp(slot + 0x1C, sv + 0x1C, 6) || memcmp(slot + 0x24, sv + 0x24, 8)) return;
    u8 buf[SAVE_LEN];
    memcpy(buf, sv, SAVE_LEN);
    buf[0x66] = (u8)(scene >> 8); buf[0x67] = (u8)scene;
    u8 *fl = buf + 0xD4 + scene * 0x1C;
    wr32(fl, rd32(p + 0x1D38)); wr32(fl + 4, rd32(p + 0x1D28));
    wr32(fl + 8, rd32(p + 0x1D3C)); wr32(fl + 12, rd32(p + 0x1D44));
    u32 sum = 0;
    for (u32 k = 0; k < SAVE_SUM_LEN; k += 2) sum += (u32)buf[k] << 8 | buf[k + 1];
    buf[SAVE_SUM_LEN] = (u8)(sum >> 8); buf[SAVE_SUM_LEN + 1] = (u8)sum;
    memcpy(slot, buf, SAVE_LEN);
    memcpy(n->sram + SAVE_SLOT(file + 3), buf, SAVE_LEN);
    n->save_dirty = 1;
    e->autosaves++;
}

/* Autosave (MM). The game has two kinds of save: the one the Song of Time writes (0x100C bytes,
 * loaded at the start of the first day), and an owl statue's (0x3CA0 bytes, loaded where and when
 * it was made, and wiped from the flash as it loads). An autosave is written like the owl
 * statue's, into the same place: the save in RAM marked as an owl save, the scene flags the
 * game keeps beside it put in (the area's live ones last), a new checksum, both copies.
 *   The statue the save was made at is what a load starts from, so an autosave says South Clock
 * Town's there, for another emulator's sake, and has MM_OURS in the top half of the entrance
 * (which a load never reads, and the game never sets). Loading one of those, the entrance is put
 * back to the saved one, and with the switch on it isn't wiped.
 *   A save the game itself then makes of the file (the Song of Time, or reaching Clock Town) is
 * newer than the autosave, which would load in front of it: the autosave is wiped. That and the
 * entrance go on with the switch off. */
#define MM_SAVE_LEN  0x3CA0u
#define MM_OURS      0x5350u
#define MM_MAIN(f)   ((f) * 0x4000u)
#define MM_OWL(f)    (0x8000u + (f) * 0x8000u)     /* and its second copy 0x4000 on */
#define MM_FLAG_SCENES 120u
static u32 mm_sum(const u8 *b, u32 len) {
    u32 sum = 0;
    for (u32 k = 0; k < len; k++)
        if (k != 0x100A && k != 0x100B) sum += b[k];
    return sum & 0xFFFF;
}
static int mm_save_is(const u8 *b, u32 len) {
    return !memcmp(b + 0x24, "ZELDA3", 6) && mm_sum(b, len) == ((u32)b[0x100A] << 8 | b[0x100B]);
}
/* the game's own save code where it's known to be: a changed game (a randomizer seed) may keep
 * its saves some other way */
static int mm_saves_known(n64 *n) {
    static const u32 at[][2] = { { 0x80158554u, 0x0C05151Bu }, { 0x80158548u, 0x0C05A750u },
                                 { 0x80145454u, 0x0C051CC5u }, { 0x801C6840u, 0x100 }, { 0x801C6844u, 0x180 },
                                 { 0x801C6848u, 0x200 }, { 0x801C684Cu, 0x280 }, { 0x801C6850u, 0x80 } };
    for (unsigned i = 0; i < sizeof at / sizeof *at; i++) {
        const u8 *p = ram(n, at[i][0], 4);
        if (!p || rd32(p) != at[i][1]) return 0;
    }
    return n->save_type == SAVE_FLASH;
}
static int mm_owl_ours(n64 *n, u32 file) {
    const u8 *o = n->flash + MM_OWL(file);
    return o[0] == (MM_OURS >> 8) && o[1] == (MM_OURS & 0xFF) && o[0x23] && !memcmp(o + 0x24, "ZELDA3", 6);
}
/* the function that wipes an owl save, called when one has just been loaded */
static int h_owl_wipe(n64 *n, void *ctx) {
    oot_enh *e = ctx;
    u32 file = (u32)n->cpu.gpr[5];
    u8 *sv = ram(n, e->ver->save, 0x30);
    if ((u32)n->cpu.gpr[31] != 0x8014545Cu || file > 1 || !sv || !mm_owl_ours(n, file)) return 0;
    wr32(sv, (u32)n->flash[MM_OWL(file) + 2] << 8 | n->flash[MM_OWL(file) + 3]);
    if (!e->v[OOT_ENH_AUTOSAVE]) return 0;
    rec_return(n);
    return 1;
}
/* every frame, whatever the switch says */
static void mm_saves(n64 *n, oot_enh *e) {
    for (u32 f = 0; f < 2; f++) {
        u32 h = 2166136261u;
        for (u32 k = 0; k < 0x100C; k += 4) h = (h ^ rd32(n->flash + MM_MAIN(f) + k)) * 16777619u;
        int changed = e->as_main_known && h != e->as_main[f];
        e->as_main[f] = h;
        if (!changed || !mm_owl_ours(n, f)) continue;
        for (u32 c = 0; c < 2; c++) {
            u8 *o = n->flash + MM_OWL(f) + c * 0x4000u;
            memset(o + 0x23, 0, 7);
            u32 sum = mm_sum(o, MM_SAVE_LEN);
            o[0x100A] = (u8)(sum >> 8); o[0x100B] = (u8)sum;
        }
        n->save_dirty = 1;
    }
    e->as_main_known = 1;
}
static int mm_flag_scene(int s) {
    switch (s) {
    case 0x18: return 0x16;
    case 0x00: return 0x45;
    case 0x5A: return 0x50;
    case 0x48: return 0x4D;
    case 0x5E: return 0x5D;
    case 0x59: return 0x58;
    }
    return s;
}
static void mm_autosave(n64 *n, oot_enh *e, u32 play) {
    const oot_ver *v = e->ver;
    const u8 *p = ram(n, play, v->ps_size);
    const u8 *sv = ram(n, v->save, 0x48D0);
    if (!p || !sv) return;
    u32 frames = rd32(p + 0x9C), file = rd32(sv + 0x3CA0);
    int in_play = rd32(sv + 0x3CA8) == 0 && file < 2;
    if (play != e->as_play || frames < e->as_frames) {     /* a new area */
        e->as_done = e->as_skip || !e->as_was_play;
        e->as_play = play; e->as_skip = 0;
    }
    if (e->as_skip) { e->as_done = 1; e->as_skip = 0; }
    e->as_frames = frames; e->as_was_play = in_play;
    if (e->as_done || frames < 10 || !in_play) return;
    /* not before Clock Town is first reached, nor in a cutscene's version of an area */
    if (!sv[5] || rd32(sv + 8) >= 0xFFF0 || rd16s(sv + v->hp_cap + 2) <= 0) return;
    if (p[v->cs_state] || p[v->msg_mode] || p[v->pause_state] || p[v->pause_state + 1]) return;
    if (p[v->trans_mode] || p[v->trans_trigger]) return;
    /* no timer running (a minigame) but the last hours' own; human Link with a sword or nothing on B */
    for (int t = 0; t < 7; t++)
        if (t != 3 && sv[0x3DD0 + t]) return;
    u8 b = sv[MM_BTN_ITEMS];
    if (sv[0x20] == 4 && !sv[4] && b != 0xFF && !(b >= 0x4D && b <= 0x4F)) return;
    e->as_done = 1;
    int scene = rd16s(p + v->scene_num);
    const u8 *m = n->flash + MM_MAIN(file);
    /* 7 is the grottos: the way out isn't in the save */
    if (scene < 0 || scene == 7 || !mm_saves_known(n)) return;
    /* the flash holds this file (either copy: the name), and no owl statue's save of it */
    if (!mm_save_is(m, 0x100C)) m += 0x2000;
    if (!mm_save_is(m, 0x100C) || memcmp(m + 0x2C, sv + 0x2C, 8) || rd32(sv) > 0xFFFF) return;
    if (mm_save_is(n->flash + MM_OWL(file), MM_SAVE_LEN) && n->flash[MM_OWL(file) + 0x23] && !mm_owl_ours(n, file)) return;
    u8 *buf = e->as_buf;
    memcpy(buf, sv, MM_SAVE_LEN);
    for (u32 i = 0; i < MM_FLAG_SCENES; i++) memcpy(buf + 0xF8 + i * 0x1C, sv + 0x3F68 + i * 0x14, 0x14);
    u32 fs = (u32)mm_flag_scene(scene), cs = scene == 0x18 ? 0x18u : fs;
    if (fs < MM_FLAG_SCENES) {
        u8 *fl = buf + 0xF8 + fs * 0x1C, *fc = buf + 0xF8 + cs * 0x1C;
        wr32(fl, rd32(p + 0x1E68)); wr32(fl + 4, rd32(p + 0x1E58)); wr32(fl + 8, rd32(p + 0x1E5C));
        wr32(fc + 12, rd32(p + 0x1E6C)); wr32(fc + 16, rd32(p + 0x1E74));
    }
    buf[0] = MM_OURS >> 8; buf[1] = MM_OURS & 0xFF;
    buf[0xE] = 0; buf[0xF] = 4;
    buf[0x23] = 1;
    memcpy(buf + 0x24, "ZELDA3", 6);
    u32 sum = mm_sum(buf, MM_SAVE_LEN);
    buf[0x100A] = (u8)(sum >> 8); buf[0x100B] = (u8)sum;
    memcpy(n->flash + MM_OWL(file), buf, MM_SAVE_LEN);
    memcpy(n->flash + MM_OWL(file) + 0x4000u, buf, MM_SAVE_LEN);
    n->save_dirty = 1;
    e->autosaves++;
}

/* ── cheats ──
 * The save's layout, found by reading each game's own code and watching its RAM. From the heart
 * capacity on, both games keep health (+2), the magic level (+4), magic (+5), rupees (+6) and
 * "has magic" (+0xC) in the same order. The upgrade word packs each bag's size in 3 bits
 * (quiver 0, bomb bag 3, seed bag 14, sticks 17, nuts 20) and the wallet in 2 (bit 12); the
 * same values give the same sizes in both games. */
static const u8 QUIVER[8] = { 0, 30, 40, 50 }, BOMB_BAG[8] = { 0, 20, 30, 40 },
                STICKS[8] = { 0, 10, 20, 30 }, NUTS[8] = { 0, 20, 30, 40 };
static const short WALLET[4] = { 99, 200, 500, 500 };
typedef struct { u8 slot, shift; const u8 *caps; } ammo_slot;
/* OoT: the ammo array is by item slot; bombchus hold 50 whatever the bag */
static const ammo_slot OOT_AMMO[] = { { 0, 17, STICKS }, { 1, 20, NUTS }, { 2, 3, BOMB_BAG }, { 3, 0, QUIVER }, { 6, 14, QUIVER }, { 8, 0, NULL } };
/* MM: the bomb bag holds bombchus too */
static const ammo_slot MM_AMMO[] = { { 1, 0, QUIVER }, { 6, 3, BOMB_BAG }, { 7, 3, BOMB_BAG }, { 8, 17, STICKS }, { 9, 20, NUTS } };

static void cheats(n64 *n, oot_enh *e) {
    const oot_ver *v = e->ver;
    int mm = v->dpad_items;
    u32 items = mm ? 0x70 : 0x74, ammo = mm ? 0xA0 : 0x8C, upg = mm ? 0xB8 : 0xA0;
    u32 mstate = mm ? 0x3F28 : 0x13F0, mcap = mm ? 0x3F2E : 0x13F4;
    u8 *sv = ram(n, v->save, mm ? 0x3F40 : 0x1400);
    if (!sv) return;
    /* OoT: a file is being played (not the title's demo) */
    if (!mm && (rd32(sv + 0x135C) != 0 || rd32(sv + 0x1354) > 2)) return;
    u8 *h = sv + v->hp_cap;
    u32 up = rd32(sv + upg);
    if (e->v[OOT_ENH_INF_HEALTH]) {
        int cap = rd16s(h), hp = rd16s(h + 2);
        /* not at 0: Link is dying then, and the game's own rules decide what happens */
        if (cap > 0 && cap <= 20 * 16 && hp > 0 && hp < cap) { wr16(h + 2, cap); e->cheat_refills++; }
    }
    if (e->v[OOT_ENH_INF_MAGIC] && h[0xC]) {
        /* only while no spell or the lens is counting the meter down, which waits for an exact value */
        int st = rd16s(sv + mstate), cap = rd16s(sv + mcap);
        if ((st == 0 || st == 7) && cap > 0 && cap <= 0x60 && (s8)h[5] < cap) { h[5] = (u8)cap; e->cheat_refills++; }
    }
    if (e->v[OOT_ENH_INF_AMMO]) {
        const ammo_slot *a = mm ? MM_AMMO : OOT_AMMO;
        int na = mm ? (int)(sizeof MM_AMMO / sizeof *MM_AMMO) : (int)(sizeof OOT_AMMO / sizeof *OOT_AMMO);
        for (int i = 0; i < na; i++) {
            if (sv[items + a[i].slot] == 0xFF) continue;
            int cap = a[i].caps ? a[i].caps[(up >> a[i].shift) & 7] : 50;
            if (cap > 0 && (s8)sv[ammo + a[i].slot] < cap) { sv[ammo + a[i].slot] = (u8)cap; e->cheat_refills++; }
        }
    }
    if (e->v[OOT_ENH_INF_RUPEES]) {
        int cap = WALLET[(up >> 12) & 3];
        if (rd16s(h + 6) < cap) { wr16(h + 6, cap); e->cheat_refills++; }
    }
    /* OoT: one count (inventory.gsTokens); MM: one per Spider House, the Swamp's first */
    if (e->v[OOT_ENH_ALL_TOKENS]) {
        for (int i = 0; i < (mm ? 2 : 1); i++) {
            u8 *t = sv + (mm ? 0xEC0 + 2 * i : 0xD0);
            int want = mm ? 30 : 100;
            if (rd16s(t) < want) { wr16(t, (u16)want); e->cheat_refills++; }
        }
    }
    /* small keys by dungeon (-1 until the first): OoT's Forest, Fire, Water, Spirit and Shadow
     * Temples, the well, the training ground, the hideout and Ganon's Castle; MM's four temples.
     * Not the Treasure Chest Shop's, which the game takes back itself. */
    if (e->v[OOT_ENH_INF_KEYS]) {
        static const u8 OOT_KEYS[] = { 3, 4, 5, 6, 7, 8, 11, 12, 13 }, MM_KEYS[] = { 0, 1, 2, 3 };
        const u8 *k = mm ? MM_KEYS : OOT_KEYS;
        int nk = mm ? (int)sizeof MM_KEYS : (int)sizeof OOT_KEYS;
        u8 *keys = sv + (mm ? 0xCA : 0xBC);
        for (int i = 0; i < nk; i++)
            if ((s8)keys[k[i]] < 1) { keys[k[i]] = 1; e->cheat_refills++; }
    }
}

void oot_enh_frame(n64 *n, oot_enh *e) {
    if (!e) return;
    if (!e->ver_known) { e->ver_known = 1; e->sver = version_of(n); }
    unflip(n, e);
    /* the text only while the cameras run, so never once the PlayState is gone */
    if (e->text_play && ++e->text_age > 6) e->text_play = 0;
    /* with a text box up the D-pad is the host's again: the ocarina's notes may be on it */
    const u8 *tp = e->installed && e->text_play ? ram(n, e->text_play, e->ver->ps_size) : NULL;
    e->text_open = tp && tp[e->ver->msg_mode];
    if (e->installed && e->v[OOT_ENH_FAST_TEXT] && e->text_play) fast_text(n, e, e->text_play);
    if (e->installed && e->v[OOT_ENH_FAST_SONGS] && e->text_play) fast_song(n, e, e->text_play);
    if (e->installed && e->v[OOT_ENH_FAST_SONGS] && e->text_play) fast_sot(n, e, e->text_play);
    if (e->installed && e->v[OOT_ENH_FAST_SONGS] && e->text_play) fast_double_time(n, e, e->text_play);
    if (e->installed && e->v[OOT_ENH_FAST_SONGS] && e->text_play) fast_soaring(n, e, e->text_play);
    if (e->installed && e->v[OOT_ENH_FAST_SONGS] && e->text_play) fast_warp_in(n, e, e->text_play);
    if (e->installed && e->v[OOT_ENH_FAST_TRANSFORM] && e->text_play) fast_transform(n, e, e->text_play);
    if (e->installed && e->v[OOT_ENH_SKIP_AREA_INTROS] && e->text_play) skip_area_intro(n, e, e->text_play);
    if (e->installed && e->v[OOT_ENH_SKIP_CUTSCENES] && e->ver->intro_game == 1) skip_or_rush(n, e, e->text_play);
    else if (e->installed && e->v[OOT_ENH_SKIP_CUTSCENES] && e->ver->intro_game == 2) rush_cutscene(n, e, e->text_play);
    else e->csk_play = 0, e->csk_press = 0, e->rush = 0;
    if (e->installed && e->ver->dpad_items) dpad_item(n, e);
    menu_check(n, e);
    /* also with the switch off: a save state made with it on brings the copy back */
    if (e->sver) skip_intro(n, e->sver, e->v[OOT_ENH_SKIP_INTRO]);
    if (e->sver && e->v[OOT_ENH_REMEMBER_SAVE]) remember_save(n, e->sver);
    int mm = e->sver && e->sver->intro_game == 2;
    if (mm) {
        mm_saves(n, e);
        if (!e->installed && (mm_owl_ours(n, 0) || mm_owl_ours(n, 1))) install(n, e);
    }
    if (e->installed && e->v[OOT_ENH_AUTOSAVE] && (mm || e->ver->entr_table)) {
        /* the next area is the one a file loads into; it may reuse the title's PlayState with
         * fewer frames than the title ran, so forget that one */
        if (file_select_up(n, e->ver)) { e->as_was_play = 0; e->as_play = 0; }
        else if (e->text_play) (mm ? mm_autosave : autosave)(n, e, e->text_play);
    }
    if (e->installed && e->text_play && (e->v[OOT_ENH_INF_HEALTH] || e->v[OOT_ENH_INF_MAGIC] || e->v[OOT_ENH_INF_AMMO] || e->v[OOT_ENH_INF_RUPEES] ||
                                         e->v[OOT_ENH_ALL_TOKENS] || e->v[OOT_ENH_INF_KEYS]) &&
        !file_select_up(n, e->ver))
        cheats(n, e);
    if (e->installed && e->text_play && (e->v[OOT_ENH_LINK_SIZE] != 100 || e->sz_actor || mm_mask(e) == MM_GIANT)) link_size(n, e, e->text_play);
}

int oot_enh_set(n64 *n, oot_enh *e, int id, int value) {
    if (!e || id < 0 || id >= OOT_ENH_COUNT) return 0;
    if (id == OOT_ENH_CAM_SPEED) value = value < 10 ? 10 : value > 400 ? 400 : value;
    if (id == OOT_ENH_FAST_TEXT) value = value < 0 ? 0 : value > 4 ? 4 : value;
    if (id == OOT_ENH_MM_MASK) value = value < 0 || value > MM_MASK_COUNT ? 0 : value;
    if (id == OOT_ENH_LINK_SIZE) value = value < 25 ? 25 : value > 300 ? 300 : value;
    if (id == OOT_ENH_MUSIC_VOL || id == OOT_ENH_SFX_VOL) {
        value = value < 0 ? 0 : value > 100 ? 100 : value;
        if (value != e->v[id]) e->vol_left = 0xFF;   /* every player is looked at again */
        if (value < 100) e->vol_used = 1;
    }
    e->v[id] = value;
    if (id == OOT_ENH_FREECAM && !value) { e->active = 0; e->idle = 0; }
    const oot_ver *v = version_of(n);
    if (!v) return 0;
    if (id == OOT_ENH_DPAD_EQUIP) e->equip_req = 0;
    if (id == OOT_ENH_AUTOSAVE && value) e->as_skip = 1;
    if (id == OOT_ENH_DPAD_ITEMS) { e->item_req = 0; if (e->item_phase) item_give_back(n, e); }
    int ok = 1;
    for (int i = 0; i < OOT_ENH_COUNT && !e->installed; i++) {
        if (i == OOT_ENH_CAM_SPEED || i == OOT_ENH_CAM_IDLE || i == OOT_ENH_SKIP_INTRO || i == OOT_ENH_REMEMBER_SAVE) continue;
        if ((i == OOT_ENH_MUSIC_VOL || i == OOT_ENH_SFX_VOL || i == OOT_ENH_LINK_SIZE) ? e->v[i] != 100 : e->v[i] != 0) { ok = install(n, e); break; }
    }
    return ok && (id != OOT_ENH_DPAD_EQUIP || (v->equip_fn && !own_dpad(n))) && (id != OOT_ENH_DPAD_ITEMS || (v->dpad_items && !own_dpad(n))) &&
           (id != OOT_ENH_REMEMBER_SAVE || v->entr_table) && (id != OOT_ENH_AUTOSAVE || v->entr_table || v->intro_game == 2) && (id != OOT_ENH_FULL_DETAIL_LINK || v->player_draw.addr) &&
           (id != OOT_ENH_FAR_ACTORS || v->actor_cull.addr) && (id != OOT_ENH_FAST_PUSH || v->step_to.addr) &&
           (id != OOT_ENH_FAST_TRANSFORM || v->player_ovl) && (id != OOT_ENH_SKIP_CUTSCENES || v->intro_game) &&
           ((id != OOT_ENH_MUSIC_VOL && id != OOT_ENH_SFX_VOL) || v->seq_vol.addr) &&
           (id != OOT_ENH_MM_MASK || (post_limb_of(v)->addr && (!value || value == MM_BUNNY || (e->masks.img && e->masks.dl[value - 1]))));
}
