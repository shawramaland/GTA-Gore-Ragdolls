# Classic Ragdolls v0.85 source

For play, use the matching game folder in [Install](../Documentation/INSTALL.txt). Both plugins accept v0.64 through v0.78 settings and target the classic 32-bit Windows English 1.0 releases of Vice City and GTA III. See [gameplay and settings](docs/Gameplay.md) for options and mission checks.

## Blasts and torn-off pieces (v0.85)

Neither game was played for this version. Evidence, from a GTA III v0.84 log: 15 five-second reports contain 55 blast launches. In the 11 of them without a bullet hit (45 launches) there are 0 floor splashes and 0 wall hits, and 216 pours "from a second wound kept out". Vice City v0.84 shows the same in 3 reports with 10 launches.

- `src/TornBlood.h`: what one torn end does, from its movement alone. A trail while it flies, a splat when the fall stops, drips where it lies. Frame rate independent, tested at 25, 30, 60 and 144 FPS. Every piece has a pool account of its own (`pieceOwner`) with a smaller share (`pieceShare`).
- `src/game/TornBloodRuntime.inl`: `blastBlood` queues splashes from `Damage.inl`, `beginTornBlood` runs when a cut is committed, `tickTornBlood` every update.
- `LiquidDrops` holds 460 drops instead of 220, and `BodyLoss` 192 accounts instead of 64.
- `tests/TornBloodTest.cpp`.

## Separate heads, lost holes, slow start (v0.84)

Not run in the games. Evidence: the logs of v0.82 (GTA III) and v0.83 (Vice City), and `III_Anim.asi`.

- Skin and Bones (`III_Anim.asi`) replaces the call at 0x4D0484 in `CPed::Render` and draws head and hands from its model info (+0x48, +0x4C, +0x50; bones 9, 15, 12) after the skinned body. `separatePiece` in `Skeleton.inl` finds them, only while that call is replaced. In the log every head wound of these models was "pending" and every head cut "cancelled". On the 14 HD gang models, 5376 simulated headshots: 97 % on the head (before: half more than 12 cm away, on the shoulders).
- `handNeckToHead` (`CutSurface.cpp`): the body ends in a closed neck inside the head. Its top is given to the head so the cut makes a ring on both sides. All 14 models close with a wound in 48 poses each. While such a man is drawn, the shared head in the model info is hidden and always given back.
- `nearestVisibleSpot`, pass 3: the struck limb's nearest cloth at any distance. Before, hits noted 50 to 95 cm from the body found nothing (1 to 79 %).
- `enableHook`: hooks are switched on together (`MH_ApplyQueued`). Each single `MH_EnableHook` lists all threads of the system. The first update took 1430 and 1550 ms in the logs.
- Tests: `bullet_wound_test`, `cut_surface_test`. All tests also ran with address and undefined-behaviour checks.

## Shots follow the barrel (v0.83)

`src/GunLine.h`: `DrawnGuns` remembers the hand of everybody drawn in one of our poses for 90 ms, `GunLine::steer` turns the ray of an instant-hit weapon onto that barrel when it is more than 14 degrees off the game's aim. Range and scatter stay. The game's own source and target variables are written, so trail and impact follow. Test: `gun_line_test`.

## Coloured blood in GTA III (v0.82)

Not run in the games. Evidence: the player's description (right for a moment, then coloured pixels, GTA III only) and the renderer code in both executables.

- `gta3.exe` 0x5D7A5C: more than 0x2710 indices jump to `DrawIndexedPrimitiveUP` at 0x5D7B4B with 36-byte vertices (position, normal, colour, uv) while the vertex format is still 0x42 or 0x142, without the normal. The colour is read from the normal. `gta-vc.exe` allows 0xFFFF and sets format 0x152 first (0x67776C).
- `BloodSink` (v0.77) fills up to 3000 vertices, 13000 to 16000 indices. `inTriangleParts` (`TriangleParts.h`) cuts every such call; same vertices, same order.
- Test: `TrianglePartsTest.cpp` runs the real `BloodSink` against a stand-in with GTA III's limit.

## Holes that stay (v0.81)

