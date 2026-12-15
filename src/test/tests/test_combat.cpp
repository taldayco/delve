#include "test_harness.h"
#include "combat/combat.h"
#include "character/weapon_builder.h"
#include <cmath>

static bool pose_ok(const WeaponPose &p) {
    return std::isfinite(p.grip.x + p.grip.y + p.grip.z + p.twist + p.lean) &&
           std::fabs(glm::length(p.dir) - 1.0f) < 1e-3f && std::fabs(glm::length(p.edge) - 1.0f) < 1e-3f &&
           std::fabs(glm::dot(p.dir, p.edge)) < 1e-3f;
}

static void run(CombatState &s, const WeaponDef &w, float seconds) {
    for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) combat_tick(s, w, 1.0f / 60.0f);
}

DELVE_TEST(combat_attack_runs_windup_release_recovery_then_idles) {
    WeaponDef w = greatsword_def();
    CombatState s;
    combat_request_attack(s, AttackType::Slash);
    combat_tick(s, w, 1.0f / 60.0f);
    EXPECT_TRUE(s.phase == CombatPhase::Idle);   // unarmed: ignored

    s.armed = true;
    combat_request_attack(s, AttackType::Overhead);
    combat_tick(s, w, 1.0f / 60.0f);
    EXPECT_TRUE(s.phase == CombatPhase::Windup);
    EXPECT_TRUE(s.attack == AttackType::Overhead);

    const AttackDef &def = w.attacks[(int)AttackType::Overhead];
    run(s, w, def.windup + 0.02f);
    EXPECT_TRUE(s.phase == CombatPhase::Release);
    run(s, w, def.release + 0.02f);
    EXPECT_TRUE(s.phase == CombatPhase::Recovery);
    run(s, w, def.recovery + 0.05f);
    EXPECT_TRUE(s.phase == CombatPhase::Idle);
    EXPECT_EQ(s.combo, 0);
    return true;
}

DELVE_TEST(combat_buffered_attack_chains_out_of_recovery_and_expires_otherwise) {
    WeaponDef w = greatsword_def();
    CombatState s;
    s.armed = true;
    combat_request_attack(s, AttackType::Slash);
    const AttackDef &def = w.attacks[(int)AttackType::Slash];
    run(s, w, def.windup + def.release + 0.05f);
    EXPECT_TRUE(s.phase == CombatPhase::Recovery);

    combat_request_attack(s, AttackType::Slash);
    run(s, w, def.recovery * w.combo_earliest + 0.05f);
    EXPECT_TRUE(s.phase == CombatPhase::Windup);
    EXPECT_EQ(s.combo, 1);
    EXPECT_TRUE(s.mirrored);                     // second slash comes back the other way
    EXPECT_NEAR(s.phase_duration, def.combo_windup, 1e-4f);

    // a press far too early in the windup is forgotten before it could chain
    combat_request_attack(s, AttackType::Stab);
    run(s, w, w.buffer_window + 0.05f);
    EXPECT_EQ(s.buffered, -1);
    return true;
}

DELVE_TEST(combat_turning_and_movement_are_slowest_during_release) {
    WeaponDef w = greatsword_def();
    CombatState s;
    EXPECT_NEAR(combat_move_scale(s, w), 1.0f, 1e-6f);
    s.armed = true;
    float idle_turn = combat_turn_rate(s, w);
    s.phase = CombatPhase::Windup;
    float windup_turn = combat_turn_rate(s, w);
    s.phase = CombatPhase::Release;
    float release_turn = combat_turn_rate(s, w);
    EXPECT_TRUE(idle_turn > windup_turn && windup_turn > release_turn);
    EXPECT_TRUE(combat_move_scale(s, w) < 1.0f);
    return true;
}

