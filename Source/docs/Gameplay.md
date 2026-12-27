# Classic Ragdolls v0.73 gameplay and settings

## What to watch in v0.73

**Moving blood.** Shoot an NPC in light clothes and stay close. Within a second or two a run should leave the wound and move down the shirt. Look for drops from the hand or hem, and for a new run once the body lies down. `BloodAmountPercent` under `[Gore]` sets the amount. The log line `Moving blood 5s` counts runs, spurts and drops.

**Knees and walls.** Some dying NPCs sink to their knees, stay there for a second or two and then tip over. Near a wall, a staggering body may put a hand on it and leave a smear. The log says `Dropped to the knees` and `Caught itself on a wall`. Switch them off with `DropToKnees=0` and `BraceOnWalls=0` under `[Euphoria]`.

## What to watch in v0.71

With the game closed, copy only the matching ASI for an upgrade. All three new keys default to 1 in `[Euphoria]`. Restart after changing the INI.

**Wounded fire.** In free roam, an NPC who was already targeting the player and survives a hit from the player can attempt one shot during a physical stagger or after landing on their back. Look for the initial flinch, the weapon arm rising, then a short recoil if the game accepts the shot. The arms must steady for at least 75 ms after the initial delay. The opportunity expires 2.7 seconds after the stagger starts. It requires the original weapon, ammunition, a clear line to the player and a suitable pose. A gun-arm wound disables the attempt. A two-handed weapon also needs the other arm. A new shot from the game's AI can cancel the attempt. Scoped weapons and launchers are excluded.

The log records `Wounded NPC fired during a stagger` or `Wounded NPC fired from the ground` only when the native firing routine returns success. That does not guarantee a hit. A rejected native call is logged separately. No attempt is made for the player, mission sequences or protected actors. Use `WoundedFire=0` to keep the v0.70 aim-only behaviour.

**Landings.** A fast, living body thrown by an impact or a player stunt can tuck and roll over one shoulder. Surface contact determines when rolling starts. On a hard landing, look for `Momentum roll started at torso contact`. The controller does not change the conditions for starting a vehicle stunt. GTA III keeps its native vehicle exit handling.

**Getting up.** Look at the knees and elbows when a fallen NPC turns back into the game's animation. Each joint now follows its parent through the turn. The game's own animation still decides the final pose. All three settings can be disabled independently for comparison with v0.70.

## Adaptive reactions from v0.70

- A side hit can send the outside foot out first. A healthy pedestrian may recover and return to the game’s animation. A running pedestrian may take a single step and still go down.
- A loaded knee gives more than a lifted one. A hit to the other leg or torso does not restart the first leg’s injury timer. The hands can react to the latest hit while the original leg remains weak.
- An early second hit can redirect the moving foot once. During a fall, the shoulder moving fastest toward the ground can start bracing sooner. A backward fall still favours protecting the head.

Existing INIs enable these changes automatically when physical stagger is enabled. To disable the v0.70 changes independently, add `AdaptiveReactions=0` under `[Euphoria]` and restart. Leave the other settings unchanged. Switch back with `AdaptiveReactions=1`.

The startup line `Adaptive shot reactions enabled` confirms the setting. In a completed stagger, `redirects` counts revised steps. The `running contact` field describes only the special mid-stride start. It shows `caught` for a foot plant, `missed` when support never arrived and `n/a` for ordinary starts. A plant does not guarantee recovery. Poses that start too low, tilted or high above the floor may still go straight into a fall.

## Ground blood in both games

The default liquid preset softens the repeated death sprite into a small contact shadow. Drops within 45 cm of the floor and drops from settled bodies feed the ground without mod particles. Moving bodies still leave smears. A first airborne drop leaves a fleck until the source stays in place. A fresh impact still throws spray and can leave a wall mark.

Nearby deposits can create a second irregular edge that grows from the landing point. The pool keeps its position when the body moves. The floor slope influences the direction of growth. Both wet areas share the same volume limit and darken independently.

