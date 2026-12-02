// qbert -- Gottlieb's Q*bert (1982) on the ColecoVision: the cart runs the
// arcade board (../qb.c, MAME 0.288's emulation) from the user's ROMs on
// the card and sends the picture and the sound to the console as the Game
// Boy kernel's lists (../qbcv.c). RESET goes back to the menu.
//
//   core 1  serves the kernel and a list a TV frame (cvframes.c)
//   core 0  this loop: a list at a time (../qbrun.c), the board run for the
//           list's time, the newest picture's changes and the list's
//           samples, handed to core 1 as soon as it will take it
//
// The console runs the game's lists back to back (their sound is a sample
// stream), and each list runs the board for just the list's time (16.77
// ms), so the game keeps the arcade's speed. cvframes holds one list while
// the console runs another, so a list may take longer to make than its
// time when the one before took less. A list that isn't ready when the
// console wants it makes the console run the last one again (its sound
// once more) and puts the game a list behind. The note counts those.
//
// The ROMs (MAME's "qbert" set, and sc01a.bin from MAME's "votrsc01a" for
// the speech) are read from the file the menu found for the plugin's need
// (NEEDS /ARCADE/qbert.zip, firmware 1.11) and the rest of its folder, or
// under an older menu from /ARCADE, the card's /QBERT folder or
// /QBERT.ZIP, loose or zipped, and /VOTRSC01A.ZIP, each known by its size
// and CRC-32. The game's NVRAM (high scores, settings) is kept in qbert.nv
// next to the set, the same bytes as MAME's nvram/qbert/nvram, saved on
// the way back to the menu.
//
// Controls (qbpad.h): the joystick, a USB pad's d-pad or left stick,
// held on a diagonal; keypad * or # or - is a coin, keypad 1, + or either
// fire button one player, keypad 2 two players.
//
// Keypad 3 (or a USB pad's Home) opens the settings page (lib/dips,
// qbert_dips.h): the board's DIP switches by MAME's names, and the game's
// own options, which it keeps in its NVRAM (qbopts.h), kept in qbert.dip
// next to the set. The game reads its options at power on, so a change
// writes them into the NVRAM and starts the board again (the high scores
// kept).
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/watchdog.h"

#include "cvdiag.h"
#include "cvframes.h"
#include "cvpad.h"
#include "cvsd.h"
#include "vdp.h"
#include "gbkernel.h"
#include "handoff.h"
#include "dips/dipscard.h"
#include "qbcard.h"
#include "qbcv.h"
#include "qbert_dips.h"
#include "qbopts.h"
#include "qbpad.h"
#include "qbrun.h"

#define OPEN_US     20000           // serve the console this long before the card's (blocking) start
#define WATCHDOG_MS 4000            // a hang reboots into the menu
#define NOTE_US     1000000         // the menu's note is brought up to date this often
#define NOTICE_US   2500000         // how long the no-speech notice stays up
#define GAME        "Q*bert"        // in the menu's notes
#define TAG         "QB"

static qbcv_t enc;
static qbrun_t run;
static qbpad_t pad;
static qb_roms_t roms;
static uint8_t list[QBCV_LIST_MAX];
static size_t list_len;
static bool list_pending;                   // built, not published yet
static uint32_t seen_frames;
static fs_t fs;
static bool card_ok, game_on;
static const char *set_at;                  // the file the set was read from (qbcard_load_need), for the save
static uint32_t nv_crc;                     // the NVRAM as it was read (or made)
static dips_t dips;                         // the settings page, and the switches and options it sets
static char set_folder[FS_LNAME];           // the set's folder, where qbert.dip goes (qbert.nv's)

// A message's canvas, and the card's reads, use the picture's room: both
// come before the game, and a message's canvas is done with once
// qbcv_canvas has it.
#define CANVAS      (*(canvas_t *)(void *)qb_fb)
#define FILE_BUF    (&qb_fb[0][0])
#define FILE_MAX    ((uint32_t)sizeof qb_fb)
_Static_assert(sizeof(canvas_t) <= sizeof qb_fb, "the canvas fits the picture's room");
// The settings page's sector for qbert.dip: past the canvas in the
// picture's room, which no one uses then (at the start the card's reads
// are done; on the page the board is stopped, and after a change it draws
// a whole picture again)
#define SECTOR      ((uint8_t *)qb_fb + sizeof(canvas_t))
_Static_assert(sizeof(canvas_t) % 4 == 0 && sizeof(canvas_t) + 512 <= sizeof qb_fb, "the sector fits after the canvas");