DELVE_TEST(combat_weapon_pose_is_valid_and_continuous_through_an_attack) {
    WeaponDef w = greatsword_def();
    for (int a = 0; a < kAttackTypeCount; ++a) {
        CombatState s;
        s.armed = true;
        combat_request_attack(s, (AttackType)a);
        WeaponPose prev = combat_weapon_pose(s);
        EXPECT_TRUE(pose_ok(prev));
        float worst = 0.0f;
        for (int i = 0; i < 240; ++i) {
            combat_tick(s, w, 1.0f / 60.0f);
            WeaponPose p = combat_weapon_pose(s);
            EXPECT_TRUE(pose_ok(p));
            worst = std::max(worst, glm::length(p.grip - prev.grip));
            prev = p;
        }
        EXPECT_TRUE(worst < 0.12f);              // no teleporting between phases
        EXPECT_TRUE(s.phase == CombatPhase::Idle);
    }
    // the tip really travels: a slash sweeps from the right side to the left
    WeaponPose start = combat_release_pose(AttackType::Slash, 0.0f, false);
    WeaponPose end   = combat_release_pose(AttackType::Slash, 1.0f, false);
    EXPECT_TRUE(start.dir.x < -0.5f && end.dir.x > 0.5f);
    WeaponPose mirrored = combat_release_pose(AttackType::Slash, 0.0f, true);
    EXPECT_NEAR(mirrored.dir.x, -start.dir.x, 1e-5f);
    // an overhead ends pointing forward and down; a stab reaches forward
    WeaponPose chop = combat_release_pose(AttackType::Overhead, 1.0f, false);
    EXPECT_TRUE(chop.dir.z > 0.5f && chop.dir.y < 0.0f);
    EXPECT_TRUE(combat_release_pose(AttackType::Stab, 1.0f, false).grip.z >
                combat_release_pose(AttackType::Stab, 0.0f, false).grip.z + 0.4f);
    return true;
}

DELVE_TEST(greatsword_mesh_is_a_valid_rigid_prop) {
    PropMesh m = build_greatsword(1.40f);
    EXPECT_TRUE(m.vertices.size() > 100);
    EXPECT_EQ(m.indices.size() % 3, (size_t)0);
    float lo = 1e9f, hi = -1e9f, wide = 0.0f;
    for (const SkinnedVertex &v : m.vertices) {
        EXPECT_NEAR(glm::length(v.normal), 1.0f, 1e-3f);
        EXPECT_NEAR(v.weights[0] + v.weights[1] + v.weights[2] + v.weights[3], 0.0f, 1e-6f);
        lo = std::min(lo, v.position.y);
        hi = std::max(hi, v.position.y);
        wide = std::max(wide, std::fabs(v.position.x));
    }
    for (uint32_t idx : m.indices) EXPECT_TRUE(idx < m.vertices.size());
    EXPECT_NEAR(hi - lo, 1.40f, 0.02f);
    EXPECT_TRUE(lo < -0.15f && wide > 0.12f && wide < 0.25f);   // hilt below the hands, a crossguard
    return true;
}

DELVE_TEST(combat_blade_sweep_hits_what_the_swing_passes_through) {
    WeaponDef w = greatsword_def();
    const glm::vec3 origin(10.0f, 5.0f, 2.0f);
    const float facing = 0.7f;
    const glm::vec3 fwd(std::cos(facing), std::sin(facing), 0.0f);

    auto capsule_at = [&](const glm::vec3 &feet) {
        return HitCapsule{feet + glm::vec3(0, 0, 0.3f), feet + glm::vec3(0, 0, 1.6f), 0.3f};
    };
    HitCapsule ahead  = capsule_at(origin + fwd * 1.3f);
    HitCapsule behind = capsule_at(origin - fwd * 1.3f);
    HitCapsule far    = capsule_at(origin + fwd * 4.0f);
    HitCapsule above  = capsule_at(origin + fwd * 1.3f + glm::vec3(0, 0, 4.0f));

    for (int a = 0; a < kAttackTypeCount; ++a) {
        bool hit_ahead = false, hit_behind = false, hit_far = false, hit_above = false;
        BladeSegment prev = combat_blade_segment(combat_release_pose((AttackType)a, 0.0f, false), w, origin, facing, 1.0f, 1.0f);
        // coarse steps on purpose: the sweep has to cover the gaps between ticks
        for (int i = 1; i <= 5; ++i) {
            BladeSegment cur = combat_blade_segment(combat_release_pose((AttackType)a, i / 5.0f, false), w, origin, facing, 1.0f, 1.0f);
            hit_ahead  |= combat_sweep_capsule(prev, cur, ahead, w.blade_radius).hit;
            hit_behind |= combat_sweep_capsule(prev, cur, behind, w.blade_radius).hit;
            hit_far    |= combat_sweep_capsule(prev, cur, far, w.blade_radius).hit;
            hit_above  |= combat_sweep_capsule(prev, cur, above, w.blade_radius).hit;
            prev = cur;
        }
        EXPECT_TRUE(hit_ahead);
        EXPECT_TRUE(!hit_behind);
        EXPECT_TRUE(!hit_far);
        EXPECT_TRUE(!hit_above);
    }

    // a stationary blade lying across the target still counts, and reports where
    BladeSegment across{glm::vec3(-1, 0, 1), glm::vec3(1, 0, 1)};
    HitResult r = combat_sweep_capsule(across, across, capsule_at(glm::vec3(0.5f, 0.1f, 0.0f)), 0.05f);
    EXPECT_TRUE(r.hit);
    EXPECT_TRUE(r.along > 0.5f && r.along < 1.0f);
    return true;
}