Not run in the games. Evidence: the v0.80 log, 316 wounds attached and 40 "surface unavailable". Measured natively on 23 real Vice City models, 5060 shots at 12 animations, 303600 moments.

- `SurfaceBinding` puts a sample on 11 parts with the bone offsets of the moment of the shot. While running, the entry hole was under the cloth in 22 to 28 % of the moments. NPCs now use the palette path the player had (`WoundPalette`, `PlayerWoundSkin`), GTA III rigid men the frame tree. After: never more than 0.8 mm from the cloth, which is the lift.
- `BulletProjectionOptions::always`: the line of the bullet first, then the strict rules, two relaxed tiers and `nearestVisibleSpot`, all in one call. None of the 5060 shots lost. `BulletPatch::tier` tells how far it had to go, and `part` may be a neighbour.
- `BloodStream::skin`: streams follow the same triangles.
- Drawing a moving wound costs 0.015 ms instead of 0.011 ms. A body at rest is still cached.

## The edge of the map (v0.80)

Crash at 0x4D62B0 (`FindObjectsInRange`), sector list 0x7D20C0 = column 74, row 80 of an 80 x 80 grid. The game clamps to the count instead of the last index, in both games and in `TestSphereAgainstWorld` as well. `MapBounds.h` holds the limits, `onMap` guards every call, `LostBody` releases bodies that fall for 4 s without a floor, go below -100 m or leave the map.

## Falls, push and stuck bodies (v0.79)

Not run in the games. Measured natively on the real Vice City collision map.

- `livingFall`: a living stagger may be drawn to fail; its strength fades after 0.5 to 1.5 s. `downPush`: `drivenDown` gives a crouching or falling body speed along the shot, capped.
- `freeTrappedLimbs`: a limb with a wall or ledge between it and its parent stops colliding with scenery until it is back. Starting at a wall: 102 of 200 bodies ended with a limb through it, now 2.
- `restTime`: a body that is still is at rest, whatever height its chest has.
- `clearGetUpSpot`: the game's `SetGetUp` starts no animation while a vehicle overlaps the ped. The plugin looks for free floor within 2.2 m first, without crossing a wall.
- The native get-up timer of NPCs is held while the ragdoll still moves, for at most 5 s. Tommy has a limit of 9 s.

## Alignment crash and memory questions (v0.78)

Not run in the games. Evidence: the v0.77 Vice City log. It ends with an access violation at module +0x3A90, a `shufps` with a memory operand at an address 8 past a multiple of 16.

- v0.77 turned SSE on. Bullet marks its vectors as 16-aligned, GCC takes 16 for `operator new` on this target, and the 32-bit Windows heap gives 8. `src/Unaligned.h` removes the 16 from every type, `-faligned-new=8` corrects the rest. `tools/check_alignment.py` lists every instruction that needs 16 through a pointer: 68 in v0.77, and in v0.78 only loops over static arrays.
- The machine code of `translateReactionPose` from both builds was run on its own: v0.77 faults at offsets 4 and 8, v0.78 does not and gives the right numbers.
- `accessible` asked Windows (`VirtualQuery`) every time, about 5 microseconds each. `src/ReadableMemory.h` remembers an answer for one clock tick, at most 16 ms, and forgets it every update and whenever the game destroys a clump or geometry. The crash handler still asks directly.
- `inPicture` called `cameraPoint` for every fleck the projection refused, two questions each. The camera is now read once per frame. With that cost added to the benchmark, looking away from 3200 flecks takes 24 ms in v0.77 and 0.1 ms in v0.78.
- The reflection layer never drew in either game: `RwImageFindRasterFormat` returns a format without alpha for an opaque picture and `createBloodTexture` rejects it. It is switched off with `fluidReflections`, which saves about a quarter of the drawing and keeps the look.
- `log` keeps the file open. `FrameClock` reports frame times.

## Cost of blood in big fights (v0.77)

Not run in the games. Evidence: v0.76 logs with 12 to 18 ms per frame for ground blood and 6 to 16 ms for wounds at the peaks of gang wars.

