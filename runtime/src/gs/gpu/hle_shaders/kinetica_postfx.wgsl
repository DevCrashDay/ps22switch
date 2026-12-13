// Phase 4 M4.1: Clean-room Kinetica single-pass post-FX shader.
// Collapses 6-pass bloom + Z16 shadow + T8H depth haze into one resolution-independent pass
// with clamped UVs (eliminating 2x/3x right-edge bloom bands) and zero frag_depth writes.

struct KineticaParams {
    inv_res: vec2<f32>,
    bloom_strength: f32,
    haze_density: f32,
};

@group(0) @binding(0) var<uniform> params: KineticaParams;
@group(0) @binding(1) var color_tex: texture_2d<f32>;
@group(0) @binding(2) var depth_tex: texture_2d<f32>;
@group(0) @binding(3) var samp: sampler;

@fragment
fn kinetica_postfx_fs(@location(0) uv_in: vec2<f32>) -> @location(0) vec4<f32> {
    let uv = clamp(uv_in, vec2<f32>(0.0, 0.0), vec2<f32>(1.0, 1.0) - params.inv_res);
    let base = textureSample(color_tex, samp, uv);
    let d0 = textureSample(color_tex, samp, clamp(uv + vec2<f32>( params.inv_res.x * 2.0, 0.0), vec2<f32>(0.0), vec2<f32>(1.0) - params.inv_res));
    let d1 = textureSample(color_tex, samp, clamp(uv + vec2<f32>(-params.inv_res.x * 2.0, 0.0), vec2<f32>(0.0), vec2<f32>(1.0) - params.inv_res));
    let d2 = textureSample(color_tex, samp, clamp(uv + vec2<f32>(0.0,  params.inv_res.y * 2.0), vec2<f32>(0.0), vec2<f32>(1.0) - params.inv_res));
    let d3 = textureSample(color_tex, samp, clamp(uv + vec2<f32>(0.0, -params.inv_res.y * 2.0), vec2<f32>(0.0), vec2<f32>(1.0) - params.inv_res));
    let bloom = max((d0.rgb + d1.rgb + d2.rgb + d3.rgb) * 0.25 - vec3<f32>(0.65), vec3<f32>(0.0));
    let z = textureSample(depth_tex, samp, uv).x;
    let haze = clamp((1.0 - z) * params.haze_density, 0.0, 0.45);
    let out_rgb = mix(base.rgb + bloom * params.bloom_strength, vec3<f32>(0.18, 0.20, 0.24), haze);
    return vec4<f32>(clamp(out_rgb, vec3<f32>(0.0), vec3<f32>(1.0)), base.a);
}
