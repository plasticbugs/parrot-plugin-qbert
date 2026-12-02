#!/bin/sh
# test/run.sh -- the plugin on a Mac: its own code (src/qbert) run against
# the starter kit's models of the console, the card and the pads (the kit's
# test/host), with a script of inputs, then the lists it sent played to the
# SDK's real frame kernel in headless MAME, whose picture must be the
# model's.
#
#   PARROTCART_KIT=path/to/kit QBERT_ZIP=path/to/qbert.zip test/run.sh [test ...]
#
#   qbert        no card; then the set, a coin, a game
#   qbert-dips   the settings page (keypad 3): qbert.dip, the NVRAM's options
#
# PARROTCART_KIT is the starter kit (https://github.com/plasticbugs/parrot-plugin-template),
# with lib/dips: its test/host builds this plugin for the Mac, its
# tools/mkcard.sh makes the card images (a Mac's hdiutil) and its
# tools/mame-replay.sh plays the lists. QBERT_ZIP is MAME's qbert.zip, and
# VOTRAX_ZIP its votrsc01a.zip for the speech (left out: the plugin says so
# and plays without). Neither goes in the repository. The MAME step needs
# mame, sjasmplus and MAME_ROMPATH, a folder with the ColecoVision's BIOS,
# coleco.zip (NO_MAME=1 skips it). Output in $TMPDIR/parrotcart-test.
#
# Two things the models find in every run are the release's own (0.1.13's
# lists, unchanged here), said and not failed: the lists with the sound are
# 55 T short of a frame by MAME's costs ("a back-to-back list runs 59681 T",
# and MAME's kernel waits for the next frame after each), and qbcv.c's
# filter shifts a negative number left (UBSan; the M33 does what's meant).
set -e
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/.." && pwd)
kit=${PARROTCART_KIT:?set PARROTCART_KIT to the starter kit folder}
kit=$(cd "$kit" && pwd)
[ -f "$kit/test/host/build.sh" ] && [ -f "$kit/lib/dips/dips.h" ] || { echo "test/run.sh: $kit isn't the kit, with lib/dips" >&2; exit 2; }
out=${TMPDIR:-/tmp}/parrotcart-test
mkdir -p "$out"
names=$(sed -n 's/^if wanted \([A-Za-z0-9_-]*\);.*/\1/p' "$0" | sort -u)
for want in "$@"; do
    printf '%s\n' "$names" | grep -qx -- "$want" || { echo "test/run.sh: no test \"$want\". The tests:" $names >&2; exit 2; }
done
wanted() { [ -z "$ONLY" ] && return 0; case " $ONLY " in *" $1 "*) return 0 ;; esac; return 1; }
ONLY="$*"
status=0
have_mame=1
[ -z "${NO_MAME:-}" ] && command -v mame >/dev/null 2>&1 && command -v sjasmplus >/dev/null 2>&1 && [ -n "${MAME_ROMPATH:-}" ] || have_mame=0
[ $have_mame = 1 ] || echo "(no MAME step: NO_MAME is set, mame or sjasmplus isn't here, or MAME_ROMPATH isn't set)"

# the plugin for the Mac: src/qbert as the cart builds it (CMakeLists.txt's
# defines and NEEDS), MAME's board code as someone else's (no UBSan)
bin=$out/qbert-host/run
mkdir -p "$out/qbert-host"
"$kit/test/host/build.sh" "$top/src/qbert" "$bin" --vendor qb.c --vendor m6502.c --vendor votrax.c \
    --src ../starwars/swzip.c --src ../../lib/dips/dips.c --src ../../lib/dips/dipscard.c \
    --include ../../lib --include ../../test/host --define 'CVPLUGIN_NEED0="/ARCADE/qbert.zip"' \
    --define VT_REAL=float --define VT_IS_FLOAT=1 --define QB_NBIN=256 --define QB_AUD_RING=256 \
    2>"$out/qbert-host/build.log" || { echo "the Mac build FAILED:"; head -20 "$out/qbert-host/build.log"; exit 1; }
if grep -v '^ld: warning' "$out/qbert-host/build.log" | grep -q 'warning:'; then
    echo "FAIL: warnings:"; grep 'warning:' "$out/qbert-host/build.log" | head; status=1
fi

