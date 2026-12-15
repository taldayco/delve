#include "combat/combat.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kPi = 3.14159265358979f;

float ease(float u) {
    u = std::clamp(u, 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

glm::vec3 safe_normalize(const glm::vec3 &v, const glm::vec3 &fallback) {
    float len = glm::length(v);
    return len > 1e-6f ? v / len : fallback;
}

glm::vec3 blend_dir(const glm::vec3 &a, const glm::vec3 &b, float t) {
    float c = std::clamp(glm::dot(a, b), -1.0f, 1.0f);
    float ang = std::acos(c);
    if (ang < 1e-3f) return safe_normalize(glm::mix(a, b, t), b);
    if (ang > kPi - 1e-2f) {
        // opposite directions: swing through "up" rather than collapsing through zero
        glm::vec3 mid = safe_normalize(glm::vec3(0.0f, 1.0f, 0.0f) - a * a.y, glm::vec3(0, 0, 1));
        return t < 0.5f ? blend_dir(a, mid, t * 2.0f) : blend_dir(mid, b, t * 2.0f - 1.0f);
    }
    float sa = std::sin(ang);
    return safe_normalize(a * (std::sin((1.0f - t) * ang) / sa) + b * (std::sin(t * ang) / sa), b);
}

WeaponPose blend_pose(const WeaponPose &a, const WeaponPose &b, float t) {
    WeaponPose out;
    out.grip  = glm::mix(a.grip, b.grip, t);
    out.dir   = blend_dir(a.dir, b.dir, t);
    out.edge  = blend_dir(a.edge, b.edge, t);
    out.twist = glm::mix(a.twist, b.twist, t);
    out.lean  = glm::mix(a.lean, b.lean, t);
    out.edge  = safe_normalize(out.edge - out.dir * glm::dot(out.edge, out.dir), b.edge);
    return out;
}

void finish(WeaponPose &p, bool mirrored) {
    if (mirrored) {
        p.grip.x = -p.grip.x;
        p.dir.x  = -p.dir.x;
        p.edge.x = -p.edge.x;
        p.twist  = -p.twist;
    }
    p.dir  = safe_normalize(p.dir, glm::vec3(0, 1, 0));
    p.edge = safe_normalize(p.edge - p.dir * glm::dot(p.edge, p.dir), glm::vec3(0, 0, 1));
}

void enter(CombatState &s, CombatPhase phase, float duration) {
    s.from           = combat_weapon_pose(s);
    s.phase          = phase;
    s.phase_time     = 0.0f;
    s.phase_duration = std::max(duration, 1e-3f);
    s.settle         = 0.0f;
    if (phase != CombatPhase::Windup) s.guarded = false;
}

void spend(CombatState &s, float amount) {
    if (amount <= 0.0f) return;
    s.stamina     = std::max(0.0f, s.stamina - amount);
    s.since_spend = 0.0f;
}

void begin_attack(CombatState &s, const WeaponDef &w, AttackType next, AttackKind kind) {
    const AttackDef &def = w.attacks[(int)next];
    float duration = def.windup;
    if (kind == AttackKind::Combo)   duration = def.combo_windup;
    if (kind == AttackKind::Riposte) duration = w.riposte_windup;
    if (kind == AttackKind::Counter) duration = w.counter_windup;
    // chained slashes come back the other way
    bool mirror = kind == AttackKind::Combo && next == AttackType::Slash &&
                  s.attack == AttackType::Slash && !s.mirrored;
    enter(s, CombatPhase::Windup, duration);
    s.attack    = next;
    s.kind      = kind;
    s.mirrored  = mirror;
    s.combo     = kind == AttackKind::Combo ? s.combo + 1 : 0;
    s.guarded   = kind == AttackKind::Riposte || kind == AttackKind::Counter;
    s.connected = false;
    s.buffered  = -1;
    s.riposte_timer = 0.0f;
    if (kind == AttackKind::Riposte) s.ripostes++;
    ++s.attack_serial;
}
} // namespace

WeaponDef greatsword_def() {
    WeaponDef w;
    w.length = 1.40f;
    w.attacks[(int)AttackType::Slash]    = {0.45f, 0.36f, 0.60f, 0.36f, 40.0f, 15.0f};
    w.attacks[(int)AttackType::Overhead] = {0.55f, 0.30f, 0.65f, 0.42f, 60.0f, 22.0f};
    w.attacks[(int)AttackType::Stab]     = {0.38f, 0.26f, 0.50f, 0.30f, 35.0f, 12.0f};
    return w;
}

void combat_request_attack(CombatState &s, AttackType type) {
    if (!s.armed) return;
    s.buffered     = (int)type;
    s.buffered_age = 0.0f;
}

float combat_phase_progress(const CombatState &s) {
    if (s.phase == CombatPhase::Idle || s.phase_duration <= 0.0f) return 0.0f;
    return std::clamp(s.phase_time / s.phase_duration, 0.0f, 1.0f);
}

float combat_turn_rate(const CombatState &s, const WeaponDef &w) {
    return w.turn_rate[s.armed ? (int)s.phase : 0];
}

float combat_move_scale(const CombatState &s, const WeaponDef &w) {
    return s.armed ? w.move_scale[(int)s.phase] : 1.0f;
}

void combat_set_block(CombatState &s, bool held) {
    s.block_held = held && s.armed;
}

bool combat_is_blocking(const CombatState &s, const WeaponDef &w) {
    if (!s.armed) return false;
    if (s.phase == CombatPhase::Block) return s.phase_time >= w.block_raise;
    return s.phase == CombatPhase::Windup && s.guarded;
}

void combat_tick(CombatState &s, const WeaponDef &w, float dt) {
    if (dt <= 0.0f) return;
    s.idle_time += dt;
    s.settle    += dt;
    s.impact     = std::max(0.0f, s.impact - dt * 5.0f);
    s.armed_blend = std::clamp(s.armed_blend + (s.armed ? dt : -dt) * 4.0f, 0.0f, 1.0f);

    // stamina comes back after a pause, and never while the guard is up
    s.since_spend += dt;
    if (s.since_spend >= w.regen_delay && s.phase != CombatPhase::Block)
        s.stamina = std::min(w.max_stamina, s.stamina + w.stamina_regen * dt);

    if (!s.armed) {
        s.phase = CombatPhase::Idle;
        s.buffered = -1;
        s.combo = 0;
        s.mirrored = false;
        s.hitstop = 0.0f;
        s.block_held = false;
        s.guarded = false;
        s.riposte_timer = 0.0f;
        return;
    }
    if (s.frozen) return;
    if (s.hitstop > 0.0f) {
        // the blade has bitten: hold the swing for a moment (presses still queue)
        s.hitstop -= dt;
        return;
    }

    s.riposte_timer = std::max(0.0f, s.riposte_timer - dt);
    if (s.buffered >= 0) {
        s.buffered_age += dt;
        if (s.buffered_age > w.buffer_window) s.buffered = -1;
    }

    auto raise_block = [&]() {
        enter(s, CombatPhase::Block, w.block_raise);
        s.combo = 0;
        s.mirrored = false;
    };
    auto opening_kind = [&]() { return s.riposte_timer > 0.0f ? AttackKind::Riposte : AttackKind::Fresh; };

    if (s.phase != CombatPhase::Idle) s.phase_time += dt;
    const AttackDef &def = w.attacks[(int)s.attack];
    switch (s.phase) {
        case CombatPhase::Idle:
            if (s.buffered >= 0)   begin_attack(s, w, (AttackType)s.buffered, opening_kind());
            else if (s.block_held) raise_block();
            break;
        case CombatPhase::Windup:
            if (s.phase_time >= s.phase_duration) enter(s, CombatPhase::Release, def.release);
            break;
        case CombatPhase::Release:
            if (s.phase_time >= s.phase_duration) {
                if (!s.connected) spend(s, w.miss_cost);   // swinging at air is what costs
                enter(s, CombatPhase::Recovery, def.recovery);
            }
            break;
        case CombatPhase::Recovery:
            if (s.block_held && s.buffered < 0 && s.phase_time >= s.phase_duration * w.block_from_recovery) {
                raise_block();
            } else if (s.buffered >= 0 && s.phase_time >= s.phase_duration * w.combo_earliest) {
                begin_attack(s, w, (AttackType)s.buffered, AttackKind::Combo);
            } else if (s.phase_time >= s.phase_duration) {
                enter(s, CombatPhase::Idle, 0.0f);
                s.combo = 0;
                s.mirrored = false;
            }
            break;
        case CombatPhase::Block:
            // An attack pressed behind the guard waits a moment: if a matching blow lands
            // on the block inside that moment it becomes a counter (see receive_attack).
            if (s.buffered >= 0 && (s.riposte_timer > 0.0f || s.buffered_age >= w.counter_window))
                begin_attack(s, w, (AttackType)s.buffered, opening_kind());
            else if (!s.block_held && s.buffered < 0)
                enter(s, CombatPhase::Idle, 0.0f);
            break;
        case CombatPhase::HitStun:
            // attacks are locked out, but the guard can still come up
            if (s.block_held)                          raise_block();
            else if (s.phase_time >= s.phase_duration) enter(s, CombatPhase::Idle, 0.0f);
            break;
    }
}

DefenseResult combat_receive_attack(CombatState &d, const WeaponDef &w, float defender_facing,
                                    const IncomingAttack &attack) {
    float off = attack.bearing - defender_facing;
    while (off >  kPi) off -= 2.0f * kPi;
    while (off < -kPi) off += 2.0f * kPi;
    const bool covered = combat_is_blocking(d, w) && std::fabs(off) <= w.block_half_angle;
    d.impact = 1.0f;

    if (!covered) {
        d.health = std::max(0.0f, d.health - attack.damage);
        d.hits_taken++;
        combat_apply_hitstun(d, w);
        return d.last_defense = DefenseResult::Hit;
    }

    // A matching attack pressed just before the blow lands is a counter: free, and faster.
    const bool pressed = d.phase == CombatPhase::Block && d.buffered >= 0;
    const bool counter = pressed && d.buffered == (int)attack.type && d.buffered_age <= w.counter_window;
    if (!counter) {
        if (d.stamina <= 0.0f || d.stamina < attack.block_drain * 0.5f) {
            // nothing left to hold the weapon with: it is knocked away
            spend(d, attack.block_drain);
            d.armed = false;
            d.phase = CombatPhase::Idle;
            d.buffered = -1;
            d.block_held = false;
            d.guarded = false;
            return d.last_defense = DefenseResult::Disarmed;
        }
        spend(d, attack.block_drain);
    }
    d.blocks++;
    d.since_spend = 0.0f;

    if (counter) {
        d.counters++;
        begin_attack(d, w, attack.type, AttackKind::Counter);
        return d.last_defense = DefenseResult::Countered;
    }
    if (pressed) {
        begin_attack(d, w, (AttackType)d.buffered, AttackKind::Riposte);
    } else if (d.phase == CombatPhase::Block) {
        d.riposte_timer = w.riposte_window;
    }
    return d.last_defense = DefenseResult::Blocked;
}

void combat_attack_landed(CombatState &attacker) {
    attacker.connected = true;
}

void combat_attack_blocked(CombatState &attacker, const WeaponDef &w) {
    attacker.connected = true;
    if (attacker.phase != CombatPhase::Release && attacker.phase != CombatPhase::Windup) return;
    // the swing stops dead on the guard and takes longer to recover than a hit would
    enter(attacker, CombatPhase::Recovery, w.attacks[(int)attacker.attack].recovery * w.blocked_recovery_scale);
    attacker.buffered = -1;
}

void combat_apply_hitstun(CombatState &s, const WeaponDef &w) {
    s.buffered = -1;
    s.combo = 0;
    s.mirrored = false;
    s.riposte_timer = 0.0f;
    if (!s.armed) return;
    enter(s, CombatPhase::HitStun, w.hitstun);
}

WeaponPose combat_block_pose() {
    // blade held high across the body, point up and to the left, flat toward the blow
    WeaponPose p;
    p.grip  = glm::vec3(-0.16f, 1.20f, 0.34f);
    p.dir   = glm::vec3(0.52f, 0.84f, 0.10f);
    p.edge  = glm::vec3(0.0f, 0.1f, 1.0f);
    p.twist = 0.10f;
    p.lean  = -0.04f;
    finish(p, false);
    return p;
}

WeaponPose combat_guard_pose(float idle_time) {
    WeaponPose p;
    p.grip  = glm::vec3(-0.11f, 1.02f + 0.010f * std::sin(idle_time * 1.9f), 0.27f);
    p.dir   = glm::vec3(0.20f + 0.025f * std::sin(idle_time * 1.3f), 0.82f, 0.52f);
    p.edge  = glm::vec3(0.0f, -0.4f, 1.0f);
    p.twist = -0.14f;
    p.lean  = 0.07f;
    finish(p, false);
    return p;
}

WeaponPose combat_release_pose(AttackType type, float u, bool mirrored) {
    float e = ease(u);
    WeaponPose p;
    switch (type) {
        case AttackType::Slash: {
            // horizontal sweep, measured from straight ahead: + = toward the right
            float a    = glm::radians(glm::mix(118.0f, -105.0f, e));
            float lift = (1.0f - e) * (1.0f - e);
            p.dir   = glm::vec3(-std::sin(a), -0.10f + 0.50f * lift, std::cos(a));
            p.grip  = glm::vec3(-0.20f * std::sin(a), 1.26f + 0.12f * lift, 0.17f + 0.15f * std::cos(a));
            p.edge  = glm::vec3(std::cos(a), 0.0f, std::sin(a));
            p.twist = glm::mix(-0.65f, 0.55f, e);
            p.lean  = 0.10f;
            break;
        }
        case AttackType::Overhead: {
            // vertical chop, measured from straight up: + = forward
            float th = glm::radians(glm::mix(-38.0f, 118.0f, e));
            float fw = std::sin(std::clamp(th, 0.0f, kPi * 0.5f));
            p.dir   = glm::vec3(0.0f, std::cos(th), std::sin(th));
            p.grip  = glm::vec3(-0.04f, glm::mix(1.70f, 1.02f, std::pow(e, 1.2f)), 0.14f + 0.26f * fw);
            p.edge  = glm::vec3(0.0f, -std::sin(th), std::cos(th));
            p.twist = 0.0f;
            p.lean  = glm::mix(-0.18f, 0.38f, e);
            break;
        }
        case AttackType::Stab: {
            p.grip  = glm::mix(glm::vec3(-0.21f, 1.16f, -0.02f), glm::vec3(-0.04f, 1.30f, 0.56f), e);
            p.dir   = glm::mix(glm::vec3(0.10f, 0.05f, 1.0f), glm::vec3(0.0f, -0.02f, 1.0f), e);
            p.edge  = glm::vec3(0.0f, -1.0f, 0.0f);
            p.twist = glm::mix(-0.48f, 0.30f, e);
            p.lean  = glm::mix(0.02f, 0.24f, e);
            break;
        }
    }
    finish(p, mirrored);
    return p;
}

WeaponPose combat_weapon_pose(const CombatState &s) {
    float u = combat_phase_progress(s);
    switch (s.phase) {
        case CombatPhase::Windup:
            return blend_pose(s.from, combat_release_pose(s.attack, 0.0f, s.mirrored), ease(u));
        case CombatPhase::Release:
            return combat_release_pose(s.attack, u, s.mirrored);
        case CombatPhase::Recovery:
            return blend_pose(s.from, combat_guard_pose(s.idle_time), ease(u));
        case CombatPhase::Block: {
            WeaponPose p = blend_pose(s.from, combat_block_pose(), ease(u));
            p.grip.z -= 0.05f * s.impact;          // the guard gives a little under a blow
            p.lean   -= 0.10f * s.impact;
            return p;
        }
        case CombatPhase::HitStun: {
            // knocked back, then gathering the weapon again
            WeaponPose p = combat_guard_pose(s.idle_time);
            float flinch = std::sin(u * kPi);
            p.grip += glm::vec3(0.06f, -0.10f, -0.12f) * flinch;
            p.lean  = glm::mix(p.lean, -0.30f, flinch);
            p.twist += 0.25f * flinch;
            return blend_pose(s.from, p, ease(std::min(u * 4.0f, 1.0f)));
        }
        default:
            // ease home from wherever the weapon was when the last state ended
            return blend_pose(s.from, combat_guard_pose(s.idle_time), ease(s.settle / 0.18f));
    }
}

bool combat_blade_active(const CombatState &s) {
    return s.armed && s.phase == CombatPhase::Release;
}

void combat_apply_hitstop(CombatState &s, float seconds) {
    s.hitstop = std::max(s.hitstop, seconds);
}

BladeSegment combat_blade_segment(const WeaponPose &pose, const WeaponDef &w, const glm::vec3 &origin,
                                  float facing, float body_scale, float weapon_scale) {
    const glm::vec3 fwd(std::cos(facing), std::sin(facing), 0.0f);
    const glm::vec3 left(-fwd.y, fwd.x, 0.0f);
    const glm::vec3 up(0.0f, 0.0f, 1.0f);
    auto to_world = [&](const glm::vec3 &v) { return left * v.x + up * v.y + fwd * v.z; };
    glm::vec3 grip = origin + to_world(pose.grip) * body_scale;
    glm::vec3 dir  = to_world(pose.dir);
    return {grip + dir * (w.blade_start * weapon_scale), grip + dir * (w.blade_end * weapon_scale)};
}

namespace {
// closest points between segments p1-q1 and p2-q2, as parameters s and t
float segment_distance(const glm::vec3 &p1, const glm::vec3 &q1, const glm::vec3 &p2,
                       const glm::vec3 &q2, float &s, float &t) {
    glm::vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    float a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r);
    if (a <= 1e-8f && e <= 1e-8f) { s = t = 0.0f; return glm::length(r); }
    if (a <= 1e-8f) {
        s = 0.0f; t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        float c = glm::dot(d1, r);
        if (e <= 1e-8f) {
            t = 0.0f; s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            float b = glm::dot(d1, d2), denom = a * e - b * b;
            s = denom > 1e-8f ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f)      { t = 0.0f; s = std::clamp(-c / a, 0.0f, 1.0f); }
            else if (t > 1.0f) { t = 1.0f; s = std::clamp((b - c) / a, 0.0f, 1.0f); }
        }
    }
    return glm::length((p1 + d1 * s) - (p2 + d2 * t));
}
} // namespace

HitResult combat_sweep_capsule(const BladeSegment &from, const BladeSegment &to,
                               const HitCapsule &target, float blade_radius) {
    HitResult out;
    // Enough in-between blades that the point cannot step over the target in one tick.
    float travel = std::max(glm::length(to.tip - from.tip), glm::length(to.base - from.base));
    float reach  = std::max(target.radius + blade_radius, 1e-3f);
    int steps = std::clamp((int)std::ceil(travel / (reach * 0.5f)), 1, 32);
    for (int i = 1; i <= steps; ++i) {
        float u = (float)i / (float)steps;
        glm::vec3 base = glm::mix(from.base, to.base, u), tip = glm::mix(from.tip, to.tip, u);
        float s = 0.0f, t = 0.0f;
        if (segment_distance(base, tip, target.a, target.b, s, t) <= reach) {
            out.hit    = true;
            out.along  = s;
            out.point  = base + (tip - base) * s;
            out.motion = glm::mix(to.base - from.base, to.tip - from.tip, s);
            return out;
        }
    }
    return out;
}
