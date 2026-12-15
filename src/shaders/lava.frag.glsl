#version 450

#include "tone.glsl"

layout(location = 0) in vec3 frag_color;
layout(location = 1) in vec3 frag_world;
layout(location = 2) flat in float frag_time;
layout(location = 3) in vec2 frag_wall;

layout(location = 0) out vec4 out_color;

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec4 hash42(vec2 p) {
    vec4 p4 = fract(vec4(p.xyxy) * vec4(0.1031, 0.1030, 0.0973, 0.1099));
    p4 += dot(p4, p4.wzxy + 33.33);
    return fract((p4.xxyz + p4.yzzw) * p4.zywx);
}

float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), f.x),
               mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), f.x), f.y);
}

float fbm3(vec2 p) {
    float s = 0.5 * vnoise(p);
    p = mat2(1.6, 1.2, -1.2, 1.6) * p + 7.3;
    s += 0.25 * vnoise(p);
    p = mat2(1.6, 1.2, -1.2, 1.6) * p + 3.1;
    s += 0.125 * vnoise(p);
    return s / 0.875;
}

// Raising a point by h in z looks the same on screen as sliding it this far in the plane.
const vec2 SCREEN_UP = vec2(-6.25, -6.25);

// Crust "height": high = cooled dark plate, low = molten channel.
float crust(vec2 p) {
    return fbm3(p * 1.15) * 0.75 + vnoise(p * 4.6 + 19.0) * 0.25;
}

vec3 heat_ramp(float t, vec3 molten) {
    vec3 cold  = vec3(0.012, 0.006, 0.005);
    vec3 ember = vec3(0.32, 0.025, 0.004);
    vec3 white = molten * vec3(1.30, 1.18, 1.0);
    if (t < 0.35) return mix(cold, ember, t / 0.35);
    if (t < 0.75) return mix(ember, molten, (t - 0.35) / 0.40);
    return mix(molten, white, (t - 0.75) / 0.25);
}