DELVE_TEST(combat_blade_is_only_live_in_release_and_hitstop_holds_the_swing) {
    WeaponDef w = greatsword_def();
    CombatState s;
    s.armed = true;
    EXPECT_TRUE(!combat_blade_active(s));
    int serial = s.attack_serial;
    combat_request_attack(s, AttackType::Slash);
    combat_tick(s, w, 1.0f / 60.0f);
    EXPECT_TRUE(s.attack_serial != serial);       // every attack is a fresh swing
    EXPECT_TRUE(!combat_blade_active(s));         // windup cannot hit
    run(s, w, w.attacks[0].windup + 0.05f);
    EXPECT_TRUE(combat_blade_active(s));

    float before = s.phase_time;
    combat_apply_hitstop(s, 0.1f);
    for (int i = 0; i < 5; ++i) combat_tick(s, w, 1.0f / 60.0f);
    EXPECT_NEAR(s.phase_time, before, 1e-6f);     // held
    for (int i = 0; i < 5; ++i) combat_tick(s, w, 1.0f / 60.0f);
    EXPECT_TRUE(s.phase_time > before);           // and released
    run(s, w, 2.0f);
    EXPECT_TRUE(!combat_blade_active(s));
    return true;
}

DELVE_TEST(training_dummy_mesh_stands_on_the_ground) {
    PropMesh m = build_training_dummy();
    EXPECT_TRUE(m.vertices.size() > 200);
    float lo = 1e9f, hi = -1e9f;
    for (const SkinnedVertex &v : m.vertices) {
        EXPECT_NEAR(glm::length(v.normal), 1.0f, 1e-3f);
        lo = std::min(lo, v.position.z);
        hi = std::max(hi, v.position.z);
    }
    for (uint32_t idx : m.indices) EXPECT_TRUE(idx < m.vertices.size());
    EXPECT_NEAR(lo, 0.0f, 1e-4f);
    EXPECT_TRUE(hi > 1.6f && hi < 2.0f);
    return true;
}

static CombatState blocking_defender(const WeaponDef &w) {
    CombatState d;
    d.armed = true;
    combat_set_block(d, true);
    run(d, w, w.block_raise + 0.05f);
    return d;
}

