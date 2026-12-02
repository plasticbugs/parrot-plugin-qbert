0.1.14-dips (a test build, not a release):

- Keypad 3, or a USB pad's Home button, opens the game's settings: lives, bonus lives, difficulty, demo sounds, free play and coins. They're kept in `qbert.dip` next to the set, and the game's own ones in `qbert.nv` too. A change starts the game again with your high scores kept.
- lib/dips from the kit's 8e28ceb.

Changes since 0.1.10:

- Your MAME set can go anywhere on the card now. With cart firmware 1.11 or later, the cart looks for `/ARCADE/qbert.zip`, and if it isn't there it asks you to pick the set once and remembers where it is. With older firmware it looks only in `/ARCADE`, `/QBERT` and `/QBERT.ZIP`.
- High scores and settings are now saved as `qbert.nv` next to the set. While the set stays in `/QBERT`, that's the same file as the old `/QBERT/QBERT.NV`. If you move the set, move that file with it as `qbert.nv`.
- More USB pads work: Xbox 360, Xbox One and Series pads, and the Logitech F310 in either mode. Pads that showed up but never sent their buttons work now too. The Xbox pad support is ported from OGX-Mini (MIT).
- Fixes the full-screen flashes and most of the stray lines on consoles without the Super Game Module.

Source: https://github.com/plasticbugs/parrot-plugin-qbert/tree/v0.1.13
