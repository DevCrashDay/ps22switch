// Phase 4 M4.2: Clean-room RenderWare 3.x single-pass post-FX shader.
// Collapses bloom / motion-blur / sky-blit into one fullscreen pass with zero frag_depth writes.

struct Rw3Params {
    inv_res: vec2<f32>,
    blur_mix: f32,
    bloom_gain: f32,
};

@group(0) @binding(0) var<uniform> params: Rw3Params;
@group(0) @binding(1) var curr_tex: texture_2d<f32>;
@group(0) @binding(2) var prev_tex: texture_2d<f32>;
@group(0) @binding(3) var samp: sampler;

@fragment
fn rw3_postfx_fs(@location(0) uv_in: vec2<f32>) -> @location(0) vec4<f32> {
    let uv = clamp(uv_in, vec2<f32>(0.0, 0.0), vec2<f32>(1.0, 1.0) - params.inv_res);
    let curr = textureSample(curr_tex, samp, uv);
    let prev = textureSample(prev_tex, samp, uv);
    let blur = mix(curr.rgb, prev.rgb, clamp(params.blur_mix, 0.0, 0.75));
    let tap_r = textureSample(curr_tex, samp, clamp(uv + vec2<f32>(params.inv_res.x * 1.5, 0.0), vec2<f32>(0.0), vec2<f32>(1.0) - params.inv_res)).rgb;
    let tap_l = textureSample(curr_tex, samp, clamp(uv - vec2<f32>(params.inv_res.x * 1.5, 0.0), vec2<f32>(0.0), vec2<f32>(1.0) - params.inv_res)).rgb;
    let bloom = max((tap_r + tap_l) * 0.5 - vec3<f32>(0.7), vec3<f32>(0.0)) * params.bloom_gain;
    return vec4<f32>(clamp(blur + bloom, vec3<f32>(0.0), vec3<f32>(1.0)), curr.a);
}
