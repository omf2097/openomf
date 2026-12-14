#version 330 core

// The ideas used here are mostly from https://github.com/libretro/slang-shaders/
// and https://github.com/dosbox-staging/dosbox-staging shaders.

// Tunables
const float beam_width = 0.4;
const float scan_sigma_dark = 0.28;
const float scan_sigma_bright = 0.45;
const float convergence = 0.15;
const float glow_strength = 0.08;
const float mask_strength = 0.25;
const float edge_falloff = 0.15;
const float edge_power = 4.0;
const int beam_taps = 3;
const float beam_tap_step = 0.5;
const float glow_radius = 0.75;
const float source_gamma = 2.4;
const float display_gamma = 2.2;
const float native_width = 320.0;
const float native_height = 200.0;
const float lines_per_row = 2.0;
const float min_blend_width = 1.0 / 256.0;

// In
in vec2 tex_coord;
uniform vec2 texture_size;
uniform sampler2D framebuffer;

// Out
layout (location = 0) out vec4 color;

const float pi = 3.14159265;

// display to linear light
vec3 to_linear(vec3 c) {
    return pow(c, vec3(source_gamma));
}

// linear to display light
vec3 to_display(vec3 c) {
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / display_gamma));
}

// fetch and convert to linear light
vec3 fetch_linear(vec2 texel) {
    return to_linear(texture(framebuffer, texel / texture_size).rgb);
}

// Sharp bilinear along x only, at a fixed texel row
vec3 sample_row(float tx, float ty, float texels_per_pixel) {
    float tx_floor = floor(tx);
    float tx_fract = clamp((fract(tx) - 0.5) / texels_per_pixel + 0.5, 0.0, 1.0);
    vec3 left = fetch_linear(vec2(tx_floor + 0.5, ty));
    vec3 right = fetch_linear(vec2(tx_floor + 1.5, ty));
    return mix(left, right, tx_fract);
}

// Beam color of one native row, with horizontal beam spread. All three guns share the same taps,
// but red and blue are centered slightly to the sides of green to emulate misconvergence.
vec3 row_color(float row, float tx, float texels_per_pixel) {
    if(row < 0.0 || row >= native_height) {
        return vec3(0.0);
    }
    float fb_scale = texture_size.y / native_height;
    float ty = floor((row + 0.5) * fb_scale) + 0.5;
    float tap_step = beam_tap_step * texture_size.x / native_width;
    vec3 gun_center = vec3(convergence, 0.0, -convergence);
    vec3 sum = vec3(0.0);
    vec3 weight_sum = vec3(0.0);
    for(int i = -beam_taps; i <= beam_taps; i++) {
        vec3 dist = float(i) * beam_tap_step - gun_center;
        vec3 weight = exp(-0.5 * dist * dist / (beam_width * beam_width));
        sum += weight * sample_row(tx + float(i) * tap_step, ty, texels_per_pixel);
        weight_sum += weight;
    }
    return sum / weight_sum;
}

// Abramowitz-Stegun
vec3 erf_approx(vec3 x) {
    const float a = 0.147;
    vec3 x2 = x * x;
    return sign(x) * sqrt(1.0 - exp(-x2 * (4.0 / pi + a * x2) / (1.0 + a * x2)));
}

// Gaussian scanline profile averaged over the screen pixel, so lines do not alias
vec3 scan_weight(float dist, vec3 sigma, float pixel_height) {
    vec3 s = sigma * sqrt(2.0);
    vec3 upper = erf_approx(vec3(dist + 0.5 * pixel_height) / s);
    vec3 lower = erf_approx(vec3(dist - 0.5 * pixel_height) / s);
    return sigma * sqrt(0.5 * pi) * (upper - lower) / pixel_height;
}

// Light scattered inside the glass around bright areas
vec3 glow(vec2 texel) {
    vec2 radius = glow_radius * texture_size / vec2(native_width, native_height);
    vec3 sum = vec3(0.0);
    for(int i = 0; i < 8; i++) {
        float angle = float(i) * (pi / 4.0);
        sum += fetch_linear(texel + 0.5 + radius * vec2(cos(angle), sin(angle)));
    }
    return sum / 8.0;
}

void main() {
    // Position in framebuffer pixel space, offset so that pixel centers land on integers
    float tx = tex_coord.x * texture_size.x - 0.5;
    float texels_per_pixel = clamp(fwidth(tx), min_blend_width, 1.0);

    // Position in scanline space; each native row is drawn as two lines
    float line_pos = tex_coord.y * native_height * lines_per_row;
    float pixel_height = max(fwidth(line_pos), min_blend_width);
    float line = floor(line_pos);

    // The three nearest lines only ever touch two native rows, so sample those once
    float row = floor(line / lines_per_row);
    float other_row = mod(line, lines_per_row) < 0.5 ? row - 1.0 : row + 1.0;
    vec3 row_c = row_color(row, tx, texels_per_pixel);
    vec3 other_c = row_color(other_row, tx, texels_per_pixel);

    // Bright beams are wider and fill the gaps, dark ones stay thin
    vec3 linear_color = vec3(0.0);
    for(int i = -1; i <= 1; i++) {
        float l = line + float(i);
        vec3 c = floor(l / lines_per_row) == row ? row_c : other_c;
        vec3 sigma = mix(vec3(scan_sigma_dark), vec3(scan_sigma_bright), c);
        float dist = line_pos - (l + 0.5);
        linear_color += c * scan_weight(dist, sigma, pixel_height);
    }

    // Scale so that full white keeps its average brightness
    linear_color /= scan_sigma_bright * sqrt(2.0 * pi);

    linear_color += glow_strength * glow(vec2(tx, tex_coord.y * texture_size.y - 0.5));

    // Aperture grille, aligned to screen pixels so it does not moire.
    // Stripes get wider on high resolution outputs. The ratio is rounded first, since the
    // derivative jitters slightly between pixel blocks and a common ratio like 6.0 sits right
    // on the threshold.
    float screen_px_per_native = 1.0 / max(fwidth(tex_coord.x * native_width), min_blend_width);
    int stripe_width = round(screen_px_per_native) >= 6.0 ? 2 : 1;
    int stripe = (int(gl_FragCoord.x) / stripe_width) % 3;
    vec3 mask = vec3(1.0 - 0.5 * mask_strength);
    mask[stripe] = 1.0 + mask_strength;
    linear_color *= mask;

    // Tube is curved horizontally only, so fade just the left and right edges
    float edge = abs(tex_coord.x * 2.0 - 1.0);
    linear_color *= 1.0 - edge_falloff * pow(edge, edge_power);

    color = vec4(to_display(linear_color), 1.0);
}