- `src/game/BloodSink.inl` gathers triangles and submits up to 3000 vertices per call. Ground blood goes from about 980 to 57 calls in the benchmark scene (40 bodies, 340 tiles, 32-bit build), drawing from 12-15 ms to 3.4-3.9 ms, and the liquid step from about 3 ms to 0.9 ms. The benchmark does not include the graphics driver.
- `inPicture` skips tiles outside the screen. Tiles beyond 40 m do not flow.
- All stains of a body are one call, all tissue another. `woundDrawBusy` shortens detail distances while wounds are expensive.
- `paintFluidPictures` runs at load.
- Offline pictures of the same scenes from v0.76 and v0.77 differ by 0.02 of 255 on average.
- MinGW builds use SSE2 with a realigned stack.

## One pool, splashes and shoe prints (v0.76)

Not run in the games. Evidence: a v0.75 Vice City log with 3 wound pours against 431 stamps of the game's own corpse pool in the same five seconds, and the player's words.

- `bleedBody` in `FluidBloodRuntime.inl` keeps one account and one pool point per ped. The corpse stamp of `StoreStaticShadow` carries the ped in its id (ped + 0x11). It is used only for a body with no bleeding wound.
- `permanentShadowHook` tells the callers apart by return address, read from both retail executables: footsteps, the corpse stamp, drips and bullet stamps.
- `wetSoles` samples the liquid under every walking ped and sets the game's own bloody-shoe flag and step counter. The game then stamps each footfall, and `ShoePrint` draws it. A stamp from a ped that did not step in liquid is dropped.
- `splashFloor` throws drops from the hit point over one 2.8 x 2.2 m measured patch. `usablePatch` fixes a miscount of the patch squares that lost part of the v0.75 spray.
- `FluidBlood::step`: a varying film stays on the ground, and thin films move slowly. Sleeping tiles are rebuilt every 2.5 to 3.5 s instead of 0.7 s; the log showed about 8 ms per frame for that with 200 old tiles.
- Drops a few pixels wide use a six-vertex shape.

## Liquid ground blood (v0.75)

Not run in the games. The runtime was driven offline by a stand-in for the game, using the player's own map, model and collision files.

- `src/FluidBlood.*`: a thin film on 3 cm cells in 0.48 m tiles, at most 340 tiles. It follows the measured ground, spreads while it is thick, holds on rough dry ground, clots and dries. Drawn in three layers: stain, liquid, reflection. `FleckField` holds 1500 drops and `WallRun` the runs on walls.
- `src/game/FluidBloodRuntime.inl`: feeds it from wounds, falling drops, dragged bodies and spray. It also hooks `CShadows::AddPermanentShadow` and `StoreStaticShadow` and takes over calls that use the game's blood pool texture. If the first bytes do not match, the hook is skipped.
- Drawing moves each point along the line of sight by at least 13 mm, because the visible floor can lie a centimetre above the collision floor.
- `FluidBlood=0` keeps the v0.74 path. `tests/FluidBloodTest.cpp` covers volume, merging, slopes, drying and limits.

## Motion guard (v0.74, Vice City)

Not run in the game. Logs from v0.58 and v0.73 end in the same access violation at 005C2D01, in the water height lookup, with X and Y that are not numbers. `src/MotionGuard.h` checks position, speed, orientation and heading of every character and vehicle before each world update, and restores the last good state. `src/game/MotionGuardRuntime.inl` also answers "no water" for that one faulting instruction when its table index is out of range, then repairs at once. Heading offsets come from Plugin-SDK. `tests/MotionGuardTest.cpp` uses the exact invalid value from the log. The source of the value is unknown, so the guard logs its model, state and objective.

## Moving blood, knees and walls (v0.73)

Neither game was run for this version. Evidence: a Vice City v0.72 log with 42 last moments (12 cut short for a solver) and "pelvis dropped" as the commonest end of 96 dying staggers.

