# Euphoria research and the Vice City v0.22 upgrade

Research date: 7 November 2026. This report separates documented behaviour, engineering inference, and code actually delivered in this archive.

## The central finding

The useful target is a character attempting to solve a movement problem: stay balanced, move a foot, protect itself, or recover after falling. A limp body with altered damping cannot provide that decision-making. NaturalMotion's founder describes runtime body simulation, motor control and adaptive behaviours informed by the environment. That is the conceptual basis for the project, rather than a claim that this plugin contains NaturalMotion's implementation. [1]

The GTA IV developer Q&A is particularly relevant to the requested gunshot reactions. Its translated interview describes location-dependent responses: knee hits can impair a leg and cause stumbling, while a sufficiently strong character may remain standing, hold a wound and fire back. Thus, making every hit produce the same immediate fall would lose part of the reference behaviour. This is a game-behaviour reference, not a claim about real injuries. [2]

## What was checked

| Primary material | What it supports | Use in this project |
| --- | --- | --- |
| NaturalMotion founder interview [1] | Adaptive body/motor-control behaviour rather than only passive ragdolls | Behaviour goals and a feedback loop |
| GTA IV developer Q&A, preserved in Italian translation [2] | Wound-dependent balance, purposeful reactions, and substantial engine integration | Different responses for body and leg hits |
| Pratt et al., capture-point research [3] | A simplified way to reason about when/where a recovery step is needed | Predictive step placement and reach checks |
| Coros et al., generalized walking control [4] | Combining target tracking, balance, foot placement and gravity/velocity compensation | Architecture reference; not a full implementation of the paper |
| Tan, Liu and Turk, stable PD control [5] | Why strong spring-like tracking can become unstable, and how next-step-aware control helps | Next-stage motor-control work; SPD is not implemented in v0.22 |
| MrRealistic's October active-ragdoll update [6] | The creator explicitly identifies an active-ragdoll system inspired by GTA IV | Behavioural comparison, not access to Jolt Ragdoll's source |
| Jolt's own samples/API [7] | Powered ragdolls can follow pose targets through motors | Confirms that a backend supplies control tools; the mod still needs behaviour logic |
| Lucasfilm integration patent [8] | A documented example of connecting detailed render skeletons to simplified motion-synthesis skeletons | Integration reference, not evidence of Rockstar's exact architecture |

Jolt's motor-driven animation samples show mechanisms for moving a physical ragdoll toward a target. MrRealistic's update describes an additional active-ragdoll system. My engineering conclusion is that changing our Bullet backend to Jolt alone would not supply the missing balance and reaction logic. Our current plugin continues to use Bullet. [6][7]

The exact YouTube video supplied in the chat, `BCLe0xNKBak`, is linked from MrRealistic's October post. Its playback was unavailable here. I checked the creator's public description; I have not performed a frame-by-frame video analysis or inspected the mod's original source. The supplied ASI is compiled code and is not being presented as recovered source. [6]

## What can and cannot be established about RDR2

Rockstar's official newswire links the Phil Hooker interview concerning RDR2 physics and AI. The complete VG247 article was blocked during this research, so I am not treating second-hand summaries as a specification for its controllers. Exact RDR2 joint gains, behaviour priorities, contact rules, and injury thresholds have not been verified. The announced Rockstar locomotion presentation is also not proof of a particular Euphoria implementation. [9]

This matters to the goal: a recognizable GTA IV/RDR2-like reaction is a reasonable visual reference, but this work cannot promise their exact middleware or tuning from screenshots and a compiled mod alone.

## Audit of our existing implementation

The following findings come from this project's own code, not from assumptions about Euphoria:

| Area | v0.21 behaviour | Consequence |
| --- | --- | --- |
| Living balance prediction | Root/hip position plus a fixed 0.235-second velocity look-ahead | Little adaptation to different body poses or heights |
| Foot support | Distance from the line between two ankle anchors | A swinging foot could still count as support; actual sole area was absent |
| Step planning | At most two steps per push | Recovery could end because of a counter rather than available support |
| Injury | Run interruption and a lower failure-speed threshold for leg shots | Limited differentiation between the supporting and stepping leg |
| Upper-body response | Time-shaped lean, arm reach and catch compression | Motion could look like a repeated overlay rather than a balance response |
| Physical falls | Eleven physical body parts; initial muscle/bracing effort, then passive simulation | Useful falls, but not continuous whole-body physical locomotion |
| Rendering/lifecycle | Separate skin/rigid model paths and retained corpse poses from v0.21 | Necessary plumbing that the new controller must preserve |

## Implemented in v0.22

The new controller is enabled for **Vice City living NPC reactions**. GTA III retains its previous balance controller. Fatal-hit and player-death handling continue through the existing physical fall path.

### Body-state estimate

The mass-centre estimate uses the same eleven masses and approximate segment centres as our physical body. It therefore accounts for an arm moving away from the body instead of assuming the entity root is the mass centre. Consecutive rendered reaction poses estimate bounded motion relative to the root. Invalid samples, long sample gaps and large root jumps are rejected or clear that velocity estimate.

This is a kinematic estimate informed by the rendered pose. It is not a sensor measuring actual foot forces or a complete musculoskeletal model.

### Predictive support and stepping

The simplified balance prediction uses the linear inverted-pendulum capture point:

\[
\xi = c + v\sqrt{h/g}
\]

Here, `c` is the horizontal mass-centre estimate, `v` is the bounded effective disturbance velocity, and `h` is body height above the sampled floor. This model motivates a useful question: can the current feet, or a reachable next foot placement, provide support near the predicted stopping point? It is an approximation from robotics research, not a verified reconstruction of Euphoria's algorithm. [3]

The implementation now:

- Builds a convex support region from approximate shoe rectangles.
- Removes the swinging foot from support after toe-off.
- Chooses a stepping foot using push direction, current gait phase, estimated weight distribution, and temporary leg capacity.
- Limits stride and lift, keeps the legs from crossing, and preserves the existing native floor/path checks.
- Estimates whether the planned landing would recover enough support.
- Allows up to four recovery steps per disturbance, with a time limit, instead of always stopping at two.
- Requests a physical fall when recovery remains out of reach or a necessary catch is blocked.