DELVE_TEST(combat_block_needs_raise_time_and_must_face_the_attacker) {
    WeaponDef w = greatsword_def();
    CombatState d;
    d.armed = true;
    combat_set_block(d, true);
    combat_tick(d, w, 1.0f / 60.0f);
    EXPECT_TRUE(d.phase == CombatPhase::Block);
    EXPECT_TRUE(!combat_is_blocking(d, w));               // still coming up
    run(d, w, w.block_raise + 0.05f);
    EXPECT_TRUE(combat_is_blocking(d, w));
    EXPECT_TRUE(combat_move_scale(d, w) < 0.8f);

    IncomingAttack front;                                 // defender faces +x, attacker at +x
    front.bearing = 0.2f; front.damage = 40.0f; front.block_drain = 15.0f;
    EXPECT_TRUE(combat_receive_attack(d, w, 0.0f, front) == DefenseResult::Blocked);
    EXPECT_NEAR(d.health, 100.0f, 1e-4f);
    EXPECT_NEAR(d.stamina, 85.0f, 1e-3f);

    IncomingAttack flank = front;                         // from behind: straight through
    flank.bearing = 2.8f;
    EXPECT_TRUE(combat_receive_attack(d, w, 0.0f, flank) == DefenseResult::Hit);
    EXPECT_NEAR(d.health, 60.0f, 1e-4f);
    EXPECT_TRUE(d.phase == CombatPhase::HitStun);

    // hitstun locks out attacks but the guard can come straight back up
    combat_tick(d, w, 1.0f / 60.0f);
    EXPECT_TRUE(d.phase == CombatPhase::Block);

    combat_set_block(d, false);
    run(d, w, 0.1f);
    EXPECT_TRUE(d.phase == CombatPhase::Idle && !combat_is_blocking(d, w));
    return true;
}

DELVE_TEST(combat_stamina_pays_for_blocks_and_misses_and_runs_out_into_a_disarm) {
    WeaponDef w = greatsword_def();

    // a swing at nothing costs stamina; one that connects is free
    CombatState a;
    a.armed = true;
    combat_request_attack(a, AttackType::Slash);
    run(a, w, 2.5f);
    EXPECT_NEAR(a.stamina, 100.0f - w.miss_cost + w.stamina_regen * 0.0f, 16.0f);
    EXPECT_TRUE(a.stamina < 100.0f || a.since_spend > w.regen_delay);
    CombatState b;
    b.armed = true;
    combat_request_attack(b, AttackType::Slash);
    run(b, w, w.attacks[0].windup + 0.1f);
    combat_attack_landed(b);
    float before = b.stamina;
    run(b, w, 0.5f);
    EXPECT_NEAR(b.stamina, before, 1e-4f);

    // no regeneration behind the guard, and turtling ends with the weapon gone
    CombatState d = blocking_defender(w);
    d.stamina = 50.0f; d.since_spend = 5.0f;
    run(d, w, 2.0f);
    EXPECT_NEAR(d.stamina, 50.0f, 1e-4f);
    IncomingAttack heavy;
    heavy.block_drain = 22.0f; heavy.type = AttackType::Overhead;
    d.stamina = 100.0f;
    int blocks = 0;
    DefenseResult res = DefenseResult::Blocked;
    while (res == DefenseResult::Blocked && blocks < 20) {
        res = combat_receive_attack(d, w, 0.0f, heavy);
        if (res == DefenseResult::Blocked) blocks++;
        run(d, w, 0.7f);                                 // let the riposte window lapse
    }
    EXPECT_TRUE(res == DefenseResult::Disarmed);
    EXPECT_TRUE(blocks >= 4 && blocks <= 8);             // the report's 5-8 hit time limit
    EXPECT_TRUE(!d.armed);
    EXPECT_NEAR(d.health, 100.0f, 1e-4f);

    // out of the fight, it comes back after the delay
    CombatState r;
    r.stamina = 20.0f; r.since_spend = 0.0f;
    run(r, w, w.regen_delay * 0.9f);
    EXPECT_NEAR(r.stamina, 20.0f, 1e-3f);
    run(r, w, 2.0f);
    EXPECT_TRUE(r.stamina > 40.0f);
    return true;
}