// ---- the console ---------------------------------------------------------------------
static void tasks(void) {
    cvpad_task();
    cvf_task(time_us_32());
    watchdog_update();
}

static void publish(void) {
    if (list_pending && cvf_publish(list, list_len)) list_pending = false;
}

// TV frames the console has started since the last call (0: none yet, or
// the last list isn't out): for the messages' lists, a TV frame each
static uint32_t new_frames(void) {
    tasks();
    publish();
    if (list_pending) return 0;
    uint32_t f = cvf_frames(), n = f - seen_frames;
    seen_frames = f;
    return n;
}

static void send(void) {
    list_len = qbcv_tv_frame(&enc, list);
    list_pending = true;
    publish();
}

// ---- messages ------------------------------------------------------------------------
static void center(int y, const char *s, uint8_t color, int scale) {
    int w = (int)strlen(s) * 8 * scale;
    canvas_text(&CANVAS, w < VDP_W ? (VDP_W - w) / 2 : 0, y, s, color, scale);
}

static void message(const char *head, const char *l1, const char *l2, const char *l3) {
    canvas_init(&CANVAS);
    center(32, "Q*BERT", C_LYELLOW, 3);
    if (head) center(80, head, C_WHITE, 1);
    if (l1) center(100, l1, C_GRAY, 1);
    if (l2) center(112, l2, C_GRAY, 1);
    if (l3) center(124, l3, C_GRAY, 1);
    center(176, "RESET: BACK TO THE MENU", C_LBLUE, 1);
    qbcv_canvas(&enc, &CANVAS.px[0][0]);
}

// serve the console, a list a frame, for us microseconds (forever: 0)
static void serve_for(uint32_t us) {
    uint32_t t0 = time_us_32();
    while (!us || time_us_32() - t0 < us) {
        if (!new_frames()) continue;
        qbcv_sound(&enc, NULL, 0);
        send();
    }
}

static void __attribute__((noreturn)) fail(const char *why, const char *l2, const char *l3, const char *menu_note) {
    message("IT CAN'T START", why, l2, l3);
    cvf_note(menu_note);
    serve_for(0);
    for (;;) tight_loop_contents();
}

// between a file's sectors: the console keeps its picture
static void card_tick(void) {
    if (!new_frames()) return;
    qbcv_sound(&enc, NULL, 0);
    send();
}

// on the way back to the menu: the NVRAM, if the game changed it
static void going_back(void) {
    if (!card_ok || !game_on || qb_crc32(0, qb_nvram, sizeof qb_nvram) == nv_crc) return;
    watchdog_update();
    fs_set_writer(&fs, cvsd_write);
    if (qbcard_nv_save(&fs, set_at)) cvf_note(GAME ": scores saved");
    else cvf_note(GAME ": scores not saved");
    watchdog_update();
}

// ---- the game ------------------------------------------------------------------------
static uint32_t published, frames_at_start, us_max, pics_at_note;

// the controller and a USB pad, once a list
typedef struct {
    uint8_t joy, fire, key;                 // cvf_input()'s
    uint32_t dirs, buttons;                 // the pad's cvpad_dirs() and buttons
} controls_t;
static bool hold_off;                       // the page has just closed: nothing to the game till all is let go

// the controls, and the settings page's keys from them (dips_keys())
static unsigned controls(controls_t *c) {
    cvf_input(&c->joy, &c->fire, &c->key);
    gamepad_t g;
    c->dirs = c->buttons = 0;
    if (cvpad_get(0, &g)) {
        c->dirs = cvpad_dirs(&g);
        c->buttons = g.buttons;
    }
    const unsigned d = qbpad_joy_dirs(c->joy) | qbpad_gp_dirs(c->dirs);
    const bool fire = (c->fire & 3) != 3 || (c->buttons & (GP_SOUTH | GP_EAST | GP_WEST | GP_NORTH));
    const int k = c->key == QBKEY_3 ? 3 : c->key == QBKEY_0 ? 0 : -1;
    return dips_keys(d & QBDIR_UP, d & QBDIR_DOWN, d & QBDIR_LEFT, d & QBDIR_RIGHT, fire, k, -1, c->buttons & GP_HOME);
}

