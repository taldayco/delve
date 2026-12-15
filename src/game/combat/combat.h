#pragma once
#include <glm/glm.hpp>

// Melee combat state machine. Pure data and math: no engine, input or animation calls,
// so it can run headless in tests. Animation follows this state; it never drives it.

enum class AttackType : int { Slash = 0, Overhead = 1, Stab = 2 };
enum class CombatPhase : int { Idle = 0, Windup = 1, Release = 2, Recovery = 3, Block = 4, HitStun = 5 };
// How an attack began: fresh, chained out of a recovery, or as the reward for a block.
enum class AttackKind : int { Fresh = 0, Combo = 1, Riposte = 2, Counter = 3 };
enum class DefenseResult : int { Hit = 0, Blocked = 1, Countered = 2, Disarmed = 3 };
constexpr int kAttackTypeCount = 3;
constexpr int kCombatPhaseCount = 6;

struct AttackDef {
    float windup       = 0.45f; // seconds
    float release      = 0.35f;
    float recovery     = 0.55f;
    float combo_windup = 0.35f; // windup when chained out of a recovery
    float damage       = 40.0f;
    float block_drain  = 15.0f; // stamina it costs a defender to block this
};

struct WeaponDef {
    float     length = 1.40f;                    // pommel to tip, metres
    float     blade_start  = 0.19f;              // from the hilt centre to where the edge begins
    float     blade_end    = 1.20f;              // from the hilt centre to the point
    float     blade_radius = 0.05f;
    float     hitstop      = 0.07f;              // seconds the swing sticks on a hit
    AttackDef attacks[kAttackTypeCount];
    float     turn_rate[kCombatPhaseCount]  = {12.0f, 6.0f, 2.2f, 4.0f, 3.5f, 5.0f}; // rad/s facing cap
    float     move_scale[kCombatPhaseCount] = {1.0f, 0.8f, 0.55f, 0.65f, 0.5f, 0.4f};

    // defence
    float     block_raise      = 0.10f;  // seconds from pressing block to it working
    float     block_half_angle = 1.13f;  // radians either side of facing that a block covers (~65 deg)
    float     block_from_recovery = 0.5f; // fraction of a recovery after which block is allowed
    float     riposte_window   = 0.60f;  // seconds after a block in which an attack is a riposte
    float     riposte_windup   = 0.24f;
    float     counter_window   = 0.20f;  // attack of the matching type this soon before the block
    float     counter_windup   = 0.16f;
    float     blocked_recovery_scale = 1.35f; // a blocked attack recovers this much longer
    float     hitstun          = 0.40f;

    // stamina (pool of 100)
    float     max_stamina   = 100.0f;
    float     miss_cost     = 10.0f;
    float     stamina_regen = 15.0f;     // per second...
    float     regen_delay   = 1.0f;      // ...after this long without spending, never while blocking
    float     max_health    = 100.0f;
    float     buffer_window  = 0.35f; // how long a pressed attack stays queued
    float     combo_earliest = 0.35f; // fraction of recovery before a queued attack chains
};

WeaponDef greatsword_def();

// Where the weapon is, in character space: metres for a 1.78 m character, +X to the
// character's left, +Y up, +Z the way the character is aiming.
struct WeaponPose {
    glm::vec3 grip{0.0f};          // centre of the hilt
    glm::vec3 dir{0.0f, 1.0f, 0.0f}; // pommel -> tip
    glm::vec3 edge{0.0f, 0.0f, 1.0f}; // leading edge
    float     twist = 0.0f;        // torso yaw, + = toward the left
    float     lean  = 0.0f;        // torso pitch, + = forward
};