void main() {
    vec2  p = frag_world.xy;
    float t = frag_time;

    if (frag_wall.x >= 0.0) {
        // Side of the pool: a cooling curtain. Molten at the lip, crusting over as it
        // sinks, with bright veins sliding slowly downward.
        float depth = frag_wall.x;
        float along = p.x * 0.8660254 - p.y * 0.5 + (p.x + p.y) * 0.35;
        float sink  = depth * 9.0 - t * 0.22;
        float veins = fbm3(vec2(along * 3.2, sink * 0.55));
        float drip  = vnoise(vec2(along * 7.0, sink * 1.7 + 11.0));
        float lip   = exp(-depth * 16.0);
        float heat  = 0.16 + 0.62 * lip
                    + 0.50 * smoothstep(0.56, 0.74, veins) * exp(-depth * 2.2)
                    + 0.20 * smoothstep(0.70, 0.90, drip) * exp(-depth * 4.0);
        heat *= 0.85 + 0.30 * vnoise(vec2(along * 13.0, depth * 40.0));
        vec3 molten_w = to_linear(frag_color) * vec3(1.55, 1.18, 1.0);
        out_color = vec4(encode_output(heat_ramp(clamp(heat, 0.0, 1.0), molten_w)), 1.0);
        return;
    }

    // --- current: a slowly meandering direction field; the crust rides along it ---
    float ang  = vnoise(p * 0.11 + 4.0) * 6.2831853 * 1.5 + 0.6;
    vec2  flow = vec2(cos(ang), sin(ang));
    const float CYCLE = 14.0, REACH = 1.7;
    float ph0 = fract(t / CYCLE), ph1 = fract(t / CYCLE + 0.5);
    float c0  = crust(p - flow * ph0 * REACH);
    float c1  = crust(p - flow * ph1 * REACH + 37.0);
    float w0  = 1.0 - abs(2.0 * ph0 - 1.0);
    float h   = mix(c1, c0, w0);

    // dark cooled blotches, with glowing seams where they tear apart
    float plate = smoothstep(0.50, 0.63, h);
    float seam  = smoothstep(0.10, 0.0, abs(h - 0.50)) * 0.5;
    float churn = vnoise(p * 2.3 - flow * t * 0.35) * 0.5 + vnoise(p * 7.0 + flow * t * 0.2) * 0.2;

    float heat = 0.58 + 0.20 * churn + frag_world.z * 3.0;
    heat = mix(heat, 0.10 + 0.22 * vnoise(p * 9.0 + 5.0), plate * 0.92);
    heat += seam * (1.0 - plate) * 0.45;

    // fake relief: plates stand slightly proud, lit from the molten side
    float relief = dFdx(h) + dFdy(h);
    heat += clamp(relief * 6.0, -0.10, 0.10) * plate;

    // --- bubbles: swell, burst, and throw up droplets ---
    float bubble_glow = 0.0, bubble_dark = 0.0, droplets = 0.0;
    const float CELL = 0.85;
    vec2 base = floor(p / CELL);
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            vec2 id = base + vec2(i, j);
            vec4 hs = hash42(id);
            if (hs.x > 0.6) continue;
            float period = 3.5 + 5.0 * hs.y;
            float clock  = t / period + hs.z * 7.0;
            float life   = fract(clock);
            vec4  cy     = hash42(id + floor(clock) * 17.17);
            vec2  centre = (id + 0.2 + 0.6 * cy.xy) * CELL;
            float radius = 0.045 + 0.065 * cy.z;
            vec2  d      = p - centre;
            float dist   = length(d);

            const float GROW = 0.55, POP = 0.80;
            if (life < GROW) {
                float g = life / GROW;
                float r = radius * (0.25 + 0.75 * g * g);
                float dome = 1.0 - smoothstep(r * 0.80, r, dist);
                // hot crown offset toward the viewer's "up", thin dark skin at the rim
                float crown = 1.0 - smoothstep(0.0, r * 0.6, length(d - SCREEN_UP * r * 0.05));
                bubble_glow += dome * (0.10 + 0.45 * crown * g);
                bubble_dark += (smoothstep(r * 0.78, r * 0.95, dist) - smoothstep(r * 0.95, r * 1.12, dist)) * 0.5;
            } else if (life < POP) {
                float q = (life - GROW) / (POP - GROW);
                float r = radius * (1.0 + 1.6 * q);
                float ring = smoothstep(r * 0.25, 0.0, abs(dist - r));
                bubble_glow += ring * (1.0 - q) * 0.55;
                bubble_glow += (1.0 - smoothstep(0.0, radius, dist)) * (1.0 - q) * (1.0 - q) * 0.7;
                for (int k = 0; k < 4; ++k) {
                    vec4  dh  = hash42(id * 3.7 + float(k) * 9.1 + floor(clock));
                    float da  = dh.x * 6.2831853;
                    vec2  dir = vec2(cos(da), sin(da)) * (0.05 + 0.12 * dh.y);
                    float up  = (0.014 + 0.022 * dh.z) * 4.0 * q * (1.0 - q);
                    vec2  dp  = centre + dir * q + SCREEN_UP * up;
                    float dr  = 0.014 + 0.012 * dh.w;
                    droplets += 1.0 - smoothstep(dr * 0.5, dr, length(p - dp));
                }
            }
        }
    }
    heat += bubble_glow * (1.0 - 0.5 * plate);
    heat -= bubble_dark * 0.35;

    vec3 molten = to_linear(frag_color) * vec3(1.55, 1.18, 1.0);
    vec3 color  = heat_ramp(clamp(heat, 0.0, 1.0), molten);
    color = mix(color, molten * vec3(1.5, 1.3, 1.0), clamp(droplets, 0.0, 1.0));

    out_color = vec4(encode_output(color), 1.0);
}