// one list: the controls, the board for the list's time, the list made,
// then handed over as soon as core 1 takes it
static void game_list(controls_t c, unsigned keys) {
    uint32_t t0 = time_us_32();
    if (hold_off && !keys && c.key == QBKEY_NONE && !c.buttons) hold_off = false;
    if (hold_off) c = (controls_t){0xff, 0xff, QBKEY_NONE, 0, 0};
    uint32_t buttons = c.buttons;
    if ((c.fire & 3) != 3) buttons |= GP_PLUS;          // a fire button: one player, as + is
    qbpad_frame(&pad, c.joy, c.key, c.dirs, buttons, &qb_in.in1, &qb_in.in4);
    list_len = qbrun_list(&run, list);
    uint32_t us = time_us_32() - t0;
    if (us > us_max) us_max = us;
    while (!cvf_publish(list, list_len)) tasks();
    published++;
    tasks();
}

// ---- the settings page (lib/dips's dips_frame()) ------------------------------------------
// The board stops while it's up. The page is drawn on a message's canvas
// (the picture's room), and its lists are a message's: no sound.
static void page_open(void *ctx) {
    (void)ctx;
    canvas_init(&CANVAS);
}

static void page_text(void *ctx, int col, int row, const char *s, uint8_t colour) {
    (void)ctx;
    canvas_fill(&CANVAS, col * 8, row * 8, (int)strlen(s) * 8, 8, C_BLACK);
    canvas_text(&CANVAS, col * 8, row * 8, s, colour, 1);
}

static void page_list(void *ctx) {
    (void)ctx;
    if (dips.dirty) {
        dips_draw(&dips, page_text, NULL);
        qbcv_canvas(&enc, &CANVAS.px[0][0]);
    }
    qbcv_sound(&enc, NULL, 0);
    list_len = qbcv_tv_frame(&enc, list);
    while (!cvf_publish(list, list_len)) tasks();
    published++;
    tasks();
}

// The page closed. Changed (qbert.dip written already): the options into
// the NVRAM, the switches into the board, and the board at power on again
// with its NVRAM, so the game reads them. Not changed: the board carries
// on and draws its whole picture again over the page.
static void page_back(void *ctx, bool changed) {
    (void)ctx;
    if (changed) {
        if (!dips.saved) cvf_note(GAME ": settings not saved");
        qbopts_put(&dips, qb_nvram);
        qb_in.dsw = dips_port(&dips, 0, qb_in.dsw);
        qb_init(&roms);
        qbrun_start(&run, &enc, &roms);
    } else {
        qb_redraw_all = true;
        memset(run.dirty, 0xff, sizeof run.dirty);
    }
    hold_off = true;
    frames_at_start = cvf_frames();         // the late count from here
    published = 0;
}

static const dips_calls_t page_calls = {page_open, page_list, page_back};

// the set's folder, where qbert.nv goes too (qbcard.c's): set_at's to its last /, or the top
static void find_set_folder(void) {
    const char *slash = strrchr(set_at, '/');
    const size_t n = slash ? (size_t)(slash - set_at) : 0;
    if (!n || n >= sizeof set_folder) {
        strcpy(set_folder, "/");
        return;
    }
    memcpy(set_folder, set_at, n);
    set_folder[n] = 0;
}

// the menu's bottom line, should RESET come: pictures a second, lists the
// console ran again for want of a new one (since the start), the slowest
// list this second
static void update_note(void) {
    static uint32_t t_last;
    uint32_t t = time_us_32();
    if (t - t_last < NOTE_US) return;
    int32_t again = (int32_t)(cvf_frames() - frames_at_start) - (int32_t)(published - 1);
    if (again < 0) again = 0;
    unsigned per_s = MIN(run.pictures - pics_at_note, 99u), ms = MIN(us_max / 1000, 99u), tenths = us_max / 100 % 10;
    uint32_t unsel, early, unhdr;
    cvf_bus_counts(&unsel, &early, &unhdr);
    char n[48];
    snprintf(n, sizeof n, TAG " %u/s %ldL %u.%ums r%u s%u h%u", per_s, (long)MIN(again, 9999), ms, tenths,
             (unsigned)MIN(run.resets, 9u), (unsigned)MIN(unsel, 999u), (unsigned)MIN(unhdr, 999u));
    cvf_note(n);
    t_last = t;
    pics_at_note = run.pictures;
    us_max = 0;
}