# the release's two (above), said once a run
known='a back-to-back list runs 59681 T by|qbcv\.c:766:25'

# run NAME [patterns] -- the plugin on the models, with PC_* set by the
# caller (the lists back to back, as the plugin sends them); the log must
# match each pattern (grep -E), and MAME's kernel show the same picture
run() {
    name=$1; shift
    o=$out/$name
    rm -rf "$o"; mkdir -p "$o"
    echo "$name"
    PC_OUT=$o PC_BACK_TO_BACK=1 "$bin" >"$o/run.txt" 2>&1 || true
    unset PC_SCRIPT PC_END PC_CARD PC_NEED0
    # (its last line says FAILED for the release's two as well)
    if grep -E '^FAIL|runtime error|Sanitizer' "$o/run.txt" | grep -Eqv "$known"; then
        echo "  FAIL:"; grep -E '^FAIL|runtime error|Sanitizer' "$o/run.txt" | grep -Ev "$known" | head -5 | sed 's/^/    /'; status=1
    elif ! grep -q 'back to the menu' "$o/log.txt"; then
        echo "  FAIL: the run didn't end:"; tail -3 "$o/run.txt" | sed 's/^/    /'; status=1
    fi
    grep -q "59681 T" "$o/run.txt" && echo "  (the release's lists, 55 T short of a frame by MAME's costs)"
    for want in "$@"; do
        grep -Eq -- "$want" "$o/log.txt" || { echo "  FAIL: nothing in $o/log.txt matches: $want"; status=1; }
    done
    if [ $have_mame = 1 ]; then
        if "$kit/tools/mame-replay.sh" "$o/lists.bin" "$o" 200 >"$o/mame.log" 2>&1 &&
           python3 -I "$kit/tools/png256.py" same "$o/screen.png" "$o/mame-256x192.png" >>"$o/mame.log" 2>&1; then
            echo "  MAME: the real kernel shows the same picture ($(grep -o '[0-9]* of [0-9]* lists run' "$o/mame.log"))"
            grep -q 'replay: 0 lists took longer' "$o/mame.log" || { echo "  FAIL in MAME: $(grep 'took longer' "$o/mame.log")"; status=1; }
            ! grep -q 'lists back to back' "$o/mame.log" ||
                echo "  (MAME: $(grep -o '[0-9]* lists back to back, [0-9]* of them followed by a wait' "$o/mame.log"))"
        else
            echo "  FAIL in MAME:"; tail -3 "$o/mame.log" | sed 's/^/    /'; status=1
        fi
    fi
}

detach() { hdiutil detach -quiet "$1" 2>/dev/null || { sleep 1; hdiutil detach -quiet -force "$1"; }; }
# a card image from a tree: card TREE NAME -> $out/card-NAME.cdr (FAT32, MBR)
card() { "$kit/tools/mkcard.sh" "$1" "$out/card-$2.cdr" fat32 mbr >/dev/null; }
# a new tree with the set in /ARCADE: tree NAME -> $out/tree-NAME
tree() {
    t=$out/tree-$1
    rm -rf "$t"; mkdir -p "$t/ARCADE" "$t/PLUGINS/ARCADE"
    cp "$QBERT_ZIP" "$t/ARCADE/qbert.zip"
    [ -z "${VOTRAX_ZIP:-}" ] || cp "$VOTRAX_ZIP" "$t/ARCADE/votrsc01a.zip"
}
# macOS's fsck of a card the plugin wrote to
card_fsck() {
    dev=$(hdiutil attach -nomount -readonly "$out/card-$1.cdr" | awk '$1 ~ /s[0-9]+$/ {d = $1} END {print d}')
    if fsck_msdos -n "$dev" >"$out/fsck-$1.log" 2>&1; then echo "  macOS: fsck clean"
    else echo "  FAIL: fsck_msdos (fsck-$1.log)"; status=1; fi
    detach "${dev%s*}"
}
# a card's /ARCADE/FILE copied out to $out/NAME.FILE (none: no copy)
take() {
    mnt=$out/mnt-$1; mkdir -p "$mnt"
    rm -f "$out/$1.$2"
    hdiutil attach -quiet -readonly -nobrowse -mountpoint "$mnt" "$out/card-$1.cdr"
    [ ! -f "$mnt/ARCADE/$2" ] || cp "$mnt/ARCADE/$2" "$out/$1.$2"
    detach "$mnt"
}
# the checks: is NAME's qbert.dip WANT (hex)? qbert.nv's options WANT? the snap's lives N?
dip_is() {
    got=$(od -An -tx1 "$out/$1.qbert.dip" 2>/dev/null | tr -d ' \n')
    if [ "$got" = "$2" ]; then echo "  qbert.dip: $got ($3)"; else echo "  FAIL: qbert.dip is ${got:-not there}, not $2"; status=1; fi
}
nv_is() {
    got=$(python3 -I "$here/qbnv.py" show "$out/$1.qbert.nv" 2>&1)
    if [ "$got" = "$2" ]; then echo "  qbert.nv: $got"; else echo "  FAIL: qbert.nv: $got (not $2)"; status=1; fi
}
lives_are() {
    got=$(python3 -I "$here/lives.py" "$out/$1/$2.png" "$kit")
    if [ "$got" = "$3" ]; then
        if [ "$got" = title ]; then echo "  no game: the title screen ($2.png)"; else echo "  the game: $got lives in reserve ($2.png)"; fi
    else echo "  FAIL: $2.png shows $got lives in reserve, not $3"; status=1; fi
}
no_dip() {
    if [ -f "$out/$1.qbert.dip" ]; then echo "  FAIL: a qbert.dip where the page didn't change anything"; status=1
    else echo "  no qbert.dip made"; fi
}