The effective disturbance velocity still includes the project's calibrated push model. This is not an exact simulation of applied human contact forces. The floor checks constrain where a step can go; they do not reproduce arbitrary terrain locomotion.

### Injury and upper-body behaviour

A nonfatal leg shot temporarily reduces that leg's support/stepping capacity. The controller preferentially keeps the healthier leg supporting the body while trying to reposition the injured leg. Repeated impacts accumulate momentum and strain through the existing hit system. The response is temporary and does not implement persistent limping after the reaction ends.

During single-foot support, the pelvis shifts toward the stance foot. Greater balance error increases the free arm's counterbalance reach. Successful recovery blends the legs back to native locomotion, including idle. Stronger impacts can still defeat recovery; the controller transfers its latest pose, foot positions and measured limb motion into the existing physical fall.

These are deliberately bounded controls. Shotgun recoil remains a cinematic tuning choice, not a statement about real projectile knockback.

```mermaid
flowchart TD
    A["Hit or shoulder contact"] --> B["Estimate mass, motion and support"]
    B --> C["Try a reachable catch step"]
    C -->|"Support recovered"| D["Blend to native gait"]
    C -->|"Catch fails"| E["Physical fall with carried motion"]
    E -->|"Alive"| F["Native get-up blend"]
    E -->|"Dead"| G["Retained corpse pose"]
```

## What this still lacks

This remains a hybrid system: living catch poses use procedural IK and controlled root movement; full body physics takes over for the fall. It is **not yet a continuously simulated, motor-driven walking human**. In particular:

- Support contacts come from the planned step phase and sampled floor, not measured sole contact forces.
- There is no full centroidal angular-momentum controller, joint-level muscle model, or learned gait policy.
- Guarding a wound and bracing are still limited behaviours; there is no general wall grab, ledge grasp, stair-roll planner, or adaptive ground struggle.
- Getting up still depends on the native game animation and its existing blend.
- Health, weapon inventory, AI objectives and respawn remain game-controlled.
- A dead character does not receive an artificial surviving balance phase.

The next substantial step should be torque-limited torso/hip tracking with parent/child reaction torques and contact-aware motor targets. The stable-PD paper is useful because increasing stiffness without considering integration and velocity can destabilize tracking. Implementing its articulated-body formulation would require more than multiplying the existing torque gains. [5]

After that, the priorities are measured foot contacts, fall-direction-aware hand bracing, and prone/supine get-up matching. Those should be validated as separate controllers, rather than added as stronger forces to every hit. Coros et al. is a useful reference for how multiple control components reinforce one another, while also explicitly limiting the range of motions their method handles. [4]

## Other research lead

The public Delirium Physics repository describes itself as a reverse-engineered GTA IV Euphoria port and says its SDK requires each user's own GTA IV data. That is the project's claim, not independently verified fidelity. It is not a drop-in Vice City integration, and no code, tuning tables or game assets from it have been incorporated here. Our build remains an independent Bullet-based prototype. [10]

## Validation and in-game check

The standalone tests cover capture-point arithmetic; one/two-foot support geometry; translated and rotated characters; mass-centre behaviour; invalid observations; push strength; moving native gait; injury-biased stepping; blocked catches; repeated hits; foot clearance; bone-length preservation; and the transition to physical falling at multiple frame rates. Existing physics, palette, and corpse-lifecycle tests are also run. Final measured results are summarized in the README.

The Windows plugins are cross-compiled here. There is no GTA runtime in this environment, so actual Vice City animation blending, mod-pack interactions, foot-floor appearance, weapon alignment and perceived motion quality remain unverified.

Test **living** NPCs by brushing into them, running into them, sprinting into them, and comparing nonfatal body and leg shots. Try repeated pushes before recovery completes and a catch near a wall. **J is a fatal test** and bypasses the new living recovery phase. A short clip showing the approach, contact and complete recovery/fall is more useful than a single final pose. Near a foot-plant boundary, small timing differences can change whether a catch succeeds; the prototype does not promise identical step counts or outcomes at every frame rate. The new log should include `Predictive balance started`.

## Sources

