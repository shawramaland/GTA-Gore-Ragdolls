#pragma once

namespace ragdoll {

// Behaviour-layer tuning. Stiffness and damping follow NaturalMotion's
// convention as it appears in GTA IV's shipped task tuning: "stiffness" is a
// natural frequency in rad/s (roughly 6 limp .. 16 rigid) and "damping" is a
// damping ratio (1 = critically damped). Where a default below is taken from
// GTA IV's NMShot_Standing / NMBalance / NMHFall / NMExplosion blocks or the
// documented defaults of the same-named NaturalMotion message, the comment
// names it. Everything else is this project's own tuning.
struct EuphoriaTuning {
    // --- switches (INI: [Euphoria]) -------------------------------------
    bool enabled = true;          // 0 restores the v0.41 fall controller exactly
    bool physicalStagger = true;  // balance and step inside the physics body
    bool woundedFire = true;
    bool momentumRoll = true;
    bool jointRecovery = true;
    bool adaptiveReactions = true; // v0.70: load transfer, redirected steps and anticipatory bracing
    bool reachForWound = true;
    bool shockSpin = true;
    bool airFlail = true;         // windmill arms / pedal legs when thrown
    bool onGround = true;         // living peds stay active after landing
    float strength = 1.f;         // global muscle scale (0.5 .. 1.5)
    float staggerScale = 1.f;     // how long a dying body keeps its feet (0.4 .. 2)
    // v0.49 tempo and weight
    float shotForce = 1.f;        // 0 = no knock-back at all (flinch and drop), 1 = GTA IV-like, up to 2
    float gravityScale = 1.f;     // 1 = 9.81 m/s^2. The classic games' own world falls faster.
    float snap = 1.f;             // sharpness of the first jolt (0 .. 2)
    float armDamping = .65f;      // damping ratios below 1 let limbs overshoot and settle
    float neckDamping = .60f;
    float kneeGiveTime = .22f;    // how quickly failing legs let go
    // v0.57
    float edgeFall = 1.f;         // pull of a nearby drop on a stumbling body (0 = none, up to 2)
    float edgeDrop = 1.5f;        // a drop counts from this height (m)
    float edgeRange = 2.4f;       // how far away a drop is noticed (m)
    float spinMaxTwistVel = 2.6f; // shockSpinMaxTwistVel: no more spin torque above this turn rate (rad/s)
    float headingHold = 6.f;      // how firmly a staggering body keeps facing the way it faced (rad/s)
    // v0.58
    bool livingStagger = true;    // a surviving NPC's hit reaction is simulated on the body too

    // v0.64. The game still owns combat, ammo and targeting.
    bool shapedCars=true, preShotMomentum=true, woundAim=true, stagedCollapse=true;

    // --- shot (NMShot_Standing *) ---------------------------------------
    float shotBodyStiffness = 13.5f;      // shotBodyStiffness
    float shotBodyDamping = .85f;
    float shotUprightStiffness = 3.f;     // shotUprightStiffness
    float shotLeanAmount = .30f;          // shotLeanAmount (0.40 POWERFUL_WEAPON)
    float shotLeanTimeMin = .60f;         // shotMaxTimeToStopLeanL (ms in IV)
    float shotLeanTimeMax = 1.20f;        // shotMaxTimeToStopLeanH
    int shotMaxSteps = 6;                 // shotMaxSteps
    float shotGrabTime = 3.f;             // shotGrabTime
    float reachDelayMin = .10f;           // shotTimeBeforeReachForWoundL
    float reachDelayMax = .20f;           // shotTimeBeforeReachForWoundH
    float woundLegCollapse = 1.f;         // shotTimeBeforeCollapseWoundLeg
    float spinePainTimeMin = .5f;         // shotSpinePainTimeL
    float spinePainTimeMax = 1.5f;        // shotSpinePainTimeH
    float spinePainMin = 1.f;             // shotSpinePainMultiplierL
    float spinePainMax = 2.f;             // shotSpinePainMultiplierH
    float lookAtWoundFrom = .10f;         // shotHeadLookAtWoundMinTimer
    float lookAtWoundTo = .75f;           // shotHeadLookAtWoundMaxTimer / AtShooterMin
    float lookAtShooterTo = 1.5f;         // shotHeadLookAtShooterMaxTimer
    float relaxInjured = 1.5f;            // shotRelaxPeriod_Injured
    float relaxFatal = .5f;               // shotRelaxPeriod_FatallyInjured
    float shockSpinMin = 40.f;            // shockSpinMin (100 POWERFUL / SNIPER)
    float shockSpinMax = 80.f;            // shockSpinMax (200 POWERFUL / SNIPER)
    float shockSpinDecay = 4.f;           // shockSpinDecayMult
    float shockSpinPerComponent = .5f;    // shockSpinScalePerComponent
    float initialWeakness = .12f;         // looseness floor right after a bullet
    float weaknessHold = .07f;            // shot: initialWeaknessZeroDuration
    float weaknessRamp = .40f;            // shot: initialWeaknessRampDuration
    float neckStiffnessHit = 3.f;         // shot: initialNeckStiffness
    float neckStiffness = 11.f;           // shot: neckStiffness

