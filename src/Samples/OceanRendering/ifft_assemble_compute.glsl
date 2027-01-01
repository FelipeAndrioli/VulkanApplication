#version 450

#define CASCADED_WAVE_SPECTRUM_COUNT 4

layout (local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout (std140, set = 0, binding = 0) readonly buffer SceneGPUData {
    mat4 projection;
    mat4 view;
    vec4 light_position;                            // w is light strength
    vec4 light_color;                               // w is empty
    vec4 light_properties;                          // X = Ambient, Y = Diffuse, Z = Specular
    vec4 water_material;                            // X = Ambient, Y = Diffuse, Z = Specular, W = Shininess
    vec4 water_color;                               // w is empty 
    vec4 sun;                                       // xy -> pos; z -> radius; w -> strength
    vec4 viewer_position;
    vec4 displacement;                              // x -> choppiness scale factor, y -> height map scale factor 
    vec4 local_space_camera_frustum_planes[6];
    int flags;
    int wave_count;
    int active_wave_spectrum_cascades;
    float specular_displacement;
    float temporal_phase_exponent;
    float height_multiplier;
    float wind_angle;
    float wind_speed;
    float drag_mult;
    float time;
    float delta_time;
    float water_depth;
    float sine_fbm_amplitude;
    float sine_fbm_frequency;
    float sine_fbm_amplitude_multiplier; // must be smaller than 1.0
    float sine_fbm_frequency_multiplier;  // must be greater than 1.0
    float tessellation_min_threshold;
    float tessellation_max_threshold;
    float tessellation_level_min;
    float tessellation_level_max;
    float tessellation_step;
    float reflection_strength;
    float image_width;
    float image_height;
    float fog_density;
    float fog_height_falloff;
    float fresnel_grazing_angle;
    float dispersion_relation_wind_speed;
} scene_gpu_data;

struct wave_cascade {
    float patch_size;
    float choppiness;
    float amplitude;
    float small_wave_suppression;
    float foam_bias;
    float foam_decay_rate;
    float foam_height_threshold;
    float foam_add;
    float foam_micro_detail_weight;
    float padding1;
    float padding2;
    float padding3;
};

layout (std140, set = 1, binding = 0) buffer WaveParametersGPUData {
    wave_cascade parameters[CASCADED_WAVE_SPECTRUM_COUNT];  
} wave_parameters;

layout (set = 1, binding = 1) uniform sampler2DArray ifft_result_0;
layout (set = 1, binding = 2) uniform sampler2DArray ifft_result_1;
layout (rgba32f, set = 1, binding = 3) uniform writeonly image2DArray displacement_map;
layout (rgba32f, set = 1, binding = 4) uniform image2DArray normal_foam_map;

void main() {
    ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
//    int layer = int(gl_GlobalInvocationID.z);

    int displacement_map_size = imageSize(displacement_map).x;
    int normal_map_size = imageSize(normal_foam_map).x;

    if (texel.x >= displacement_map_size || texel.y >= displacement_map_size || texel.x >= normal_map_size || texel.y >= normal_map_size) {
        return;
    }

    float jacobian_xx = 0.0;
    float jacobian_yy = 0.0;
    float jacobian_xy = 0.0;

    float jacobians[CASCADED_WAVE_SPECTRUM_COUNT] = float[](0.0, 0.0, 0.0, 0.0);

    vec2 slopes[CASCADED_WAVE_SPECTRUM_COUNT] = vec2[](vec2(0.0, 0.0), vec2(0.0, 0.0), vec2(0.0, 0.0), vec2(0.0, 0.0));

    vec2 base_uv = (vec2(texel) + 0.5) / vec2(displacement_map_size);

    for (int layer = 0; layer < scene_gpu_data.active_wave_spectrum_cascades; layer++) {

        float choppiness = wave_parameters.parameters[layer].choppiness;
        float scale = float(int(wave_parameters.parameters[0].patch_size / wave_parameters.parameters[layer].patch_size));

        vec2 uv = base_uv * scale;
        ivec3 native_uv = ivec3(texel, layer);

        vec4 result_0 = texelFetch(ifft_result_0, native_uv, 0);
        vec4 result_1 = texelFetch(ifft_result_1, native_uv, 0);

        float displacement_x = result_1.r * choppiness;
        float displacement_y = result_0.r;
        float displacement_z = result_1.g * choppiness;

        float slope_x = result_0.b;
        float slope_z = result_0.a;

        slopes[layer] = vec2(slope_x, slope_z);

        imageStore(displacement_map, native_uv, vec4(displacement_x, displacement_y, displacement_z, 1.0));

        /*
        float jacobian_xx = 1.0 + choppiness * result_0.g;
        float jacobian_yy = 1.0 + choppiness * result_1.b;
        float jacobian_xy = choppiness * result_1.a;
        float jacobian = jacobian_xx * jacobian_yy - (jacobian_xy * jacobian_xy);
        */

//        result_0 = texelFetch(ifft_result_0, vec3(uv, float(layer)), 0);
//        result_1 = texelFetch(ifft_result_1, vec3(uv, float(layer)), 0);

        float jxx = choppiness * result_0.g;
        float jyy = choppiness * result_1.b;
        float jxy = choppiness * result_1.a;

        jacobians[layer] = (1.0 + jxx) * (1.0 + jyy) - (jxy * jxy);

        result_0 = texture(ifft_result_0, vec3(uv, float(layer)));
        result_1 = texture(ifft_result_1, vec3(uv, float(layer)));

        jxx = choppiness * result_0.g;
        jyy = choppiness * result_1.b;
        jxy = choppiness * result_1.a;

//        jacobians[layer] = (1.0 + jxx) * (1.0 + jyy) - (jxy * jxy);

        jacobian_xx += jxx;
        jacobian_yy += jyy;
        jacobian_xy += jxy;
    }

    float global_jacobian = (1.0 + jacobian_xx) * (1.0 + jacobian_yy) - (jacobian_xy * jacobian_xy);

    jacobians[0] = global_jacobian;

    for (int layer = 0; layer < scene_gpu_data.active_wave_spectrum_cascades; layer++) {
        float foam_bias = wave_parameters.parameters[layer].foam_bias;
        float foam_decay_rate = wave_parameters.parameters[layer].foam_decay_rate;
        float foam_threshold = wave_parameters.parameters[layer].foam_height_threshold;
        float foam_add = wave_parameters.parameters[layer].foam_add;

        float previous_foam = imageLoad(normal_foam_map, ivec3(texel, layer)).g;

    //    float foam = previous_foam * exp(-foam_decay_rate * scene_gpu_data.delta_time);
        float foam = previous_foam * exp(-foam_decay_rate);

        float biased_jacobian = max(0.0, -(jacobians[layer] - foam_bias));

        if (biased_jacobian > foam_threshold) {
            foam += foam_add * biased_jacobian;
        }

        foam = clamp(foam, 0.0, 1.0);

        imageStore(normal_foam_map, ivec3(texel, layer), vec4(slopes[layer].x, foam, slopes[layer].y, 1.0));
    }
}