Keep `GrowingBloodPools=1`, `LiquidBlood=1` and `NativeBloodTextures=1` for this appearance. Third-party particles and native game effects outside the recognized texture paths can still be visible. A missing floor or disabled slow bleeding can leave only a contact shadow.

## GTA III graphics modes

Use `GTAIIIGraphicsMode` under `[Gore]` in GTAIIIRagdoll.ini. Restart after changing it. Older INIs default to 1.

| Value | Behavior |
| --- | --- |
| 1 | Default. Draw recognized stock blood with private art and leave the original textures intact. |
| 2 | Diagnostic. Keep ragdolls and turn off the mod’s gore, wound and blood rendering. |
| 0 | Opt into the older shared texture and particle styling options. Avoid this setting when troubleshooting a crash. |

Mode 1 uses `NativeBloodTextures=1` by default. This applies to existing v0.67 settings. The stock pool layer becomes a contact shadow with the default liquid preset. Stock placement, particle size and lifetime still come from the game. `NativeBloodParticles` only applies to mode 0 in GTA III.

Set `NativeBloodTextures=0` in mode 1 to keep original stock art alongside the mod effects. Restart after editing. The game’s own blood may still appear in diagnostic mode.

In a fresh log, check `GTA III blood art ready` for pool, spray and drop availability. After a hit, check for `private art bound` for each effect the game actually drew. A match alone does not confirm a draw. Unknown textures, failed uploads and drawing paths that skip the RenderWare state setter keep stock art.

The mod defers its additional scene pass until a blood mark or detached part needs it.

## Vice City player hits

With player wounds enabled, a verified collision can guide placement along the incoming shot line. A nearby facing triangle in the same body region is the fallback. The log records how the hit was placed. A correction in centimetres describes the distance from the original collision to the selected surface. The actual drawing offset is much smaller.

## Blood settings

In the [Gore] section of either game’s INI, the following defaults apply even when the lines are absent.

```ini
LiquidBlood=1
BloodDrySeconds=75
BleedRatePercent=50
```

- `BleedRatePercent` sets the rate of sustained drips for the player and NPCs. Try 35 for lighter bleeding or 70 for heavier bleeding. The range is 0 to 100. Zero disables sustained drips from gunshots and cuts. At 100 an individual wound uses the earlier rate, and the shared limit still applies.
- At 50, one visible bullet wound typically releases 9 or 10 drops during the default 18 seconds. Wounds and cuts share a limit of one drop every 400 ms on each body. More hits still leave marks and produce fresh spray.
- `SlowBleeding=0` stops ongoing gunshot drips. `WoundBleedSeconds` controls tracked gunshot duration. `BleedSeconds` controls cuts and fallback drips. `HitSprayPercent` affects the immediate burst independently. Restart after editing.
- Wet blood starts red and darkens over time. Six uneven pool shapes grow as drips arrive. Sloped ground favours the downhill side. A nearby upright wall can catch a spray with streaks that lengthen over a few seconds.
- `BloodDrySeconds` controls the base drying time for pools from 10 to 300 seconds. A fresh deposit refreshes the wet look. Fine spray dries faster. `BloodDecalSeconds` still controls when a world mark disappears.
- Keep `Blood`, `GrowingBloodPools` and `WallSplatter` enabled for all surface effects. Native textures, native particles, player wounds and slow bleeding keep their separate switches. Set `LiquidBlood=0` to compare the older appearance and restart after editing.
- Some models can still fail the wound surface check. The mod keeps bleeding active in that case and skips the unattached patch.

## Other features