- `src/LiquidBlood.*`: `traceBloodStream` walks downhill over the skinned triangles from a wound, up to 34 points, and binds each point to the skin so the run follows the body. `buildBloodStream` draws a five-wide ribbon with a bead at the front, a damp edge that widens, and drying. `ArterialPulse` times the spurts. `LiquidDrops` holds up to 220 ballistic drops drawn as stretched billboards.
- `src/game/BulletWoundsRuntime.inl`: two runs per wound, a new trace once the body has turned more than 52 degrees, at most five runs per wound. Tissue detail is skipped past 17 m and runs past 38 m. NPCs only.
- `src/game/WorldBloodRuntime.inl`: a drop feeds the ground pool when it lands, not when it leaves.
- `src/Euphoria.cpp`: `startKneel`/`performKneel` and `senseWall`/`leanOnWall`. Library defaults are off, the plugins switch them on. They use a separate random stream: with the options off, 480 falls give exactly the v0.71 poses.
- `src/ClassicGame.cpp`: 16 solvers instead of 12.
- `tests/LiquidBloodTest.cpp`, `tests/KneelBraceTest.cpp`.

## Last moments (v0.72)

Neither game was run for this version. Evidence: v0.71 logs with 416 Vice City dying staggers (median 0.65 s, 62% two steps or fewer) and 85 waits for a solver.

- `src/Euphoria.cpp`, `updateLastMoments` and `performLastMoments`: a body killed by a bullet or a beating that has come down keeps a falling effort envelope for 2.5 to 7.5 s. It holds the wound, works its legs, heaves with its breath, may turn over (a speed-limited torque about the spine) or crawl (a planar push capped at a crawling pace; a declared cheat, since a capsule forearm cannot grip). Head shots, blasts, cars and severed limbs are excluded. A shot to the head ends it, a shot to the torso shortens it.
- The library default is off. The plugins switch it on through `DyingPercent`, `DyingCrawl` and `LongStaggers`. It has its own random stream: with the options off, 480 falls give exactly the v0.71 poses.
- `src/ClassicGame.cpp`: 12 solvers instead of 8. `src/game/SimulationUpdate.inl` keeps two free by letting the dying body with the least time left go limp first.
- `src/game/PedRender.inl`: an unusable skin pose is retried for 400 ms. The old "Ragdoll skipped ... skin palette" line also came from wound drawing and damage; it now says what was wrong and no longer claims a lost ragdoll.
- `src/BallisticWounds.h`: a fourth projection attempt accepts cloth shared with a neighbouring bone and aims from the middle of the limb. The effect on the real models is not measured yet.
- `tests/LastMomentsTest.cpp`: 480 deaths at 30, 60 and 144 FPS.

## Wounded fire, ground contact and recovery

The San Andreas Euphoria v0.2 readme and tuning notes provided behavioural references for interrupted aim, rolling on contact and joint continuity. These plugins use the project's own Bullet implementation and each game's native interfaces. They require no San Andreas files or GTA IV assets.