int main(void) {
    static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
    cvf_start(&cfg);
    cvd_start();
    cvd_stage(1);
    cvpad_init();
    qbcv_init(&enc);
    message("LOOKING FOR THE ROMS", "ON THE CARD", NULL, NULL);
    serve_for(OPEN_US);

    if (!cvsd_card_in() || !cvsd_init()) fail(cvsd_card_in() ? "THE CARD DIDN'T ANSWER" : "NO CARD IN THE SLOT", NULL, NULL, GAME ": no card");
    if (fs_mount(&fs, cvsd_read) != FS_OK) fail("NO FAT OR EXFAT ON THE CARD", NULL, NULL, GAME ": the card didn't mount");
    card_ok = true;
    cvd_stage(2);
    watchdog_enable(WATCHDOG_MS, true);
    fs_file_t need;
    const char *need_path = cvsd_need(0, &need);    // where the menu found the set (NULL: an older menu)
    uint32_t found = qbcard_load_need(&fs, need_path, &need, CVPLUGIN_NEED0, FILE_BUF, FILE_MAX, card_tick, &set_at);
    cvd_stage(3);
    if ((found & QBROMS_GAME) != QBROMS_GAME) {
        int missing = 0;
        const char *first = "";
        for (int i = 0; i < QB_ROM_FILES; i++)
            if (QBROMS_GAME & 1u << i && !(found & 1u << i) && !missing++) first = qb_rom_files[i].name;
        char l2[40], note[48];
        if (!(found & QBROMS_GAME)) snprintf(l2, sizeof l2, "NONE OF ITS 11 FILES IS THERE");
        else snprintf(l2, sizeof l2, "%d OF 11 MISSING: %.14s", missing, first);
        for (char *c = l2; *c; c++)
            if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 'a' + 'A');
        snprintf(note, sizeof note, GAME ": %d of 11 ROMs missing", missing);
        if (need_path) {                // the set the menu gave: it asks for another next time
            cvsd_need_bad(0);
            fail("THAT ISN'T Q*BERT'S SET", "PICK IT AGAIN NEXT TIME", l2, note);
        }
        fail("PUT MAME'S QBERT.ZIP", "IN /ARCADE ON THE CARD", l2, note);
    }
    if (!(found & QBROMS_SC01A)) {
        message("NO SPEECH ROM ON THE CARD", "PUT SC01A.BIN, OR VOTRSC01A.ZIP,", "NEXT TO THE SET FOR ITS VOICE.",
                "THE GAME STARTS WITHOUT IT.");
        serve_for(NOTICE_US);
    }
    memset(qb_nvram, 0xff, sizeof qb_nvram);        // MAME's start without a file
    qbcard_nv_load(&fs, set_at);
    nv_crc = qb_crc32(0, qb_nvram, sizeof qb_nvram);
    // the settings page: qbert.dip next to the set (and qbert.nv). A good
    // one's options go into the NVRAM (with their sum) for the game to
    // read; without one the page shows the NVRAM's, or the factory's.
    find_set_folder();
    dips_init(&dips, &qbert_dips);
    if (dips_load(&dips, &fs, set_folder, SECTOR)) qbopts_put(&dips, qb_nvram);
    else qbopts_get(&dips, qb_nvram);
    qb_in.dsw = dips_port(&dips, 0, qb_in.dsw);
    fs_set_writer(&fs, cvsd_write);                 // (for the page's dips_save())
    qbroms_roms(&roms, found);
    qb_speech_skip(true);
    qb_init(&roms);
    qbrun_start(&run, &enc, &roms);
    game_on = true;
    cvf_on_exit(going_back);
    cvd_stage(4);
    cvf_note(found & QBROMS_SC01A ? GAME : GAME ": no speech ROM");

    while (list_pending) tasks(), publish();          // the last message's list out first
    frames_at_start = cvf_frames();
    for (;;) {
        controls_t c;
        const unsigned keys = controls(&c);
        if (dips_frame(&dips, keys, &fs, set_folder, SECTOR, &page_calls, NULL)) game_list(c, keys);
        update_note();
    }
}