DELVE_TEST(combat_riposte_is_fast_guarded_and_only_follows_a_block) {
    WeaponDef w = greatsword_def();
    IncomingAttack in;
    in.type = AttackType::Overhead;

    CombatState d = blocking_defender(w);
    EXPECT_TRUE(combat_receive_attack(d, w, 0.0f, in) == DefenseResult::Blocked);
    EXPECT_TRUE(d.riposte_timer > 0.0f);
    combat_request_attack(d, AttackType::Slash);
    combat_tick(d, w, 1.0f / 60.0f);
    EXPECT_TRUE(d.phase == CombatPhase::Windup && d.kind == AttackKind::Riposte);
    EXPECT_NEAR(d.phase_duration, w.riposte_windup, 1e-4f);
    EXPECT_TRUE(w.riposte_windup < w.attacks[0].combo_windup);
    // the riposte comes out before the blocked attacker has recovered
    EXPECT_TRUE(w.riposte_windup + w.attacks[0].release <
                w.attacks[(int)in.type].recovery * w.blocked_recovery_scale);
    // and its windup still stops a second attacker
    EXPECT_TRUE(combat_is_blocking(d, w));
    EXPECT_TRUE(combat_receive_attack(d, w, 0.0f, in) == DefenseResult::Blocked);
    EXPECT_TRUE(d.phase == CombatPhase::Windup);
    run(d, w, w.riposte_windup + 0.02f);
    EXPECT_TRUE(d.phase == CombatPhase::Release && !combat_is_blocking(d, w));

    // wait too long and it is an ordinary attack, with no protection
    CombatState slow = blocking_defender(w);
    combat_receive_attack(slow, w, 0.0f, in);
    combat_set_block(slow, false);
    run(slow, w, w.riposte_window + 0.2f);
    combat_request_attack(slow, AttackType::Slash);
    combat_tick(slow, w, 1.0f / 60.0f);
    EXPECT_TRUE(slow.phase == CombatPhase::Windup && slow.kind == AttackKind::Fresh);
    EXPECT_TRUE(!combat_is_blocking(slow, w));

    // the blocked attacker is stopped and recovers for longer
    CombatState att;
    att.armed = true;
    combat_request_attack(att, AttackType::Overhead);
    run(att, w, w.attacks[1].windup + 0.05f);
    combat_attack_blocked(att, w);
    EXPECT_TRUE(att.phase == CombatPhase::Recovery);
    EXPECT_NEAR(att.phase_duration, w.attacks[1].recovery * w.blocked_recovery_scale, 1e-4f);
    float stamina = att.stamina;
    run(att, w, 0.3f);
    EXPECT_NEAR(att.stamina, stamina, 1e-4f);            // blocked is not a miss
    return true;
}

DELVE_TEST(combat_counter_needs_the_matching_attack_and_refunds_the_block) {
    WeaponDef w = greatsword_def();
    IncomingAttack in;
    in.type = AttackType::Stab; in.block_drain = 12.0f;

    CombatState d = blocking_defender(w);
    combat_request_attack(d, AttackType::Stab);          // read it right, just before impact
    run(d, w, w.counter_window * 0.5f);
    EXPECT_TRUE(d.phase == CombatPhase::Block);          // the press waits behind the guard
    EXPECT_TRUE(combat_receive_attack(d, w, 0.0f, in) == DefenseResult::Countered);
    EXPECT_NEAR(d.stamina, 100.0f, 1e-4f);
    EXPECT_TRUE(d.phase == CombatPhase::Windup && d.kind == AttackKind::Counter);
    EXPECT_TRUE(d.attack == AttackType::Stab);
    EXPECT_NEAR(d.phase_duration, w.counter_windup, 1e-4f);
    EXPECT_TRUE(w.counter_windup < w.riposte_windup);

    CombatState wrong = blocking_defender(w);            // wrong read: just a paid riposte
    combat_request_attack(wrong, AttackType::Slash);
    run(wrong, w, w.counter_window * 0.5f);
    EXPECT_TRUE(combat_receive_attack(wrong, w, 0.0f, in) == DefenseResult::Blocked);
    EXPECT_NEAR(wrong.stamina, 88.0f, 1e-3f);
    EXPECT_TRUE(wrong.kind == AttackKind::Riposte && wrong.attack == AttackType::Slash);

    CombatState none = blocking_defender(w);             // nothing arrives: it becomes a normal attack
    combat_request_attack(none, AttackType::Stab);
    run(none, w, w.counter_window + 0.05f);
    EXPECT_TRUE(none.phase == CombatPhase::Windup && none.kind == AttackKind::Fresh);
    return true;
}