if wanted qbert; then
    PC_END=1500 run qbert-nocard 'note "Q\*bert: no card"' 'back to the menu'
    if [ -z "${QBERT_ZIP:-}" ]; then
        echo "qbert-play"; echo "  (left out: QBERT_ZIP isn't set)"
    else
        tree play; card "$out/tree-play" play
        PC_CARD=$out/card-play.cdr PC_NEED0=/ARCADE/qbert.zip PC_END=24000 PC_SCRIPT="7000:snap=attract
            10000:key=* 10150:key= 11000:key=1 11150:key= 22000:snap=game" run qbert-play 'note "QB [0-9]+/s [01]L'
        lives_are qbert-play game 2
        take play qbert.nv; nv_is play "lives 3 bonus 8000 every 14000 normal 1 coin 1 play sum ok"
        card_fsck play
    fi
fi

# The settings page, with QBERT_ZIP. Its page: keypad 3 opens and closes it,
# the stick picks a line (LIVES first) and changes it, fire closes it too.
# A game's lives in reserve are counted in its picture (lives.py), and the
# NVRAM the plugin saves on the way back to the menu is read (qbnv.py).
page_5="6000:key=3 6100:key= 6500:snap=page 6600:joy=right 6700:joy= 6800:joy=right 6900:joy= 7200:snap=changed
    7300:joy=fire 7400:joy="                   # lives 3 to 5, closed with fire
