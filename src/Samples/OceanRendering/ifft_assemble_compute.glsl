#version 450

#define CASCADED_WAVE_SPECTRUM_COUNT 4

layout (local_size_x = 16, local_size_y = 16, local_size_z = CASCADED_WAVE_SPECTRUM_COUNT) in;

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
};

layout (std140, set = 1, binding = 0) buffer WaveParametersGPUData {
    wave_cascade parameters[CASCADED_WAVE_SPECTRUM_COUNT];  
} wave_parameters;

layout (set = 1, binding = 1) uniform sampler2DArray ifft_result_0;
layout (set = 1, binding = 2) uniform sampler2DArray ifft_result_1;
layout (rgba32f, set = 1, binding = 3) uniform writeonly image2DArray displacement_map;
layout (rgba32f, set = 1, binding = 4) uniform image2DArray normal_foam_map;

void main() {
    ivec2 uv = ivec2(gl_GlobalInvocationID.xy);
    int layer = int(gl_GlobalInvocationID.z);

    ivec3 uv_layer = ivec3(uv, layer);

    int displacement_map_size = imageSize(displacement_map).x;
    int normal_map_size = imageSize(normal_foam_map).x;

    if (uv.x >= displacement_map_size || uv.y >= displacement_map_size || uv.x >= normal_map_size || uv.y >= normal_map_size) {
        return;
    }

    vec4 result_0 = texelFetch(ifft_result_0, uv_layer, 0);
    vec4 result_1 = texelFetch(ifft_result_1, uv_layer, 0);

    float displacement_x = result_1.r;
    float displacement_y = result_0.r;
    float displacement_z = result_1.g;

    float choppiness = wave_parameters.parameters[layer].choppiness;

    float jacobian_xx = 1.0 + choppiness * result_0.g;
    float jacobian_yy = 1.0 + choppiness * result_1.b;
    float jacobian_xy = choppiness * result_1.a;
    float jacobian = jacobian_xx * jacobian_yy - (jacobian_xy * jacobian_xy);

    float foam_bias = wave_parameters.parameters[layer].foam_bias;
    float foam_decay_rate = wave_parameters.parameters[layer].foam_decay_rate;
    float foam_threshold = wave_parameters.parameters[layer].foam_height_threshold;
    float foam_add = wave_parameters.parameters[layer].foam_add;

    float previous_foam = imageLoad(normal_foam_map, uv_layer).g;

//    float foam = previous_foam * exp(-foam_decay_rate * scene_gpu_data.delta_time);
    float foam = previous_foam * exp(-foam_decay_rate);

    float biased_jacobian = max(0.0, -(jacobian - foam_bias));

    if (biased_jacobian > foam_threshold) {
        foam += foam_add * biased_jacobian;
    }

    foam = clamp(foam, 0.0, 1.0);

    float slope_x = result_0.b;
    float slope_z = result_0.a;

    imageStore(displacement_map, uv_layer, vec4(displacement_x, displacement_y, displacement_z, 1.0));
    imageStore(normal_foam_map, uv_layer, vec4(slope_x, foam, slope_z, 1.0));
}