1. [NaturalMotion founder interview, PSU, 2006](https://www.psu.com/news/psu-interviews-naturalmotion/).
2. [GTA IV physics Q&A, GTA-Series, translated from 1UP, 2008](https://www.gta-series.com/it/gta-4/articolo-1up2.html). Treat the surviving translation as an interview record, not as access to source code.
3. [Pratt, Carff, Drakunov and Goswami, Capture Point: A Step toward Humanoid Push Recovery, 2006](https://www.cs.cmu.edu/~cga/legs/Pratt_Goswami_Humanoids2006.pdf).
4. [Coros, Beaudoin and van de Panne, Generalized Biped Walking Control, SIGGRAPH 2010](https://www.cs.ubc.ca/~van/papers/2010-TOG-gbwc/paper.pdf).
5. [Tan, Liu and Turk, Stable Proportional-Derivative Controllers, 2011](https://sites.cc.gatech.edu/people/home/turk/my_papers/stable_pd.pdf).
6. [MrRealistic, GTA Trilogy Jolt Physics, October 26 update](https://www.patreon.com/MrRealistic/posts/gta-trilogy-jolt-173433395?l=fr-FR).
7. [Jolt's official samples](https://github.com/jrouwe/JoltPhysics/blob/master/Docs/Samples.md) and [ragdoll API](https://jrouwe.github.io/JoltPhysics/class_ragdoll.html).
8. [Steven B. Dykes / Lucasfilm, Integrating a motion synthesis system into a video game system, US8665277B1](https://patents.google.com/patent/US8665277B1/en). Used as technical context, without drawing legal conclusions.
9. [Rockstar's official link to the RDR2 VG247 interview](https://www.rockstargames.com/de/newswire/article/9k1248838o7545/Red-Dead-Redemption-2-VG247-Interview).
10. [Delirium Physics README](https://github.com/PVCPC/delirium-physics). Requirements and fidelity statements are those of its authors.

Additional historical context: [Torsten Reil's official TED talk page](https://www.ted.com/talks/torsten_reil_animate_characters_by_evolving_them?view=transcript). The full talk/transcript was not available from the retrieved page; it is not being used to infer game-specific internals.


## v0.35 response and handoff audit

The v0.34 fatal-shot path fell after three planted steps or a fixed 1.04-second window, while its hips, chest and head largely shared one rotation. Version 0.35 adds persistent, damped world-space rotation states for those regions. Render callbacks only read state; the existing substepped controller advances it. An initial local impulse, decaying contraction drive, stance transfer, temporary leg capacity and diminishing fatal support control the pose. Catch stride and lift reduce with support. Support loss and hip dip drive handoff, with a 1.6-second safety deadline. This remains authored game behaviour, not a physiological model of pain, injury or projectile force.

The physical constructor also treated each captured knee/elbow bend as zero and imposed its old limits around that pose. Version 0.35 offsets hinge limits and motor targets by the measured capture flexion. Forearm collision segments use valid captured hand tips. In the repeated-hit regression fixture the old limits left a body perched upright for four seconds; the corrected construction permits a completed fall while preserving the initial displayed pose. This does not implement full neutral-frame anatomical constraints for every joint.

Twelve standalone suites pass, including articulated body/leg/arm, repeated and armed reactions, side/back directions, render reentry, planted contacts, segment-length preservation, frame-rate comparisons, physical handoffs, and the existing player/gore/render checks. Synthetic skeletal previews were inspected. Neither game ran here. Visual equivalence to GTA IV remains unverified, and continuous motor-driven physical locomotion is still absent.


## v0.36 severing-impact audit

An ordinary gunshot applied most of its impulse to the struck physical part. A simultaneous cut removed the connecting joint before the next solver step, so that impulse could leave with the branch without reaching the torso. A prior stagger could also mark the handoff as already having consumed the hit. Version 0.36 tags newly committed initial cuts and applies one shared directional impulse to hips, chest and the struck branch before disconnecting it, even with an inherited fall pose. The branch share follows its component masses. The old initial shotgun velocity boost is excluded for this path to avoid adding it on top of the shared impulse.

New fatal cuts can also push an already active living ragdoll. Deferred corpse hits restore old detached islands first, apply the new hit, and then remove the new joint. Repeated commits do not replay impulses, waking old cuts does not mark them as fresh, and a detached piece receives local hit motion without sending a push into its former torso. Existing particle and per-body corpse-hit rate limits remain in place. Total impulse and speed remain bounded. This is cinematic game tuning rather than measured projectile/human dynamics.

Thirteen standalone suites pass. The severing-impact suite covers initial and inherited-pose cuts, existing physical falls, isolated debris, pending hits, duplicate cut commits, nine hit regions, four shot directions and ordinary/shotgun response at 30/60/144 FPS. Neither game ran here.


## v0.38 coordinated controller audit

The user's [Euphoria article](https://gta.fandom.com/wiki/Euphoria) and [Ragdoll Physics article](https://gta.fandom.com/wiki/Ragdoll_Physics) were read through their indexed page text because direct Fandom loading was blocked. They clarify the requested behavior: attempted balance and self-protection transitioning into a passive body. They do not supply a controller implementation. Rockstar's [behavior-system explanation](https://www.rockstargames.com/newswire/article/ak14o88381o725/asked-answered-max-payne-3-la-noire-red-dead-and-more.html), NaturalMotion's [announcement](https://www.awn.com/news/naturalmotion-announces-euphoria-next-gen-game-platforms), and its developers' [interview](https://mcvuk.com/development-news/ecstatic-movement-naturalmotion-on-euphoria/) corroborate runtime, configurable behavior composition as the design direction.

The code audit found that the physical fall restarted its muscle budget after a depleted staged reaction. Both arms also used a shared direction and a fixed elbow angle. Version 0.38 carries the remaining budget and separate arm capacity in the internal Impact descriptor, including when a living pose seeds a new fatal stage. A later torso hit no longer erases prior arm weakness during the same reaction. Recoverable reactions may regain capacity gradually; a fatal carried stage cannot refill the inherited reserve.

The living torso counters capture-point error while support remains. Collapse gradually overrides this correction. Stance capacity follows the supporting leg or estimated two-foot loading, and the pelvis favors the healthier leg. Forearm mass centres now use the captured wrist direction when valid. These are bounded controller approximations, not measured human biomechanics.

Physical-fall contacts are observed from Bullet manifolds. Brief active foot support requires a loaded calf/shoe contact with an upward-facing ground/static-scene surface. Arm/scenery contact reduces arm effort and allows elbow flexion. Torso landing releases the reflex. Per-arm scenery rays, current travel, torso orientation and reachable segment lengths select an outward balance reach, an inward protective posture or a surface brace. Filtered two-link targets drive shoulder reaction torque and bounded elbow motors; there is no direct bone-position displacement in the physical controller. A backward or unreachable landing does not request a hand reach through the character's back. Immediate headshots/head cuts and restored corpses have no protective arm effort.

This continues to use procedural living locomotion and physical falls rather than continuous torque-controlled walking. The hand controller uses the existing fallback plane and imported static scene; it does not grasp walls, hold objects, support arbitrary moving props, or observe other characters. Approximate collision segments, the ground plane's ability to bridge drops, and captured joint-limit frames remain limitations. Exact behavior, native hook execution and visual quality in GTA remain unverified.

The fifteenth standalone suite checks forward/back/side falls and rotations at 30/60/144 FPS, raised-surface target height and earlier onset, actual wrist motion before landing, retained arm weakness and control reserve across handoff, headshot/head-cut suppression, passive corpse wakes, lack of airborne foot contacts, finite poses, wrist clearance, continuous motion, relaxation and settling. The shot-response suite now carries the same control descriptor used by the game bridge into its physical-handoff fixtures. Existing fourteen suites remain in the regression run.


## v0.39 mission protection audit

The user wants to finish Vice City's story. The v0.38 audit found ambient-only guards for dismemberment/staged fatal shots, but broader living-pose, bump, death-queue and retained-render paths. Cutscene triggers were skipped while an existing custom pose could still reach rendering. Those gaps could interfere with scripted movement or presentation; no specific mission failure was reproduced.

Version 0.39 therefore defaults to suspending all custom reactions during native missions and cutscenes. Script-created and unknown NPCs are excluded even outside the global mission flag. `MissionProtection=1` is read under `[Ragdoll]`, defaulting to 1 when omitted. The native query uses the Plugin-SDK English 1.0 `CTheScripts::IsPlayerOnAMission` ABI: Vice City `0x44FE30`, GTA III `0x439410`, returning cdecl bool. Plugin-SDK's CPed layouts place the creator/status byte at `0x160` in both games (ambient 1, scripted 2). The local reVC implementation confirms that the query reads the current script mission flag rather than altering it. These native addresses and layouts remain executable-version-specific.

Render, damage, dismemberment interception, queues, living movement, root synchronization, gore emission, corpse-ray/melee and fragment-draw callbacks use the shared gate. A protected observation latches record retirement immediately, while actual destruction waits until the input/update boundary to avoid invalidating a record referenced by a render/damage callback. If a mission starts and ends before that update, the pending retirement still blocks stale reactions until cleared. Every pool stage, fragments and pending impact/bump/death history are discarded. No cleanup writes health, objective, position or animation state. Native falls requested previously can complete under native control. A promoted ambient actor loses its custom state without treating a reused/freed native slot as that old actor.

The native functions still run for protected actors. Mission flags and mission commands are not patched. Missing mission detection fails closed with the default option; opt-out skips mission/scripted-actor protection but still blocks cutscenes or an unavailable world. Free roam resumes on a valid unprotected observation after cleanup.

The new portable regression suite exercises the actual gate with pool states and a callback harness. It verifies protected native callback forwarding, player and actor filters, retained/queued/running/getting-up record retirement, no deletion from nested hook observation, rapid start/end barriers, promoted actors, unavailable worlds/detectors, opt-out and fresh free-roam reactions after resuming. A source audit checks gate placement across native adapter entry points. These checks do not execute RenderWare, Windows hook callbacks or real mission scripts; mission completion, failure/retry, cutscene transitions and save/load still require native playtesting.


## v0.41 continuous mission visuals

The user supplied a log whose latest session identifies v0.40. That session reports guarded mission mode, four cutscene suspensions and eight queued mission corpse visuals with eight generic release messages. It contains no detailed release reason/timestamps, so it does not establish which guard ended each individual body. Source inspection confirms that v0.40 waited for native DEAD, imposed a 12-second corpse expiry and flushed records at mission-flag boundaries. These rules could look like the mod becoming inactive even while guarded mode was enabled.

Version 0.41 removes the fixed expiry and mission-flag-only flush. Actual cutscenes, unavailable world/detector and invalid native identity still take priority. Native script actors can receive a render-only upper-body hit response, and physical death visuals begin at native DYING/DEAD with finite nonpositive health. The observer calls native damage once and records only its result, direction, strength and a valid recent/pre-hit pose. The observer does not force death, change health/objectives/root/collision or intercept scripted dismemberment. Nonfatal hit poses preserve native pelvis/leg matrices and an occupied weapon arm, fading fully within half a game second. Native animation clocks and AI continue. A recent rendered hit pose can seed a subsequent fatal physical fall.

Mission body guards accept DYING-to-DEAD continuity without a restart, follow gradual native dying displacement as an observation, and release for revival, changed identity/model, vehicles/cutscenes, a native root jump, invalid transforms, clock rollback or excessive physical drift. No native coordinates are written for these bodies. Visit capacity is reused after native deletion/revival instead of accumulating across mission boundaries. A newly observed positive-health life/death cycle invalidates old visit markers without deleting a record from inside its native damage callback. The player now uses the existing protected dying-phase ragdoll during missions; native Wasted/respawn and the camera-root protections remain.

The new mission reaction suite tests 30/60/144 FPS, rotated/moving native poses, exact preservation of native lower-body and occupied-arm matrices, anchored chest origins, read-only render reentry, finite output, continuous fading, initial fatal momentum at a fixed physics tick, physical DYING-to-DEAD continuity, retention past the old timeout, gradual versus abrupt native movement and revival. Policy/lifecycle suites are updated for continuous mission flags. Eighteen suites pass. The native adapter is source-audited and cross-compiled, not executed here. Full native missions, escort triggers, mission failure/retry and mod-pack interactions remain unverified.


## v0.42 behaviour layer: what GTA IV actually does, and what was built

Research date: 13 November 2026. As before, this separates what the sources say, what I infer, and what the code does.

### What the sources establish

Earlier sections of this report relied on interviews and robotics papers. Two more specific sources were used for this version.

**The behaviour library's own parameter documentation.** ScriptHookVDotNet exposes every NaturalMotion message the RAGE games accept, with the parameter descriptions that ship with them [11]. These are GTA V's messages, which are the same library lineage as GTA IV's with additions. They describe the system far more precisely than any interview:

- Every behaviour is expressed as **stiffness and damping per body region**, on a common scale (most documented ranges run 6 to 16 for stiffness, 0 to 3 for damping). `catchFall` defaults to torso 9, legs 6, arms 15. `bodyWrithe` defaults to 13 with damping 0.5. `setMuscleStiffness` exists so a caller can "manually set the muscle stiffness values". So the foundation is a muscle on every joint, and behaviours only choose targets and strengths.
- The **shot** behaviour is a timeline, not an impulse: an initial weakness of the upper body for a duration and a ramp back (`initialWeaknessZeroDuration`, `initialWeaknessRampDuration`), a separate low neck stiffness right after the hit, an "exaggerated" spine lean, then a "conscious pain" spine lean with its own ramp times, reaching for the wound after a delay, injured-arm and injured-leg handling, and a `fallingReaction` choice of roll-up or catch-fall.
- **shockSpin** is documented as adding "a brief torque 'shock' to the spine", scaled by the lever arm from the impact point to the centre line, decaying over time, and halved per spine component going down.
- The **balancer** steps "to where the character will be" a `predictionTime` ahead, has `maxSteps`, a `balanceAbortThreshold`, a `giveUpHeight`, and a `legsApartRestep` rule that takes another step when the feet end up too far apart. Its documentation names its cheats openly: `stayUpright` forces and torques, `opposeGravityLegs` and `opposeGravityAnkles`, foot-slip compensation, and "cheat force" in so many words for `resistAcc`.
- **staggerFall** has a `perStepReduction`: "amount lower body stiffness drops each step to make the character fall over". A stagger that ends in a fall is designed to fail, a step at a time.

**GTA IV's tuning values.** A community-posted copy of what appears to be GTA IV's NaturalMotion task tuning file lists the blocks `NMShot_Standing`, `NMShot_IsMoving`, `NMBalance`, `NMBrace`, `NMHFall`, `NMExplosion`, `NMOnFire`, `NMFlinch` and others, with per-weapon variants [12]. I cannot verify where the file came from, so treat the numbers as indicative rather than authoritative. The values used here:

| GTA IV value | Meaning | Where it went in v0.42 |
| --- | --- | --- |
| `shotBodyStiffness 13.5` | Torso stiffness during the shot | `shotBodyStiffness` |
| `shotUprightStiffness 3.0` | The stay-upright helper is weak | `shotUprightStiffness` (scaled, see below) |
| `shotLeanAmount 0.3` (0.4 powerful weapons), `shotMaxTimeToStopLean 600-1200 ms`, `balanceLeanDirApplyAsForce true` | The body is leaned in the shot direction, as a force, for about a second. This is what makes a shot ped stumble away from the shooter | Lean drive in the stagger, same duration range |
| `shotMaxSteps 6` | Step budget | `shotMaxSteps` |
| `shotTimeBeforeReachForWound 0.1-0.2`, `shotGrabTime 3.0` | Hand goes to the wound almost at once and holds | `reachDelayMin/Max`, `shotGrabTime` |
| `shotTimeBeforeCollapseWoundLeg 1.0` | An injured leg gives way after a second | `woundLegCollapse` (shortened for a dying body) |
| `shotSpinePainTime 0.5-1.5`, `shotSpinePainMultiplier 1.0-2.0` | Random length and size of the fold over the wound | `spinePainTime*`, `spinePain*` |
| `shotHeadLookAtWound 0.10-0.75`, `shotHeadLookAtShooter 0.75-1.50` | Look down at the wound, then up at the shooter | `lookAtWound*`, `lookAtShooterTo` |
| `shotRelaxPeriod_Injured 1.5`, `shotRelaxPeriod_FatallyInjured 0.5` | A dying ped's effort drains in half a second | `relaxFatal`, `relaxInjured` |
| `shockSpinMin/Max 40/80`, `shockSpinDecayMult 4.0`, `shockSpinScalePerComponent 0.5` | Shock spin range and decay | Same names. The unit of IV's torque is unknown; ours is scaled by 0.16 to give a twist rather than a spin on this body |
| `balanceBodyStiffness 12.0`, `balanceBodyDamping 0.9` | Balance while shot and moving | `balanceStiffness`, `balanceDamping` |
| `hfBodyStiffness 12`, `hfArmPeriod 1.75`, `hfCatchFallTime 0.3` | High fall: flail, then switch to landing 0.3 s before impact | `airBodyStiffness`, `windmillPeriod`, `catchFallTime` |
| `windmillArmStiffness 10`, `pedalLegStiffness 14`, `pedalSpeed 10`, `rollupStiffness 13` | Explosion: windmill, pedal, roll up | Same names |
| `writheLying*` values | On-ground writhe | `writheStiffness`, periods (toned down: an injured ped here guards, it does not thrash) |

An older editorial describes the product in three layers: a biomechanical simulation with joint limits and muscle actuators, controllers that decide the forces, and a conventional state machine on top [13]. That matches the message documentation. It also notes that the balance controllers were robust but that synthesising full locomotion was not something the product did: characters are handed to it for a few seconds and then blended back to animation.

**Inference.** I read the stiffness scale as a natural frequency in rad/s and the damping as a damping ratio, because that makes the documented values (9 to 14 with damping near 1) behave like muscles on a human-sized body, and makes 6 limp and 16 rigid as described. The sources do not state the unit. If that reading is wrong the structure still holds, and only the numbers would need rescaling.

### What v0.41 was missing, measured against that

| GTA IV | v0.41 | v0.42 |
| --- | --- | --- |
| A muscle on every joint | Torque on the upper arms and chest for 1.2 s, motors on elbows and knees | Implicit spring-damper on all ten joints, with gravity support kept separate from stiffness |
| Shot is a timeline: weakness, neck whip, exaggeration, conscious pain, head look | One impulse, knee release, arms | The timeline above, on the simulated spine and neck |
| The stagger is simulated: bullets and scenery act on a balancing body | The stagger was a displayed pose; physics began at the collapse | Capture-point stepping on the simulated body for dying peds |
| Lean applied as a force in the shot direction | Calibrated push in the pose controller | Lean drive for 0.6 to 1.2 s |
| Steps that fail on purpose | Not applicable | Steps come up short as strength fades; per-step strength loss |
| Reach for wound | In the displayed stagger only | Physical arm, with upper-arm roll, during the stagger and on the ground |
| Shock spin | No | Yes |
| Catch fall, then relax over 0.5 s (dying) or stay active (alive) | Reflex ended at a fixed time for everyone | Driven by a `vitality` value the plugin now passes in |
| Thrown: windmill and pedal, then land | Passive | Yes |
| Roll-up while tumbling, writhe/injured on the ground | Passive | Roll-up; a restrained injured-on-ground phase |
| Brace against walls and cars, grab, point gun, teeter, roll down stairs | No | No |
| About 20 body parts with feet, hands, neck, spine segments | 11 | 11 |

### How it is built

`src/Euphoria.cpp` holds the layer; `src/EuphoriaTuning.h` holds every number with the name of the GTA IV value it came from, where there is one. The plugin bridge changed in four small places: it reads the `[Euphoria]` INI section, tells the body whether the ped is alive, asks for a stagger on a fresh fatal hit, and no longer starts the displayed stagger for fatal shots when the physical one is on.

**Muscles.** Each joint is a spring-damper on the relative rotation of its two bodies, integrated implicitly (backward Euler) and applied as a bounded torque impulse. Integrating it implicitly matters: an explicit spring at these stiffnesses and 120 Hz is close to unstable on light parts such as the pelvis and the upper-arm twist axis, and an implicit one degrades into a torque-limited servo instead. Peak torques are capped per joint (hip 230 N m, knee 170, spine 260, shoulder 80, elbow 50, neck 35), so an impossible target produces a strained pose rather than a launch. The stiffness is referred to the inertia of the limb below the joint; the other side's inertia is deliberately underestimated, which can only soften a muscle. Twist is damped with its own, much smaller, inertia.

**Stagger.** The balancer computes the capture point of the simulated body, steps when it leaves the support of the planted feet or when the feet are too far apart, and aims each step at where the body will be when the foot lands. Its cheats are the ones the NaturalMotion documentation declares, and all of them fade with the remaining strength: a weak upright torque on the pelvis; a vertical force that carries the body's weight, reacted partly on the stance feet; a small horizontal force toward the support, capped well below friction so the feet have to do the catching; a spring that holds a planted foot against solver creep; and the lean drive. Strength falls with time and with each step, the knee of a failing leg is taken off its stop so a straight leg cannot prop a dying body up, and the stagger ends when the torso tips too far, the pelvis drops, the capture point gets away, or a leg is lost.

Two things here are this body's problem rather than GTA IV's. The shoe is rigid with the shin, so the reaction force is placed under the centre of mass along the foot, and only 55 percent of it is passed to the foot; the rest is plain support. And a straight leg on its knee stop is a strut that needs no muscle, which is why the unlocking torque exists. Both would go away with real feet and ankles.

**After the stagger.** A dying body gets the catch fall with its effort draining over `relaxFatal`; the legs are pushed off their locks so it cannot be left standing. A living body keeps going: catch fall, airborne flail if it leaves the ground, roll-up while it is still sliding fast, the on-ground phase, then no effort at all so the existing native get-up sees a still body. `readyToGetUp()` now waits for that.

### What the tests can and cannot say

The new suite checks structure and bounds: that staggers happen when they should and not otherwise, how many steps and how long, which way the body goes, that nothing is launched or sinks, that the hand gets near the wound, that everything settles, and that each switch does what it says. It also runs 240 randomised cases for stability. I looked at stick-figure renders of each scenario. None of that says whether the motion is convincing on a skinned Vice City pedestrian. That judgement needs the game, and I would expect the first playtest to change the numbers in `EuphoriaTuning.h`, in particular the lean drive, the stagger duration and the ground phase.

### Remaining gaps, in the order I would take them

1. **Pass the bullet's entry point** from the instant-hit hooks into `Impact::point`. The body already uses it when present (true lever arm for the impulse and for shock spin, exact wound for the hand). Small change, visible result.
2. **Feet with ankles, and a second spine segment.** This is the limit behind the short forward stagger and the stiff-looking torso. The extra bodies can stay internal to the simulation, since the renderer only needs the 11 poses it gets today.
3. **Non-fatal shots through the simulated body.** In GTA IV a surviving shot ped is also simulated, then blended back to animation. Here a living ped still uses the v0.38 displayed stagger until it falls. Doing this properly needs a blend from a standing physical pose back to native locomotion, which does not exist yet.
4. **Brace for impact**: hands up toward an approaching car or a wall the body is stumbling into. The scenery ray the arms already use is most of what it needs.
5. **Stairs and edges**: roll down stairs, teeter at a drop.

### Additional sources

11. [ScriptHookVDotNet API reference, `GTA.NaturalMotion` namespace](https://nitanmarcel.github.io/shvdn-docs.github.io/namespace_g_t_a_1_1_natural_motion.html): parameter descriptions for the shot, shock spin, snap, configure-arms, body balance, configure balance, stagger fall, catch fall, high fall, body writhe and injured-on-ground messages. GTA V's message set.
12. [Community-posted "Euphoria GTA IV" tuning listing](https://pastebin.com/TVazQQUY). Provenance unverified; values treated as indicative.
13. [Alex J. Champandard, "NaturalMotion's euphoria Technology: The Honeymoon is Over", AiGameDev, 2008](http://aigamedev.com/open/editorial/naturalmotion-euphoria/).
14. [GTAForums, "[V] Euphoria/NaturalMotion Messages"](https://gtaforums.com/topic/817563-v-euphorianaturalmotion-messages/): how the games chain messages such as `staggerFall` and `armsWindmill`.


## v0.49 tempo and weight: measuring "slow"

Research date: 14 November 2026. The user's report on v0.48 was that the layer feels slow and unlike GTA IV, and should be realistic. The Euphoria sources in v0.48 were byte-for-byte the v0.42 ones apart from the player-flight flag, so the report is about v0.42's tuning.

### What was measured

`tempo` (a benchmark kept outside the suite; its measures are now also in `tests/EuphoriaTest.cpp`) runs each scenario at 120 Hz and reports reaction time, the peak chest speed in the first 0.15 s, head rotation against the chest, catch-step length, distance and peak speed on the feet, the time until a hand is within 20 cm of the wound, the time on the feet, the time until the chest is on the ground, and the mean speed of the hands relative to the chest.

v0.48, pistol to the chest of a standing dying body: five steps of 8 cm each, 0.45 m covered at a peak of 0.7 m/s, hand on the wound at 0.58 s, 1.30 s on the feet, chest down at 1.64 s. Shot in the back: 5 cm steps, 0.10 m covered, and the body then fell backward toward the shooter.

### Reference values

- **Falls.** Studies of falls from standing put ground impact at roughly 700 ms after balance is lost, with corrective movement only starting after about 300 ms [15]; another gives 715 to 1200 ms between loss of balance and impact [16]. A collapse that takes about 0.7 to 1.2 s is therefore the right order. v0.48's direct collapse (0.85 s) was already in that range; its stagger was what was slow.
- **Steps.** A study of compensatory stepping reports that adding a sideways component lengthened steps by 20 percent (7 cm) and the swing by 70 percent (110 ms) [17]. Those percentages put an ordinary forward or backward recovery step near 35 cm with a swing near 160 ms. That is my arithmetic from their figures, not a number the abstract states. v0.48's 8 cm steps were a quarter of that.
- **GTA IV's lean.** `shotLeanAmount 0.3` with `balanceLeanDirApplyAsForce true` [12]. I read the amount as a lean angle in radians, which the source does not state. Under that reading the equivalent acceleration is g x tan(0.3) = 3.0 m/s2; v0.42 applied 1.0 + 1.7 x power = 1.6 m/s2 for a pistol, capped it at 30 percent of the support force, and opposed it with a velocity damper of 2.2 per second.
- **Bullets and realism.** A pistol bullet carries a few newton-seconds of momentum, which changes the speed of a 75 kg body by a few centimetres per second. A real person who is shot does not get knocked back; they flinch and, if they go down, they drop. GTA IV's stumble is a deliberate exaggeration. This is why `ShotForcePercent` exists and why 0 is described as the realistic end.

### Changes

| Area | v0.42/v0.48 | v0.49 |
| --- | --- | --- |
| Lean drive | 1.6 m/s2, capped, damped at 2.2/s | g x tan(lean) x (0.72 + 0.8 x power), about 3 m/s2 for a pistol; no braking term while it acts |
| Lean after balance is lost | stopped | continues on the torso until its time is up, as GTA IV's lean has its own timer |
| Step reach / swing time | 0.40 to 0.57 m, 0.19 to 0.34 s | 0.44 to 0.70 m, 0.15 to 0.30 s; minimum 0.16 m |
| Swing foot tracking | damped against zero velocity | damped against the path's own velocity |
| Pelvis height hold | 62 / 12 | 40 / 9, and lower over a wide stance |
| Forward lean while stumbling forward | up to 0.30 rad | up to 0.62 rad |
| First jolt | none | angular kick on the chest, opposite on the head, scaled by power |
| Arm / neck damping ratio | 1.0 | 0.65 / 0.60 |
| Body damping while active (linear, angular) | 0.06, 0.16 | 0.02, 0.06 |
| Body damping once passive | 0.24, 0.72 at once | 0.03, 0.10 while moving, rising to 0.24, 0.72 as the body stops |
| Reach for wound | stiffness 12, damping 1, restarts on every bullet | 15, 0.75, keeps going under rapid fire |
| Free arm | small offset, windmill above 0.55 m/s backward | counterweight against travel, windmill above 0.7 m/s in any direction, more active just after a hit |
| Time on the feet (pistol) | 1.0 to 1.7 s | 0.5 to 0.9 s |
| Knees giving after balance ends | 0.45 s ramp, 62 N m | 0.22 s setting, 95 N m |
| Falling forward | spine arched back from the start | folds at the waist while high, arches near the ground; hips flex |
| Perched corpses | possible for seconds | knees unlocked after 0.45 s; sitting or knee-propped bodies are tipped |

### What is still not GTA IV

The largest gap is unchanged and is now the most visible one: a living NPC that takes a hit and stays up is animated by the displayed stagger from v0.38, while in GTA IV it is simulated. Most hits in a gunfight are non-fatal. Moving them into the simulation needs a blend from a standing simulated pose back to native locomotion, which the plugin cannot do yet; today a living body only leaves physics through the native get-up from the ground. After that come the items already listed for v0.42: the bullet's real entry point, feet with ankles and a second spine segment, bracing against cars and walls, stairs and edges.

### Additional sources

15. [Le Goic et al., "An Initial Passive Phase That Limits the Time to Recover and Emphasizes the Role of Proprioceptive Information", Frontiers in Neurology, 2018](https://www.frontiersin.org/articles/10.3389/fneur.2018.00986/full).
16. [Protective arm reactions and fall height, PMC7054927](https://pmc.ncbi.nlm.nih.gov/articles/PMC7054927): cites 715 to 1200 ms between loss of balance and impact.
17. [Maki, McIlroy and Perry, "Influence of lateral destabilization on compensatory stepping responses" (abstract)](https://data.zhenzhi.com/details/1/910420563).

## v0.57 edges and facing

### "Spin and walk"

Reported against v0.56: some NPCs spin and walk when shot. The supplied log's v0.56 session has 26 physical staggers (0.05 to 0.82 s, median 0.42 s; steps 0:6, 1:12, 2:5, 3:2, 4:1), up to three corpse bullets inside one stagger, and 88 living reactions drawn by the v0.38 displayed stagger.

A fixture (`EdgeFallTest.cpp`, "facing") measures the yaw of the line between the hip joints while the behaviour is `Stagger`. v0.56 source, same fixture:

| Case | v0.56 turn | v0.56 peak applied spin | v0.57 turn | v0.57 peak applied spin |
| --- | --- | --- | --- | --- |
| Pistol, left shoulder, front | +27.5 deg | 6 | +5.3 deg | |
| Rifle, left shoulder, front | +43.5 deg | 8 | +8.3 deg | |
| Rifle, right shoulder, behind | +33.0 deg | 8 | +7.4 deg | |
| Rifle, left shoulder, 45 deg | +46.4 deg | 6 | +13.0 deg | |
| Uzi, 10 more (2 N s each, one per 70 ms) | +60.6 deg | 22 | +20.0 deg | 8 |
| M60, 10 more (4 N s each) | +76.4 deg | 25 | +25.9 deg | 9 |
| Uzi, 5 more | +36.7 deg | 22 | +20.0 deg | 8 |

Causes found in the v0.42 to v0.56 behaviour layer:

- `registerBullet` did `s.spin += fresh`. With a decay of 4/s and a bullet every 70 ms the store climbs toward several times one bullet's value.
- No yaw term anywhere in `runStagger`. The stay-upright torque on the hips acts on pitch and roll only.
- The spin torque had no velocity limit.

Changes:

- `s.spin` takes the larger of the old and the new value when they agree in sign, and is clamped to 1.5 x `shockSpinMax`.
- `spinMaxTwistVel` (2.6 rad/s): the torque fades between 60% and 100% of that chest twist rate. ScriptHookVDotNet's documentation of GTA V's `shotShockSpin` message describes `shockSpinMaxTwistVel` as the twist velocity above which the shock spin ends, with 6.0 suggested [18]. Ours is lower because our torque is applied for longer.
- `headingHold` (6 rad/s, critically damped, at most 55 N m, scaled by remaining strength and by whether a foot is planted): a yaw spring on the pelvis toward the heading captured when the stagger began. The same documentation has `bracedSideSpinMult`, which increases the spin when both feet are down because "the balancer naturally resist[s] spin to that side" [18]. That is the resistance our pelvis did not have.
- The first-jolt kick is scaled by `0.30 + 0.70 * smooth(timeSinceLastBullet / 0.30 s)`.

Not addressed: the 88 living reactions. They are posed by the displayed controller on a ped the game's AI is still steering, and a turn seen there is not from this code.

### Falling off things

What GTA's Euphoria does at an edge, from the GTA V message list: `teeter` takes the edge as two points, leans the character *away* from it, starts windmilling and then a full teeter by time-to-edge thresholds, has `useExclusionZone` to stop it stepping across the line, and `callHighFall` for when it has gone over anyway [19]. That is a living character trying not to fall. Nothing in that list pulls a character toward an edge. Whether GTA IV's older build has `teeter` at all was not established.

So falls off roofs in those games come from the stagger carrying the body over, and the request ("I want him to stumble and fall down") is for an outcome, not for a behaviour Euphoria has. v0.57 therefore has two separable parts:

1. Physics that was simply missing: knowing where the floor ends, not stepping onto air, dropping the fallback plane when the centre of mass is past the edge, and a high-fall reaction for a dying body.
2. A staging assist, `EdgeFallPercent`: a stumbling body near a drop is held at a pace of `1.15 + 0.45 * power` m/s toward the nearest drop (acceleration `5 * (pace - speed)`, at most 4 m/s2), the part of the bullet's lean that opposes it fades over 0.1 to 0.4 s (at once when the drop is within about half a metre), its steps come up short on purpose, and its strength is not allowed below half until it gets there or 1.3 s past its normal time.

Edge search (`probeEdges`, every 0.12 s while staggering): 16 directions, rings at 0.45, 0.80, 1.15, 1.50, 1.90 and 2.40 m from the centre of mass projected on the floor. A ring point is a drop if a ray from 0.35 m above the floor finds nothing within 1.5 m below it. The search in a direction stops at a step of more than 0.45 m down or 0.30 m up, or when a ray at 0.40 m or 0.95 m height is blocked. A ray at 0.14 m height finds a kerb. Pull = `EdgeFall * (1 - far^2) * (0.30 + 0.70 * max(0, shot . direction))`, where `far` runs from 0 at 0.45 m to 1 at 2.4 m, and the body is drawn when the best pull exceeds 0.25. Direction is the nearest drop, so a shot along an edge takes the body over it at an angle.

Trust: the imported mesh is used only if it has the floor within 0.35 m of the fallback plane under at least two of the two ankles and the pelvis, only if the triangle list was not cut off at `maxWorldTriangles`, and never again for a body once the game's own floor probe, taken under the body's centre of mass, finds floor where the mesh had none.

The bridge's floor probe now samples under the simulated centre of mass instead of a point 40% of the way from the pelvis to the chest of the drawn pose. Both sides then judge "past the edge" from the same point. With two points they disagreed for the 10 to 20 cm in which the chest was over the edge and the weight was not.

Fixture results (roof 8 m above a street, bridge sampling emulated at 100 ms): see the table in the README. The behaviour is the same at 30, 60 and 144 fps to within 0.02 s.

Limits that matter in the game and cannot be measured here: parapets (common on these games' roofs) block it by design; collision that differs from what is drawn; water (no water level is known to the mod, so a body off a pier goes to the sea bed, as in every earlier version).

### Additional sources

18. [ScriptHookVDotNet API, `GTA.NaturalMotion.ShotShockSpinHelper`](https://docs.ragecoop.com/SHVDN/GTA.NaturalMotion.ShotShockSpinHelper.html): `ShockSpinMaxTwistVel`, `BracedSideSpinMult`. GTA V's message set, not GTA IV's.
19. [ScriptHookVDotNet API, `GTA.NaturalMotion.TeeterHelper`](https://nitanmarcel.github.io/scripthookvdotnet/scripting_v2/GTA.NaturalMotion.TeeterHelper.html): `EdgeLeft`, `EdgeRight`, `UseExclusionZone`, `LeanAway`, `PreTeeterTime`, `TeeterTime`, `CallHighFall`. GTA V's message set.

## v0.58 living reactions on the body

The gap named at the end of the v0.49 notes: a living NPC that takes a hit and stays up was still animated by the displayed stagger. In the v0.57 session of the user's log that was 70 reactions against 8 physical staggers, and 7 of those 8 began from a body the displayed reaction had already moved.

### Why the ped stays "standing" for the game

The existing living fall puts the ped in the game's fall state (`SetFall`), runs the ragdoll, and hands back through `SetGetUp`. That could not be reused for a standing stumble. From the decompiled games (re3/reVC, read from memory here, not re-checked against the binaries): `CPed::UseGroundColModel()` is true in the fall state, and line-of-sight tests then use the ground-hit collision model, a low shape at the ped's root. A body standing and stumbling above it could not be shot in the torso.

So the standing phase leaves the native state alone: the ped root is placed under the simulated body every frame (the mod's existing `placePedAt`), its move state is forced to STILL so its own animation does not walk it away, and bullets keep hitting the game's standing collision model at that root. The damage hook forwards each damaging bullet to `Ragdoll::hit` (at most one per 70 ms, impulse 2/4/6 N s as for corpses) and updates the body's strength. `SetFall(2000, 27, 1)`, the same call the living fall has always made, happens only when the body leaves the stagger for a fall.

Cost of that choice: the ped's AI is not suspended during the stumble. It cannot walk, but it can still decide to fire.

### Physics

- Strength of a living stagger = `0.05 + 0.85 * health/100`, set at the start and on every later bullet. No timer: through v0.57 a living body in `runStagger` always ran out after 1.5 x its duration.
- Braking once the lean is over: velocity gain `1.3 + 3.4 * strength` (dying: 1.3), force cap 0.34 x the support force (dying: 0.20).
- The lean lasts `leanTime * (1 - 0.45 * strength)` for a living body.
- Weight carried by the legs: `smooth(strength / 0.50)` (dying: 0.42). At 25% health strength is 0.26, the legs carry about half, the pelvis sinks and the stagger ends on "pelvis dropped".
- Caught = both feet down, no swing, speed under 0.32 m/s, capture error under 0.14 m, upright over 0.86, for 0.16 s, at least 0.30 s after the last bullet. If neither caught nor fallen 2.6 s after the last bullet, it is called on the spot.
- Moving bodies (living or dying): the capture error allowed before giving up grows by `0.45 * (speed - 1)` m, up to 1.6 m, and the swing time shortens by up to 0.1 s above 1.5 m/s.

Not done: recovery for a living body is all-or-nothing (catch it or fall); there is no limp, no stagger that continues as a walk, and no arm use other than the wound reach and the counterweight. Melee hits still use the displayed reaction.