game="20000:key=* 20150:key= 21000:key=1 21150:key= 33000:snap=lives"
dip_5=444950530103024a00000000000000af        # "DIPS", 1, 3 ports: 02 (MAME's DSW) 4a (5 lives, 8000, 14000) 00
if wanted qbert-dips; then
    if [ -z "${QBERT_ZIP:-}" ]; then
        echo "qbert-dips"; echo "  (left out: QBERT_ZIP isn't set)"
    else
        # (a) the page opened and shut with nothing changed (the game's
        # picture back whole), then 5 lives: qbert.dip, the board started
        # again, a game with 5 lives, and the NVRAM saved with them
        tree dips; card "$out/tree-dips" dips; cp "$out/card-dips.cdr" "$out/card-none.cdr"
        PC_CARD=$out/card-dips.cdr PC_NEED0=/ARCADE/qbert.zip PC_END=35000 PC_SCRIPT="3000:key=3 3100:key= 3500:snap=page0
            3600:key=3 3700:key= 4700:snap=back $page_5 $game" run qbert-dips 'note "QB [0-9]+/s [01]L'
        take dips qbert.dip; dip_is dips $dip_5 "5 lives"
        take dips qbert.nv; nv_is dips "lives 5 bonus 8000 every 14000 normal 1 coin 1 play sum ok"
        lives_are qbert-dips lives 4
        card_fsck dips
        # (b) the same card again, the page left shut: 5 lives from the start
        PC_CARD=$out/card-dips.cdr PC_NEED0=/ARCADE/qbert.zip PC_END=35000 PC_SCRIPT="$game" run qbert-dips-kept
        lives_are qbert-dips-kept lives 4
        # (c) a card whose page was never opened: no qbert.dip, 3 lives
        PC_CARD=$out/card-none.cdr PC_NEED0=/ARCADE/qbert.zip PC_END=35000 PC_SCRIPT="$game" run qbert-dips-none
        take none qbert.dip; no_dip none
        take none qbert.nv; nv_is none "lives 3 bonus 8000 every 14000 normal 1 coin 1 play sum ok"
        lives_are qbert-dips-none lives 2
        # (d) qbert.dip as firmware 1.14's menu makes it (USES dips): 16
        # zeros, the factory's settings, and the page's change written into it
        tree menu; head -c 16 /dev/zero > "$out/tree-menu/ARCADE/qbert.dip"; card "$out/tree-menu" menu
        PC_CARD=$out/card-menu.cdr PC_NEED0=/ARCADE/qbert.zip PC_END=12000 PC_SCRIPT="$page_5" run qbert-dips-menu
        take menu qbert.dip; dip_is menu $dip_5 "the menu's file, now 5 lives"
        card_fsck menu
        # (f) qbert.nv with options of its own (good sum) and no qbert.dip:
        # the page shows them, shut again changes nothing, and the game
        # plays them (2 coins a play: two coins for the game)
        tree nv; python3 -I "$here/qbnv.py" make "$out/tree-nv/ARCADE/qbert.nv" 4 10000 16000 hard 2 1; card "$out/tree-nv" nv
        PC_CARD=$out/card-nv.cdr PC_NEED0=/ARCADE/qbert.zip PC_END=35000 PC_SCRIPT="6000:key=3 6100:key= 6500:snap=page
            6600:key=3 6700:key= 20000:key=* 20150:key= 20500:key=* 20650:key= 21000:key=1 21150:key= 33000:snap=lives" \
            run qbert-dips-nv
        take nv qbert.dip; no_dip nv
        take nv qbert.nv; nv_is nv "lives 4 bonus 10000 every 16000 hard 2 coin 1 play sum ok"
        lives_are qbert-dips-nv lives 3
        # (g) qbert.nv with a bad sum (the game would take its factory
        # settings) and (a)'s qbert.dip: the game plays the file's 5 lives
        tree bad; python3 -I "$here/qbnv.py" make "$out/tree-bad/ARCADE/qbert.nv" 4 10000 16000 hard 2 1 --bad-sum
        cp "$out/dips.qbert.dip" "$out/tree-bad/ARCADE/qbert.dip"; card "$out/tree-bad" bad
        PC_CARD=$out/card-bad.cdr PC_NEED0=/ARCADE/qbert.zip PC_END=35000 PC_SCRIPT="$game" run qbert-dips-bad
        take bad qbert.nv; nv_is bad "lives 5 bonus 8000 every 14000 normal 1 coin 1 play sum ok"
        lives_are qbert-dips-bad lives 4
        # (h) a coin, then the page shut with fire, held a while: the page
        # stays up while fire is held (the stick does nothing), and shuts
        # when it's let go without starting a game; keypad 1 starts one
        tree fire; card "$out/tree-fire" fire
        PC_CARD=$out/card-fire.cdr PC_NEED0=/ARCADE/qbert.zip PC_END=33000 PC_SCRIPT="10000:key=* 10150:key= 12000:key=3 12100:key=
            12400:snap=page 12500:joy=fire 12800:joy=fire+right 13000:joy=fire 13200:snap=held 13500:joy= 18000:snap=after
            19000:key=1 19150:key= 31000:snap=lives" run qbert-dips-fire
        if python3 -I "$kit/tools/png256.py" same "$out/qbert-dips-fire/page.png" "$out/qbert-dips-fire/held.png" >/dev/null; then
            echo "  fire held: the page still up, unchanged by the stick (held.png)"
        else echo "  FAIL: held.png isn't the page as it was"; status=1; fi
        lives_are qbert-dips-fire after title
        lives_are qbert-dips-fire lives 2
        take fire qbert.dip; no_dip fire
    fi
fi
[ $status = 0 ] && echo "all passed" || echo "FAILED"
exit $status