    // --- balance (NMBalance *, NMShot_IsMoving) -------------------------
    float balanceStiffness = 12.f;        // balanceBodyStiffness (shot) / 9 idle
    float balanceDamping = .9f;           // balanceBodyDamping
    float legStiffness = 12.f;            // staggerFall lowerBodyStiffness "should be 12"
    float stepClampScale = 1.f;           // balanceStepClampScale (0.4 WEAK)
    float balanceAbort = 1.f;             // balanceAbortThreshold
    float perStepReduction = .14f;        // staggerFall perStepReduction1 (ours)

    // --- catch fall (catchFall message defaults) ------------------------
    float catchTorsoStiffness = 9.f;      // torsoStiffness
    float catchLegStiffness = 6.f;        // legsStiffness
    float catchArmStiffness = 15.f;       // armsStiffness

    // --- thrown / airborne (NMHFall *, NMExplosion *) -------------------
    float airBodyStiffness = 12.f;        // hfBodyStiffness
    float windmillStiffness = 10.f;       // windmillArmStiffness
    float windmillPeriod = 1.75f;         // hfArmPeriod (2.0 for explosions)
    float pedalStiffness = 14.f;          // pedalLegStiffness
    float pedalSpeed = 10.f;              // pedalSpeed (rad/s)
    float catchFallTime = .30f;           // hfCatchFallTime
    float rollUpStiffness = 13.f;         // rollupStiffness

    // --- on the ground (bodyWrithe defaults, NMOnFire lying values) -----
    float groundSeconds = 1.8f;           // how long a living ped performs before settling
    float writheStiffness = 10.f;         // writheLyingBack/LegStiffness
    float writheDamping = .8f;
    float writheLegPeriod = 1.6f;         // writheLyingLegPeriod (WEAK)
    float writheBackPeriod = 2.2f;

    // --- v0.72: last moments (our own; off in the library, on in the INI) --
    // A fatally shot body that has gone down is not limp at once. It holds the
    // wound, draws its legs, may drag itself along, weakens and goes still.
    // 0 is off, 1 is about 2.5 to 7.5 s, up to 2.
    float lastMoments = 0.f;
    bool crawl = true;            // some of those lying face down drag themselves
    bool staggerVariety = false;  // about a third of dying bodies stay up far longer
    // --- v0.73 (off in the library, on in the INI) ----------------------
    bool kneel = false;           // legs that give way under an upright body: down on the knees first
    bool braceWall = false;       // a stumbling body puts a hand out to a wall and leans on it
    // --- v0.79 (off in the library, on in the INI) ----------------------
    float livingFall = 0.f;       // share of surviving hits that stumble, fight for balance and still go down (0 .. 1)
    float downPush = 0.f;         // how hard a bullet drives a body that is crouched, kneeling, falling or lying (0 .. 2)
};

EuphoriaTuning& euphoriaTuning();

}  // namespace ragdoll