- A car can catch a pedestrian at the legs and let the torso pass over the hood. The collision profile has a low front deck, sloping glass, a narrower roof and a raised underside. Dimensions come from the vehicle's collision bounds. A tall van, bike or bus keeps a simpler box. Modified models with unusual proportions can still be misclassified. The game controls the vehicle.
- A grounded pedestrian carries their walking or running speed into a gunshot reaction. A confirmed hit near the reported bone can guide the flinch and wound reach. When a fatal stagger loses support, one knee can buckle ahead of the other. A hand already holding the wound can stay there briefly before bracing. Headshots and severing hits keep their immediate responses.
- An armed NPC who was aiming or attacking when hit can flinch, then raise a sidearm or bring both hands back to a long gun. A conscious survivor on their back may also try to aim once the slide slows. The pose follows the earlier line of aim. With WoundedFire enabled, a steady arm can trigger a native shot under the conditions above. A gun-arm injury, death or losing the weapon stops the pose.
- The merged blood refinement is compiled into both plugins. Look for darker, irregular flowing pools, directional spatters, wall runs and separate drops and smears. Ground pools still need drips and a suitable collision surface. Existing player wound and mission controls remain in place.
- Recovery logging now reads the ankle and height measurements before releasing the physics object.

## Settings

Restart after editing. In `[Euphoria]`, the four v0.64 switches default to 1. Set an individual switch to 0 to isolate its effect.

| Switch | Effect |
| --- | --- |
| ShapedCars | Use the passenger car collision profile where the dimensions fit. |
| PreShotMomentum | Use velocity sampled before native damage on grounded hits. |
| AdaptiveReactions | Adjust footing, knee loading, arm balance and bracing during physical shot reactions. |
| StagedCollapse | Use confirmed bullet contact when available, staggered knee release and a brief wound hold during collapse. |
| WoundedAim | Permit the armed survivor pose. This uses living physical stagger on eligible NPCs. |
| WoundedFire | Permit one native shot attempt in free roam. Requires WoundedAim. |
| MomentumRoll | Use measured landing contact and speed to carry a fast fall into a roll. |
| JointRecovery | Blend get-up poses joint by joint. |

The master behaviour switch must be enabled for the new reactions. Living stagger also needs `PhysicalStagger=1` and `LivingStagger=1`. The mod leaves protected actors under native mission control. Unsupported models, scripted animation changes and an occupied solver pool can still show the game's own animation. The player keeps native aiming and respawn. Vice City retains its earlier vehicle ejection feature. GTA III keeps native seat handling.

```ini
[Performance]
Adaptive=1
BudgetMs=8
LowProfile=0
```

The budget is a soft target for measured plugin update and draw time. Some of the draw time includes native rendering. After two consecutive frames above the target, the plugin reduces work for slow, distant bodies on static ground. Thirty frames below 70% of the target restore full detail. The target accepts 2 to 25 milliseconds. Set `LowProfile=1` for continuous savings or both switches to 0 to disable the adaptive adjustments. The fixed physics clock remains 120 Hz.

The player, living NPCs, new impacts, airborne bodies, nearby vehicles and the two closest simulated bodies keep full solver detail. Distant eligible bodies beyond six metres can use 18 solver iterations instead of 32 and release their slot after 350 ms of confirmed stillness instead of 800 ms. The final pose stays visible. Idle checks for approaching vehicles are spread across frames, with pending projectile hits taking priority. The cap is sixteen live simulations and 256 tracked poses. A busy scene can still delay new simulations.

## First in-game checks

1. Try a moving car in an open street. Check the hood contact and the release when the car drives off. Look for `Vehicle profile active` in the log.
2. Compare a running pedestrian, an NPC already aiming a pistol and an NPC holding a rifle. Look for `armed NPC resumed its aim pose`. Watch the hand and knee timing through recovery and a fatal follow-up.
3. Replay the crowded mission and check the original objectives, escort movement, death animations, blood against walls and frame pacing. Look for `Adaptive budget` and `Performance peaks`. Try the same scene with `LowProfile=1` if necessary.
4. Confirm the player can recover and respawn. Check restart and exit. Keep the fresh log if the game crashes or uses an unexpected animation.

F10 clears current bodies and marks. The J, F7, F9 and Shift+J debug tests may kill a nearby NPC. Use ordinary gameplay for mission tests.
