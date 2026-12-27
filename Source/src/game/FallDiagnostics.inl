// Consume feedback while the owning solver is live.
const char* staggerEndReason(int code) {
    static constexpr const char* reasons[]{"unknown","torso tipped","pelvis dropped","both feet off the ground",
        "strength spent","capture point out of reach","step budget spent","leg lost","went off an edge",
        "tripped on a kerb at an edge","next step blocked by scenery"};
    return reasons[std::clamp(code, 0, 10)];
}

void reportFall(ActivePed& actor, std::uint32_t now) {
    const auto& feedback = actor.physics->fallFeedback();
    if (feedback.rolling && !actor.loggedRoll) {
        actor.loggedRoll=true;
        log("Momentum roll started at torso contact.\r\n");
    }
    if (!actor.loggedGrip && feedback.control[1].action==ragdoll::ArmAction::Aim) {
        actor.loggedGrip=true;
        log("Living stagger: armed NPC resumed its aim pose.\r\n");
    }
    if (feedback.behaviour == ragdoll::Behaviour::Stagger) {
        if (!actor.loggedStagger) log("Physical stagger: balance, catch steps and wound reach simulated on the body.\r\n");
        actor.loggedStagger = true;
        actor.staggerSteps = feedback.steps;
    } else if (actor.loggedStagger && !actor.loggedStaggerEnd) {
        actor.loggedStaggerEnd = true;
        char message[256];
        // v0.58.1: with what it started from and whether it gained
        // height, so a log can show a body that hops as it starts.
        std::snprintf(message, sizeof(message), "Physical stagger ended after %u steps and %.2f s (%s); started at %.1f m/s with the lower ankle %.0f cm above the floor, rose %.0f cm, redirects %u, running contact %s.\r\n",
                      actor.staggerSteps, (now - actor.queuedAt) * .001f, staggerEndReason(feedback.staggerEnd),
                      feedback.startSpeed, feedback.startAnkle * 100.f, feedback.startRise * 100.f,
                      feedback.redirectedSteps, feedback.strideCaught ? "caught" : feedback.strideStart ? "missed" : "n/a");
        log(message);
    }
    if (!actor.loggedStaggerStart) {
        // v0.58: a stagger that was asked for and is not running
        // after the first update either never started or ended
        // before anything could be logged. Say which, and why.
        actor.loggedStaggerStart = true;
        static constexpr const char* refusals[]{"", "", "head shot", "severing hit", "pelvis too low or too high",
            "torso not upright", "a foot off the ground", "switched off", "wrong kind of impact"};
        char message[176];
        if (feedback.staggerStart > 1) {
            std::snprintf(message, sizeof(message), "Stagger not started: %s.\r\n", refusals[std::clamp(feedback.staggerStart, 2, 8)]);
            log(message);
        } else if (feedback.staggerStart == 1 && feedback.behaviour != ragdoll::Behaviour::Stagger && !actor.loggedStagger) {
            std::snprintf(message, sizeof(message), "Stagger ended within its first update (%s); the body started at %.1f m/s.\r\n",
                          staggerEndReason(feedback.staggerEnd), feedback.startSpeed);
            log(message);
        }
    }
    if (!actor.loggedEdge && feedback.wentOver) {
        actor.loggedEdge = true;
        char message[160];
        std::snprintf(message, sizeof(message), "Body went off an edge (%s%s).\r\n",
                      feedback.sceneryTrusted ? "scenery mesh trusted" : "seen by the floor probe",
                      feedback.edgeDistance > 0.f ? ", drawn to a drop" : "");
        log(message);
    }
    if (!actor.loggedSceneryRefused && feedback.sceneryRefused) {
        actor.loggedSceneryRefused = true;
        log("Scenery mesh showed a drop where the game has a floor; edge sensing is off for this body.\r\n");
    }
    if (feedback.behaviour == ragdoll::Behaviour::Kneeling && !actor.loggedKnees) {
        actor.loggedKnees = true;
        log("Dropped to the knees.\r\n");
    }
    if (feedback.braces != actor.bracesSeen) {
        actor.bracesSeen = feedback.braces;
        if (feedback.braces == 1) log("Caught itself on a wall.\r\n");
        // A bloody hand on a wall leaves a smear, dragged the way it slides.
        if (feedback.braces <= 2 && goreSettings.liquidDrops && goreSettings.wallSplatter && goreSettings.blood && goreSettings.enabled &&
            actor.impact.kind == ragdoll::ImpactKind::Gunshot) {
            PendingBlood smear;
            smear.surface = {feedback.bracePoint, feedback.braceNormal};
            smear.decal = ragdoll::BloodDecal::Smear;
            smear.directed = true;
            smear.direction = btVector3(0, 0, -1) + feedback.velocity * .35f;
            smear.amount = .3f;
            smear.due = now + 60u;
            landLater(smear);
        }
    }
    if (actor.physics->dying()) {
        actor.dyingSeen = feedback.dyingAge; actor.dyingCrawled = feedback.crawled;
        if (!actor.loggedDying) {
            actor.loggedDying = true;
            char message[120];
            std::snprintf(message, sizeof(message), "Last moments started: %.1f s planned.\r\n", feedback.dyingLength);
            log(message);
        }
    } else if (actor.loggedDying && !actor.loggedDyingEnd) {
        actor.loggedDyingEnd = true;
        char message[120];
        std::snprintf(message, sizeof(message), "Last moments ended after %.1f s, crawled %.0f cm%s.\r\n", actor.dyingSeen, actor.dyingCrawled * 100.f,
                      actor.dyingCut ? " (cut short: solver needed)" : "");
        log(message);
    }
    if (!actor.loggedGround && feedback.behaviour == ragdoll::Behaviour::OnGround) {
        actor.loggedGround = true;
        log("Living fall landed: injured-on-ground performance before get-up.\r\n");
    }
    if (!actor.loggedFlail && feedback.behaviour == ragdoll::Behaviour::Airborne) {
        actor.loggedFlail = true;
        log("Thrown body: airborne windmill and leg pedal active.\r\n");
    }
    if (!actor.loggedWorldContact && actor.physics->hasWorldContact()) {
        actor.loggedWorldContact = true;
        log("Ragdoll contacted world collision.\r\n");
    }
    if (!actor.loggedVehicleContact && actor.physics->hasVehicleContact()) {
        actor.loggedVehicleContact = true;
        log("Vehicle collider hit an active ragdoll.\r\n");
    }
}