struct CombatState {
    bool        armed = false;
    CombatPhase phase = CombatPhase::Idle;
    AttackType  attack = AttackType::Slash;
    float       phase_time = 0.0f;
    float       phase_duration = 0.0f;
    int         buffered = -1;        // queued AttackType, or -1
    float       buffered_age = 0.0f;
    bool        mirrored = false;     // slash from the left instead of the right
    int         combo = 0;
    float       idle_time = 0.0f;
    float       armed_blend = 0.0f;   // 0 = hands free, 1 = both hands on the weapon
    WeaponPose  from{};               // pose the current blend started from
    bool        frozen = false;       // debug: hold the current phase and time
    int         attack_serial = 0;    // distinct per attack, so a target is hit once per swing
    AttackKind  kind = AttackKind::Fresh;
    bool        guarded = false;      // this windup still blocks (riposte and counter)
    bool        connected = false;    // the current attack hit or was blocked (so it is not a miss)
    bool        block_held = false;   // input: the block button is down
    float       riposte_timer = 0.0f; // > 0: the next attack is a riposte
    float       stamina = 100.0f;
    float       since_spend = 10.0f;  // seconds since stamina was last spent
    float       health = 100.0f;
    float       settle = 1.0f;        // seconds since returning to idle, for easing the weapon home
    float       impact = 0.0f;        // 1 on a block or a hit taken, fades: feedback only
    DefenseResult last_defense = DefenseResult::Hit;
    int         blocks = 0, counters = 0, ripostes = 0, hits_taken = 0;
    float       hitstop = 0.0f;       // remaining seconds the phase clock is held after a hit
    glm::vec3   prev_blade_base{0.0f}, prev_blade_tip{0.0f}; // last tick's blade, for sweeping
    bool        blade_valid = false;
};

// Hit detection works in "combat space": world x/y, and heights in the same units as x/y
// (so a terrain height is divided by the iso squash before it gets here).
struct BladeSegment { glm::vec3 base{0.0f}, tip{0.0f}; };
struct HitCapsule   { glm::vec3 a{0.0f}, b{0.0f}; float radius = 0.3f; };
struct HitResult {
    bool      hit = false;
    glm::vec3 point{0.0f};   // on the blade
    glm::vec3 motion{0.0f};  // how the blade was moving there (not normalised)
    float     along = 0.0f;  // 0 = by the guard, 1 = the point
};

bool combat_blade_active(const CombatState &s);
// `origin` is the character's feet, `body_scale` converts pose metres to world units and
// `weapon_scale` does the same for the weapon's own dimensions.
BladeSegment combat_blade_segment(const WeaponPose &pose, const WeaponDef &w, const glm::vec3 &origin,
                                  float facing, float body_scale, float weapon_scale);
// Sweeps the blade from where it was to where it is and reports the first contact.
HitResult combat_sweep_capsule(const BladeSegment &from, const BladeSegment &to,
                               const HitCapsule &target, float blade_radius);
void combat_apply_hitstop(CombatState &s, float seconds);

void combat_request_attack(CombatState &s, AttackType type);
void combat_set_block(CombatState &s, bool held);
// True while an incoming attack from the front would be stopped.
bool combat_is_blocking(const CombatState &s, const WeaponDef &w);

struct IncomingAttack {
    AttackType type = AttackType::Slash;
    float damage = 40.0f;
    float block_drain = 15.0f;
    float bearing = 0.0f;   // world angle from the defender to the attacker
};
// Resolves an attack arriving at `defender`: blocked if the defender is blocking and faces
// the attacker, otherwise a hit. Applies stamina, health, hitstun, riposte and counter.
DefenseResult combat_receive_attack(CombatState &defender, const WeaponDef &w, float defender_facing,
                                    const IncomingAttack &attack);
// Tell the attacker how its swing ended.
void combat_attack_landed(CombatState &attacker);
void combat_attack_blocked(CombatState &attacker, const WeaponDef &w);
// Interrupts whatever the character was doing (a hit that is not resolved through
// combat_receive_attack, e.g. on a target with no defence).
void combat_apply_hitstun(CombatState &s, const WeaponDef &w);
void combat_tick(CombatState &s, const WeaponDef &w, float dt);

float combat_turn_rate(const CombatState &s, const WeaponDef &w);
float combat_move_scale(const CombatState &s, const WeaponDef &w);
float combat_phase_progress(const CombatState &s);

WeaponPose combat_guard_pose(float idle_time);
WeaponPose combat_block_pose();
// The release sweep of an attack, u in [0, 1]. u = 0 is also its windup pose.
WeaponPose combat_release_pose(AttackType type, float u, bool mirrored);
WeaponPose combat_weapon_pose(const CombatState &s);