- `src/WoundedFire.h` checks aim, cadence, arm use and the original weapon. `src/game/WoundedFire.inl` snapshots the original target before damage, validates the current shooter, casts a visibility ray and calls the game's own weapon routine at most once per qualifying stagger. A successful native call triggers recoil. The plugin does not write ammo counts or assign targets.
- The English 1.0 layouts and method declarations were checked against [Plugin-SDK for GTA III](https://github.com/DK22Pac/plugin-sdk/tree/master/plugin_III/game_III) and [Plugin-SDK for Vice City](https://github.com/DK22Pac/plugin-sdk/tree/master/plugin_vc/game_vc). See `CWeapon.cpp`, `CWeapon.h` and `CPed.h`. Other executable layouts are unsupported.
- `src/Ragdoll.cpp` records an upward-facing hip or chest contact. `src/Euphoria.cpp` uses the actual slip at that point to limit the friction impulse and chooses the leading shoulder from tilt or lateral motion. Without ground contact, only the tuck can continue briefly. Ground changes also use the starting normal when reporting rise in the log.
- `src/LiveReaction.cpp` interpolates a recovering limb relative to its parent. It blends segment lengths separately from directions and retains the original endpoints. Missing or implausible joint data uses the previous blend.
- `tests/ImpactProfileTest.cpp` covers physical shot eligibility, interruption and landing behaviour at 30, 60 and 144 FPS. The preview uses a test target, a simulated accepted weapon event and a synthetic standing pose. In-game timing, hit registration and AI decisions still require the Windows games.

## Adaptive reactions in both games

The shared Bullet controller in `src/Euphoria.cpp` uses the current pose, velocity and support contacts. A gunshot can change the next foot placement, the support a knee can give and the time a hand starts reaching for a landing. This project implements its own behaviour controller. It does not include the NaturalMotion engine or game assets.

A living runner caught between ground contacts has up to 245 ms to plant a foot. The game must already have classified the target as grounded. No lift is applied while waiting. A failed attempt falls back to the existing fall controller. Each leg tracks its own injury timer through further hits. A change of direction or a leg hit can redirect a step before the last third of the swing. The change is limited to 19 cm scaled by the remaining fraction of the step. A trusted scenery mesh must support the revised destination. The landing reflex uses shoulder velocity and the existing arm ray.

`tests/LivingStaggerTest.cpp` exercises both lateral directions, repeat impacts, leg response, landing and the switch back to v0.69 behaviour. The native solver tests cannot establish mission compatibility, visuals or frame rate in the Windows games.

## Floor contact and growth

Both games share this update. `src/game/WorldBloodRuntime.inl` uses the existing floor trace to decide whether a drop has enough clearance to be drawn in the air. The floor still receives the deposit. An impact that has already emitted spray can project a decal without emitting again. The game’s own particle simulation remains independent.

`src/BloodFlow.cpp` splits a finite deposit between at most two wet areas on the same collision mesh. A nearby wound can start the second area at its landing point. Repeated deposits at one location feed a short channel biased downhill. Both areas use the same texture batch and a combined volume cap. There are no new collision rays or per-frame texture uploads.

`src/BloodArt.cpp` reduces the full-size stock pool to a diffuse contact shadow for the liquid preset. Mod pools supply the outline. If a wound has no valid floor, only the contact shadow may appear.

## GTA III blood artwork

Mode 1 uses private replacements. See [GTA III settings](docs/Gameplay.md) for the fallback and log messages.

- `src/game/PrivateBloodIII.inl` checks the three stock blood references documented in Plugin-SDK's [CShadows.cpp](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_III/game_III/CShadows.cpp) and [CParticle.cpp](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_III/game_III/CParticle.cpp). The update tick validates names and cached raster references once per second. It builds up to three private 64 px textures per world.
- `src/PrivateBlood.h` matches texture raster requests. Only a matching bind on the game thread receives a private raster. Other states pass through. The adapter keeps stock placement, movement, size and lifetime. Renderers that bypass the state setter may still show stock art.
- On restart the mod suspends substitutions, unbinds its own active raster and releases private textures before native graphics cleanup. The game owns all original textures. The legacy in-place upload and particle styling path remains opt-in for III.

## Sustained bleeding

Each shot has a lifetime and a small timing offset. `BleedRatePercent` defaults to 50 on both games. The default limits gunshot and cut drips together to one every 400 ms per body. Expired or suppressed drops cannot build up. A tracked corpse hit uses its attached wound clock. A fragment or untracked hit gets its own short fallback clock. Neither restarts a cut. Impact intensity, wall impacts and ragdoll physics keep their existing settings.

## Player wound tracking and GTA III compatibility

Vice City keeps the three source vertex indices and interpolation weights for each player wound sample. The compact mesh in `src/PlayerWoundSkin.cpp` stores only the referenced skin weights and bone-local coordinates. Both wound layers and the drip origin follow the live palette. Invalid bones suppress a stale mark until a valid pose returns. The NPC path keeps the existing physical part bindings.

GTA III waits for the first world mark or fragment before requesting the additional scene pass. Private stock blood art uses the existing game draws. Standalone tests cover texture selection, fallback, alpha, timing, skinning and graphics policy. Native rendering still needs in-game verification.

## Liquid blood

The new wet materials are enabled by default in both plugins. An existing INI works unchanged. Use the [Gore] section to select the look. See [gameplay and settings](docs/Gameplay.md).

- `src/BloodFlow.cpp` controls the deposit volume, slope alignment, wall run length and drying tint. It animates the existing 5 by 5 projected grid and preserves the collision mask.
- `src/BloodArt.cpp` decodes the precomputed textures. This version keeps both palettes so players can switch back. Fine reflections are baked into the artwork.
- `src/BallisticWounds.cpp` controls the wet stain and the uneven lengths of wound drips. NPCs retain the existing attachment path.
- `src/game/WorldBloodRuntime.inl` uses the existing batch and surface limits. The number of private 256 px textures can increase from ten to thirteen, loaded on demand. This can add about 0.75 MiB of pixel data at 32 bits per pixel.

## Code map

- `src/ClassicGame.cpp` connects the Windows hooks and orders each frame. Its private `src/game/*.inl` files compile together. Start with `FrameInput.inl`, `PedRecovery.inl` and `SimulationUpdate.inl` to follow a frame.
- `src/RagdollPool.h` handles solver slots and the transition to recovery. It saves the current pose before releasing a slot. `src/RecoveryTiming.h` supplies the blend time.
- `src/Ragdoll.cpp`, `src/Euphoria.cpp` and `src/LiveReaction.cpp` handle the Bullet simulation and reactions. [Design notes](docs/EUPHORIA_RESEARCH.md) include historical experiments.
- `src/WorldBlood.h` supplies the surface probe limit to both the runtime and its log. Both games retain the 56-probe limit.
- `tests/` contains the standalone checks and a shared standing pose. `tools/` contains benchmarks, preview scripts and artwork packers.

## Build the plugins

Use CMake 3.20 or later, C++17, Bullet Physics 3.25 and MinHook 1.3.4. Run from this directory and adjust the paths to both checkouts. With a Visual Studio generator, select Win32.

```sh
cmake -S . -B build-win -A Win32 -DBULLET_ROOT=C:/deps/bullet3-3.25 -DMINHOOK_ROOT=C:/deps/minhook-1.3.4
cmake --build build-win --config Release
```

Both plugins use embedded textures. Rebuilding leaves the supplied install files alone. Keep only one ASI loaded for each game. See `licenses/` for third-party terms.

## Standalone checks on Linux

```sh
cmake -S . -B build-native -DCMAKE_BUILD_TYPE=Release -DBULLET_ROOT=/path/to/bullet3-3.25
cmake --build build-native -j4
ctest --test-dir build-native --output-on-failure
```

Optional benchmarks build with `cmake --build build-native --target bench_distant death_cost_bench`. The 40 checks cover standalone behavior. Native hooks, visuals, mission frame rates and the reported Vice City exit crash still need in-game verification.

## Artwork and preview

The standard build uses the checked-in `src/LiquidData.inl` table. Run the following from Source on Linux to regenerate the thirteen world materials and four native frames from their procedural definitions, rebuild, then preview the changes.

```sh
c++ -std=c++17 -O2 -Isrc tools/bake_liquid.cpp -o build-native/bake_liquid
build-native/bake_liquid src/LiquidData.inl
cmake --build build-native --target blood_preview
build-native/blood_preview | ffmpeg -f rawvideo -pixel_format rgb24 -video_size 1280x640 -framerate 24 -i - -pix_fmt yuv420p preview.mp4
```

Add `--ground` after `build-native/blood_preview` for a GTA III floor comparison using the v0.68 and v0.69 materials. The same three simulated wounds feed both panels. The stock layer uses an illustrative 0.9 m quad with a shared fade. Actual stock placement and timing come from the game.

Add `--bleed` after `build-native/blood_preview` to compare the v0.66 and v0.67 timing on one surface for 20 seconds. Three shots use the same positions and impact art. The program writes deposit times in milliseconds to stderr and raw frames to stdout. The default preview compares the two material styles with identical deposits.

The preview uses an offline camera and concrete backdrop. It does not reproduce in-game lighting, native particles or actual frame rates.

For edited **classic** blood decals (`LiquidBlood=0`), install Pillow, NumPy and SciPy, edit the ten PNGs in `assets/blood-refined/`, then run `python3 tools/pack_blood_decals_from_pngs.py`. For the wound atlas use `python3 tools/pack_wound_atlas.py`. Rebuild the plugins after packing.

The separate `refine_blood_materials.py` generator recreates the refined artwork from `tools/BloodDecalData-v063-original.inl`. Running it overwrites edited decal PNGs. Save any edits first. The generated `src/*Data.inl` tables are required for compilation.
