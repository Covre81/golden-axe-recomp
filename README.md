# Golden Axe Recomp

An unofficial native PC port of **Golden Axe**
for the Sega Genesis / Mega Drive, built with the
[Genesis recompilation framework](https://github.com/mstan/segagenesisrecomp).
Play with adaptive widescreen, remappable controls, rewind, and a visual
save-state browser.

**Status: test build.** The game is playable from start to finish with one or
two players. The 1:1 verification against BlastEm described below covers
29 segments, 75,940/75,944 frames `1:1` (99.9947%); the 4 differing
frames are isolated VBlank-boundary frames under heavy load. A continuous
43,038-frame run from cold boot to the Ending has 0 coverage misses and is
byte-exact until `k=19,273`, where a BlastEm lag frame shifts subsequent
inputs by one frame, so it is functional and coverage evidence only, not
byte-for-byte `DUAL_PASS`. The build identifies itself as `1.0.0`; treat
it as a release candidate, not a stable release. Bug reports are welcome
(see [Reporting bugs](#reporting-bugs)).

You must supply your own **Golden Axe (World) (Rev A)** ROM (524,288 bytes,
CRC32 `665D7DF9`). The source and release packages do not include the game ROM.

## Download

Windows test builds, when published, are on the
[Releases page](https://github.com/Covre81/golden-axe-recomp/releases).
Extract the zip, run `GoldenAxeRecomp.exe`, and select your ROM in the
launcher. If there is no build there yet, build from source (below).

## Controls, saves, and rewind

Default game controls can be remapped in the launcher.

| Tool | Keyboard | Controller |
| --- | --- | --- |
| Save-state browser | F7 | Back/View + RB |
| Rewind browser | F8 | Back/View + right-stick click |

In either browser, use arrows or the D-pad to select, **Enter / A** to load
or restore, and **Esc / B** to cancel. In the save-state browser, **S / X**
saves into the selected slot. Browser button names refer to the Xbox layout.

Rewind needs a few seconds of play to build its history. Its depth and
snapshot interval are configurable in the launcher. Existing
`native_save_N.bin` files work in the visual browser.

<details>
<summary>Direct save-slot shortcuts</summary>

**Shift+F1–F9** saves to a slot. **F1–F6** and **F9** load directly;
**Ctrl+F7** and **Ctrl+F8** load slots 7 and 8.

</details>

## Building from source

Clone with submodules (`git clone --recursive https://github.com/Covre81/golden-axe-recomp.git`), then place the supported ROM at `game/goldenaxe.bin`:

**Windows:** install Visual Studio 2022 with C++ build tools, CMake, and Python 3.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target GoldenAxeRecomp --parallel
./build/Release/GoldenAxeRecomp.exe
```

**Linux:** install a C/C++ compiler, CMake, Python 3, `pkg-config`, SDL2
development headers, and OpenGL development libraries.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target GoldenAxeRecomp --parallel
./build/GoldenAxeRecomp
```

CMake builds the recompiler and generates the game code from your ROM.

### Packaging a Windows release zip

```powershell
python tools/make_release.py
```

This builds a production configuration in `build-release/` (debug server and
diagnostics off) and writes `release/GoldenAxeRecomp-v<version>-win64.zip`
through the engine's allowlist packager, which refuses to include a ROM, saves,
or logs. It runs locally only: the game code is generated from your ROM at
build time, so it cannot run on a public CI runner. The rules are in the
engine's [RELEASING.md](https://github.com/Covre81/segagenesisrecomp/blob/fix/ga7-vdp-fill-fifo-cycle-carry/RELEASING.md).

The release zips under `release/*.zip` are not versioned; only
`release/README.txt` is tracked. The generated zip includes neither the ROM
nor box art.

## Verified 1:1 coverage against BlastEm

Verification compares game RAM (`$FFC000`–`$FFFFFF`, excluding the stack page
`$FFFC00`–`$FFFCFF`) byte for byte at every VBlank between this recompilation
and BlastEm. `DUAL_PASS=True` means every frame in the segment had zero
differences; `boot_delta=0` and **0 coverage misses** (`floor_coverage.toml`,
`dispatch_misses.toml`, `floor_unsafe.toml`, `interior_label_misses.toml`)
hold across every segment below.

| # | Segment | What it covers | Frames | Result |
| ---: | --- | --- | ---: | --- |
| 1 | demo1 | Attract demo (mode 0x8010), no input | 1,600 | 1,600/1,600, `boot_delta=0`, `DUAL_PASS=True` |
| 2 | stage1 | Stage 1 played, default character (START on selection; `$FFFE83=0`) | 3,000 | 3,000/3,000, `boot_delta=0`, `DUAL_PASS=True` |
| 3 | boss | Stage 1 boss (boss−60 to boss+900; modes 0x800C and 0x801C) | 960 | 960/960, `boot_delta=0`, `DUAL_PASS=True` |
| 4 | stage2 | Stage 2, 1,500-frame window from stage start, default character | 1,500 | 1,500/1,500, `boot_delta=0`, `DUAL_PASS=True` |
| 5 | stage3 | Stage 3, 1,500-frame window | 1,500 | 1,500/1,500, `boot_delta=0`, `DUAL_PASS=True` |
| 6 | stage4 | Stage 4, 1,000-frame window | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 7 | stage5 | Stage 5, 1,000-frame window | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 8 | stage6_deathadder | Stage 6, Death Adder, 1,000-frame window | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 9 | stage7_deathbringer | Stage 7, Death Bringer, 1,000-frame window | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 10 | ending | Ending (mode 0x8024), 1,500 frames | 1,500 | 1,500/1,500, `boot_delta=0`, `DUAL_PASS=True` |
| 11 | tyris_magic | Tyris Flare (RIGHT on selection; `$FFFE83=2`), Stage 1, scripted walking, attacks, jump and magic (A) | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 12 | gilius_magic | Gilius Thunderhead (LEFT on selection; `$FFFE83=1`), Stage 1, same scripted routine with magic | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 13 | duel_mode | Duel mode (menu: DOWN, DOWN, START; mode 0x8038), scripted combat with magic, player 1 input only | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 14 | stage5_combat_magic | Stage 5 with scripted combat and magic | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 15 | stage7_combat_magic | Stage 7 with scripted combat and magic | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 16 | ending_full | Full ending (mode 0x8024), 3,500 frames | 3,500 | 3,500/3,500, `boot_delta=0`, `DUAL_PASS=True` |
| 17 | coop_2p | Two-player cooperative arcade mode, Stage 1: P1 Ax Battler (`$FFFE83=0`) + P2 Gilius (`$FFFE93=2`), active movement, combat, jump, and magic inputs via `PLAYER 2` | 1,500 | 1,500/1,500, `boot_delta=0`, `DUAL_PASS=True` |
| 18 | options_sound_test | Options menu, Life/Controls settings, and Sound Test (`$FFC1A0`/`$FFC1A2`/`$FFC1A3`, `$FFFE35`/`$FFFE36`) | 900 | 900/900, `boot_delta=0`, `DUAL_PASS=True` |
| 19 | beginner_mode | Beginner mode active (`$FFC104` bit 2 = 1) with scripted Stage 1 gameplay | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 20 | duel_2p | Two-player Duel mode (mode 0x8038) with active P1 and P2 movement and combat | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 21 | thief_camp | Thief camp bonus scene (mode 0x801C) with thief spawn (`0x1E`) and camp item drops | 900 | 900/900, `boot_delta=0`, `DUAL_PASS=True` |
| 22 | mount_combat | Stage 3 beast mount combat (471 mounted frames, `$FFD003` bit 2 = 1, 7 mounted animations) | 1,000 | 1,000/1,000, `boot_delta=0`, `DUAL_PASS=True` |
| 23 | stage2_full | Full Stage 2 from start through boss to camp transition (0x800C → 0x801C) | 3,687 | 3,687/3,687, `boot_delta=0`, `DUAL_PASS=True` |
| 24 | stage3_full | Full Stage 3 from start through boss to camp transition (0x800C → 0x801C) | 5,477 | 5,476/5,477 (99.9817%), `boot_delta=0`, 0 drift (1 transient heavy-lag frame `k=4697`) |
| 25 | stage4_full | Full Stage 4 from start through boss to camp transition (0x800C → 0x801C) | 4,325 | 4,325/4,325, `boot_delta=0`, `DUAL_PASS=True` |
| 26 | stage5_full | Continuous Stages 4 → 5 → 6 (Death Adder `0x4A`) → 7 (Death Bringer `0x4B`) → Ending (0x8024) | 12,831 | 12,829/12,831 (99.9844%), `boot_delta=0`, 0 drift (2 transient heavy-lag frames `k=3035`, `k=5695`) |
| 27 | stage6_deathadder_full | Full Stage 6 (Death Adder) through Stage 7 to Ending (0x8024) | 7,962 | 7,961/7,962 (99.9874%), `boot_delta=0`, 0 drift (1 transient heavy-lag frame `k=2916`) |
| 28 | stage7_deathbringer_full | Full Stage 7 through Death Bringer (`0x4B`) defeat to Ending (0x8024) | 7,255 | 7,255/7,255, `boot_delta=0`, `DUAL_PASS=True` |
| 29 | coop_2p_boss | Two-player cooperative Stage 1 from start through boss defeat to camp (0x800C → 0x801C) | 5,547 | 5,547/5,547, `boot_delta=0`, `DUAL_PASS=True` |

**Total: 29 verified segments, 75,940/75,944 frames `1:1` (99.9947%), `boot_delta=0`, 0 drift, 0 coverage misses.**
Segments 1–17 total 24,060 frames (100% `DUAL_PASS`); segments 18–22 total 4,800 frames (100% `DUAL_PASS`); segments 23–29 total 47,084 frames (47,080/47,084 byte-exact). All 4 differing frames across segments 24, 26, and 27 are isolated 1-frame VBlank-boundary frames under heavy load where `rc_cur == bl_next` (100% of differing bytes) and byte-exact `1:1` parity reconverges immediately on `k+1`.

**Not yet verified as `DUAL_PASS`.** A 30th run, `arcade_full_playthrough`
(cold boot, no stage-select), covers all 8 stages (`$FFFE2D` = 0–7), 4 Camp
(`0x801C`) and 4 Map (`0x8018`) transitions, 5 bosses (including Death Adder
`0x4A` and Death Bringer `0x4B`), and the Ending (`0x8024`) in 43,038
continuous frames with **0 coverage misses**. It is byte-exact `1:1` for
19,272/19,273 frames until `k=19273` (Stage 3 boss `0x40`), where BlastEm
took one lag frame (`$FFC17A` held at `0x4959`) and the recompilation
advanced (`0x495A`), shifting all subsequent scripted inputs by one gameplay
frame. This continuous run is therefore functional and coverage evidence only,
not byte-for-byte `DUAL_PASS` verification.

## Audio parity against BlastEm

Post-M1 audio parity was verified on a 131.5-second demo: the pre-M1 timing
drift of +0.71 s (~43 frames) in steps is gone, leaving −0.031 s (−1.85
frames) over the demo with 0 steps; median pitch deviation is 0.00 Hz.
The remaining difference is 8 windows of 0.25 s between 95 and 120 s with
−3.0 to −4.6 dB relative above 5 kHz (likely PSG noise level, unchanged),
on top of a known constant −2.40 dB global gain difference. No code change
was made for this verification.

## Presentation enhancements (M5)

M5 improves presentation only and does not change game logic. `T-M5-0`
(`tests/test_m5_determinism.py`) verifies, in the real `GoldenAxeRecomp.exe`,
that `internal_scale=2`, CRT/composite `GENESIS_SCREEN`, widescreen 16:9 and
21:9 (`spawn_range=original`), HD packs 4:3 and 16:9, `presentation_rate=120`,
and all-on combinations produce RAM, VRAM and `--framelog` identical to the
default; a negative control (widescreen 16:9 with `spawn_range=expanded`)
diverged at frame 2784, showing the test detects leaks. `spawn_range=original`
is the default. Presentation interpolation supports 120/144 Hz via
`presentation_rate`. HD texture packs use the GAXP presentation-only overlay
format: 4:3 and widescreen 16:9/21:9 including the side margins, each proven
by A/B pixel counts with identical game state. Double-clicking
`build-release/Release/GoldenAxeRecomp.exe` opens directly (no launcher) in
Direct3D11; release zips still use the launcher for ROM selection. Tests:
`python tests/run_all.py` = 10/10 PASS (11/11 in CI with `--engine`); engine `ctest` = 152/152 PASS.

## Reporting bugs

Open an [issue](https://github.com/Covre81/golden-axe-recomp/issues) with:
the stage and what you were doing, what happened versus the original game, a
save state from just before it (F7) or a screenshot/video, your OS, keyboard
or controller, and the `build-info.json` that sits next to the exe.

## How it works

The project recompiles the game's 68000 code to C and uses the shared
[segagenesisrecomp](https://github.com/mstan/segagenesisrecomp) runtime for
graphics, audio, and execution. Code not yet covered by static recompilation
runs through the runtime's 68000 interpreter fallback; coverage reports help
bring more of those routines into the generated code.

Golden Axe's custom renderer reconstructs the wider scenery from the game's level
layouts and live graphics data. The launcher comes
from [recomp-ui](https://github.com/mstan/recomp-ui), and the shared
[rbengine](https://github.com/RetroPortingToolKit/rbengine) snapshot system supports rewind.

## License and acknowledgments

The port and framework use the
[PolyForm Noncommercial 1.0.0 license](LICENSE.md). Third-party components
retain their own licenses; release packages include `LICENSE` and
`THIRD-PARTY-LICENSES.md`.

This port builds on [Garland's Golden Axe port](https://github.com/01Garland01/GoldenAxeRecomp)
and his [engine branch](https://github.com/01Garland01/segagenesisrecomp/tree/goldenaxe)
of the Genesis recompilation framework. Thank you, Garland.

This project is unofficial and is not
affiliated with Sega.
