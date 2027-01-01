#version 450

#define MAX_WAVES 32
#define CASCADED_WAVE_SPECTRUM_COUNT 4

//layout (location = 0) in vec3 in_frag_color;
layout (location = 0) in vec3 in_frag_normal;
layout (location = 1) in vec3 in_frag_world_space_pos;
layout (location = 2) in vec3 in_frag_model_space_pos;
//layout (location = 4) in vec3 in_frag_original_model_space_pos;
layout (location = 3) in highp vec2 in_uv;

layout (location = 0) out vec4 pixel_color;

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

layout (set = 0, binding = 1) uniform samplerCube cube_texture;
layout (set = 0, binding = 5) uniform sampler2DArray ifft_slopes_foam;               // R -> Slope X, G -> Foam, B -> Slope Z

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

layout (std140, set = 0, binding = 6) buffer WaveParametersGPUData {
    wave_cascade parameters[CASCADED_WAVE_SPECTRUM_COUNT];  
} wave_parameters;

layout (push_constant) uniform PushConstants {
	mat4 model;
    vec4 color;
    int stage;
    int flags;
    float pi_over_L;
} push_constants;

struct wave_function_result {
    vec3 position;
    vec3 normal;
    float displacement_sum;
    float derivative_sum_x;
    float derivative_sum_z;
};

#ifdef UNUSED
wave_function_result sine_wave(vec4 pos, float time, bool circular_waves_enabled, int wave_count) {
    float displacement_sum = 0.0;
    float derivative_sum_x = 0.0;
    float derivative_sum_z = 0.0;

    for (int wave_index = 0; wave_index < wave_count; ++wave_index) {
        wave_data wave = wave_gpu_data.wave[wave_index];

        vec2 dir = vec2(0.0);

        float amplitude = wave.amplitude;
        float frequency = wave.direction.y;
        float speed = wave.direction.w;
        float steepness = wave.steepness;

        float f = 0.0;

        if (circular_waves_enabled) {
            vec2 d = pos.xz - wave.circular_wave.xy;
            float dist = length(d);

            // "manual" normalization to avoid division very close to 0.
            dir = (dist > 0.0001) ? d / dist : vec2(1.0, 0.0);
            f = dist * frequency + (time * speed) * -1;
        } else {
            dir = normalize(wave.direction.xz);
            f = dot(dir, vec2(pos.xz)) * frequency + (time * speed);
        }

        float sine_base = (sin(f) + 1.0) / 2.0;

        // Check on sine base greater than zero to skip a pow of 0.
        float power_term = (sine_base > 0.0) ? pow(sine_base, steepness) : 0.0;
        float normal_power_term = (sine_base > 0.0) ? pow(sine_base, steepness - 1.0) : 0.0;

        // The book height function compresses the sine wave range by / 2, its
        // rate of change is halved. Adding the 0.5 factor synchronizes the
        // derivative with the actual height change of the vertices.
        float derivative = frequency * amplitude * steepness * power_term * 0.5 * cos(f);
        float normal_derivative = frequency * amplitude * steepness * normal_power_term * 0.5 * cos(f);

        float derivative_x = dir.x * normal_derivative;
        float derivative_z = dir.y * normal_derivative;

        displacement_sum += 2 * amplitude * power_term;
        derivative_sum_x += derivative_x;
        derivative_sum_z += derivative_z;
    }

    vec3 binormal = normalize(vec3(1.0, derivative_sum_x, 0.0));
    vec3 tangent = normalize(vec3(0.0, derivative_sum_z, 1.0));

    // Note: Cross product shortcut
    vec3 normal = normalize(vec3(-derivative_sum_x, 1.0, -derivative_sum_z));
//    vec3 normal = normalize(cross(tangent, binormal));

    wave_function_result result;

    result.normal = normal;
    result.displacement_sum = displacement_sum;
    result.derivative_sum_x = derivative_sum_x;
    result.derivative_sum_z = derivative_sum_z;

    return result;
}

wave_function_result gerstner_wave(vec4 pos, float time, bool circular_waves_enabled, int wave_count) {

    float pos_sum_x = 0.0;
    float pos_sum_y = 0.0;
    float pos_sum_z = 0.0;

    vec3 normal = vec3(0.0);
    vec3 tangent = vec3(0.0);
    vec3 binormal = vec3(0.0);

    for (int wave_index = 0; wave_index < wave_count; ++wave_index) {
        wave_data wave = wave_gpu_data.wave[wave_index];

        float amplitude = wave.amplitude;
        float frequency = wave.direction.y;
        float speed = wave.direction.w;
        float steepness = wave.steepness / (frequency * amplitude * wave_count);

        vec2 dir = vec2(0.0);

        float f = 0.0;

        if (circular_waves_enabled) {
            vec2 d = pos.xz - wave.circular_wave.xy;
            float dist = length(d);

            // "manual" normalization to avoid division very close to 0.
            dir = (dist > 0.0001) ? d / dist : vec2(1.0, 0.0);
            f = frequency * dist + (time * speed);
        } else {
            dir = normalize(wave.direction.xz);
            f = dot(dir, vec2(pos.x, pos.z)) * frequency + (time * speed);
        }

        float pos_x = steepness * amplitude * dir.x * cos(f);
        float pos_z = steepness * amplitude * dir.y * cos(f);
        float pos_y = amplitude * sin(f);
   
        pos_sum_x += pos_x;
        pos_sum_y += pos_y;
        pos_sum_z += pos_z;

        tangent.x += steepness * dir.x * dir.x * frequency * amplitude * sin(f);
        tangent.y += dir.x * frequency * amplitude * cos(f);
        tangent.z += steepness * dir.x * dir.y * frequency * amplitude * sin(f);

        binormal.x += steepness * dir.x * dir.y * frequency * amplitude * sin(f);
        binormal.y += dir.y * frequency * amplitude * cos(f);
        binormal.z += steepness * dir.y * dir.y * frequency * amplitude * sin(f);

        /*
        vec3 current_wave_normal = vec3(0.0);
        current_wave_normal.x = dir.x * frequency * amplitude * cos(f);
        current_wave_normal.y = steepness * frequency * amplitude * sin(f);
        current_wave_normal.z = dir.y * frequency * amplitude * cos(f);

//        normal += vec3(current_wave_normal.x * -1.0, 1.0 - current_wave_normal.y, current_wave_normal.z * -1.0);
        normal += vec3(current_wave_normal.x, current_wave_normal.y, current_wave_normal.z);
        */
    }

    /*
    normal.x = -normal.x;
    normal.y = 1.0 - normal.y;
    normal.z = -normal.z;
    */

    tangent.x = 1.0 - tangent.x;
    tangent.z = -tangent.z;

    binormal.x = -binormal.x;
    binormal.z = 1.0 - binormal.z;

    normal = normalize(cross(binormal, tangent));

    wave_function_result result;
    result.position = vec3(pos.x + pos_sum_x, pos_sum_y, pos.z + pos_sum_z);
    result.normal = normal; 

    return result;
}
#endif

//Dave Hoskins: "Hash without Sine" (Shadertoy, 2014)
vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yxz + 33.33);

    return fract((p3.xx + p3.yz) * p3.zy);
}

// Steven Worley: "A Cellular Texture Basis Function" (SIGGRAPH, 1996)
// Inigo Quilez: Voronoi - basic
float cellular_noise(vec2 p) {

    vec2 n = floor(p);
    vec2 f = fract(p);
    
    float min_dist = 1.0;

    for (int j = -1; j <= 1; j++) {
        for (int i = -1; i <= 1; i++) {
            vec2 neighbor = vec2(float(i), float(j));
            vec2 pt = hash22(n + neighbor);
            vec2 diff = neighbor + pt - f;

            min_dist = min(min_dist, dot(diff, diff));
        }
    }

    return sqrt(min_dist);
}

float calculate_detailed_foam(
    vec2 uv, 
    float foam_0, 
    float foam_1, 
    float foam_2, 
    float foam_3, 
    vec2 slope_3) {

    float macro_foam = max(foam_0, foam_1 * 0.85);
    float micro_foam = max(foam_2 * 0.65, foam_3 * 0.50);
    float base_foam = macro_foam + micro_foam * smoothstep(0.15, 0.65, macro_foam);

    if (base_foam < 0.05) {
        return 0.0;
    }

    float web0 = cellular_noise(uv * 0.85);
    float web1 = cellular_noise(uv * 2.40 + vec2(17.3, 9.2));

    float slope_detail = clamp(length(slope_3) * 1.5, 0.0, 1.0);
    float erosion = (web0 * 0.55 + web1 * 0.30 + slope_detail * 0.15);

    float detailed_foam = base_foam - erosion * 0.65;
    
    return clamp(smoothstep(0.20, 0.55, detailed_foam), 0.0, 1.0);
}

void main() {

    bool debug_render_normals               = bool(scene_gpu_data.flags & 1);
    bool circular_waves_enabled             = bool(scene_gpu_data.flags & (1 << 1));
    bool debug_render_world_space_pos       = bool(scene_gpu_data.flags & (1 << 2));
    bool domain_warping_enabled             = bool(scene_gpu_data.flags & (1 << 3));
    bool tessellation_enabled               = bool(scene_gpu_data.flags & (1 << 4));
    bool reflection_enabled                 = bool(scene_gpu_data.flags & (1 << 5));
    bool wave_random_direction_enabled      = bool(scene_gpu_data.flags & (1 << 6));

    bool generate_normal_per_fragment       = bool(scene_gpu_data.flags & (1 << 7));
    bool fbm_waves_enabled                  = bool(scene_gpu_data.flags & (1 << 8));
    bool ifft_waves_enabled                 = bool(scene_gpu_data.flags & (1 << 9));
    bool ifft_horizontal_waves_enabled      = bool(scene_gpu_data.flags & (1 << 10));
    bool fog_enabled                        = bool(scene_gpu_data.flags & (1 << 11));
    bool noise_foam_enabled                 = bool(scene_gpu_data.flags & (1 << 12));

    float time = scene_gpu_data.time;
    vec4 pos = vec4(in_frag_model_space_pos, 1.0);

    vec3 normal = vec3(0.0);

    vec2 slope = vec2(0.0);
    vec2 slopes[CASCADED_WAVE_SPECTRUM_COUNT];

    slopes[0] = vec2(0.0);
    slopes[1] = vec2(0.0);
    slopes[2] = vec2(0.0);
    slopes[3] = vec2(0.0);

    float foams[CASCADED_WAVE_SPECTRUM_COUNT] = float[](0.0, 0.0, 0.0, 0.0);
    float micro_detail_weight[CASCADED_WAVE_SPECTRUM_COUNT] = float[](0.0, 0.0, 0.0, 0.0);

    // Note: These functions return the partial derivative of expression 'p' with 
    // respect to the window 'x' coordinate (for dFdx) and 'y' coordinate (for 
    // dFdy).
    // TODO: Learn a bit more about below 'dFdx' and 'dFdy' functions.
    vec2 dx = dFdx(in_uv);
    vec2 dy = dFdy(in_uv);

    const mat2 ROT_MAT = mat2(0.7986, -0.6018, 0.6018, 0.7986);
    const mat2 INV_ROT = transpose(ROT_MAT);

    for (int wave_spectrum_index = 0; wave_spectrum_index < scene_gpu_data.active_wave_spectrum_cascades; wave_spectrum_index++) {
        float inv_patch = 1.0 / wave_parameters.parameters[wave_spectrum_index].patch_size;
        vec2 tex_coords = in_uv * inv_patch;

        vec4 sample_data = textureGrad(ifft_slopes_foam, vec3(tex_coords, float(wave_spectrum_index)), dx * inv_patch, dy * inv_patch);

        vec2 slope_sample_data = sample_data.xz;
        float foam_data = sample_data.y;

        if (wave_spectrum_index <= 1) {
            float inv_patch2 = 1.0 / (wave_parameters.parameters[wave_spectrum_index].patch_size * 0.431);
            vec2 uv2 = (ROT_MAT * in_uv) * inv_patch2;

            vec2 rotdx = (ROT_MAT * dx) * inv_patch2;
            vec2 rotdy = (ROT_MAT * dy) * inv_patch2;
 
            vec4 sample_data2 = textureGrad(ifft_slopes_foam, vec3(uv2, float(wave_spectrum_index)), rotdx, rotdy);

            vec2 slope_sample_data2 = sample_data2.xz;

            slope_sample_data2 = INV_ROT * slope_sample_data2;

            slope_sample_data = mix(slope_sample_data, (slope_sample_data + slope_sample_data2) * 0.72, 0.5);

            float foam_data2 = sample_data2.y;

            foam_data = mix(foam_data, (foam_data + foam_data2) * 0.72, 0.5);
        }

        slopes[wave_spectrum_index] = slope_sample_data;

        slope += slope_sample_data;

        foams[wave_spectrum_index] = foam_data;
        micro_detail_weight[wave_spectrum_index] = wave_parameters.parameters[wave_spectrum_index].foam_micro_detail_weight;
    }

    float macro_foam = foams[0];
    
    float micro_detail = (foams[1] * micro_detail_weight[1]) 
        + (foams[2] * micro_detail_weight[2]) 
        + (foams[3] * micro_detail_weight[3]);

//  Note: Since wave 0 won't have impact over micro detail, I'll use its weight 
//  slot to hold edge softness value.
   
    float edge_softness = micro_detail_weight[0];
    float threshold = 1.0 - macro_foam;
    float eroded_macro = smoothstep(threshold, threshold + edge_softness, micro_detail) * smoothstep(0.0, 0.05, macro_foam);

    float local_whitecaps = smoothstep(0.35, 0.75, micro_detail);

    float foam = max(eroded_macro, local_whitecaps);

    if (ifft_waves_enabled && generate_normal_per_fragment) {
        normal = normalize(transpose(inverse(mat3(push_constants.model))) * vec3(-slope.x, 1.0, -slope.y));
    } else {
        normal = in_frag_normal;
    }

    if (noise_foam_enabled) {
        foam = calculate_detailed_foam(in_uv,
            foams[0],
            foams[1],
            foams[2],
            foams[3],
            slopes[3]);
    } 

    if (debug_render_normals) {
//        pixel_color = vec4(normal * 0.5 + 0.5, 1.0); 
//        pixel_color = vec4(normal, 1.0); 
//        pixel_color = vec4(vec3(in_uv, 0.0), 1.0); 
    
        pixel_color = vec4(vec3(macro_foam), 1.0);
    } else if (debug_render_world_space_pos) {
        pixel_color = vec4(in_frag_world_space_pos, 1.0);
    } else {

        float light_strength = scene_gpu_data.light_position.a;
        float light_ambient_factor = scene_gpu_data.light_properties.r;
        float light_diffuse_factor = scene_gpu_data.light_properties.g;
        float light_specular_factor = scene_gpu_data.light_properties.b;

        vec3 light_color = scene_gpu_data.light_color.rgb;
        vec3 foam_color = vec3(1.0);
        vec3 water_color = mix(scene_gpu_data.water_color.rgb, foam_color, foam);

        vec3 light_dir = normalize(scene_gpu_data.light_position.xyz - in_frag_world_space_pos);
        vec3 view_dir = normalize(scene_gpu_data.viewer_position.xyz - in_frag_world_space_pos); 

        float water_material_ambient = scene_gpu_data.water_material.r;
        float water_material_diffuse = scene_gpu_data.water_material.g;
        float water_material_specular = scene_gpu_data.water_material.b;
        float water_material_shininess = scene_gpu_data.water_material.a;

        vec3 ambient = light_ambient_factor * water_color;

//        float diff = max(dot(normal, light_dir), 0.0);
        float diff = max(dot(normal, light_dir), 0.0);
        vec3 diffuse = diff * light_diffuse_factor * light_color * water_color;

        diffuse = max(diffuse, ambient);

        // Note: Schlick's Fresnel approximation from wikipedia.
        // According to Schlick's model, the specular reflection coefficient R can be approximated by:
        // R(theta) = F0 + (1 - F0) * pow(1.0 - cos(theta), 5.0);
        float F0 = 0.02; // typical for water
//        float fresnel = F0 + (1.0 - F0) * pow(1.0 - max(dot(normal, view_dir), 0.0), 5.0);
        float fresnel = F0 + (1.0 - F0) * pow(1.0 - max(dot(normal, view_dir), 0.0), scene_gpu_data.fresnel_grazing_angle);

        vec3 halfway_dir = normalize(light_dir + view_dir);

        float spec = pow(max(dot(normal, halfway_dir), 0.0), water_material_shininess);
        vec3 specular = vec3(spec * light_specular_factor);

        // Note: Reflected view direction rotation to align with skybox rotation.
        mat3 rotation = mat3(cos(push_constants.color.g), 0.0, sin(push_constants.color.g),
                            0.0, 1.0, 0.0,
                            -sin(push_constants.color.g), 0.0, cos(push_constants.color.g));

        vec3 reflected_view_dir = (rotation * reflect(-view_dir, normal));
 
        vec3 reflection = reflection_enabled 
            ? texture(cube_texture, reflected_view_dir).rgb * scene_gpu_data.reflection_strength  
            : vec3(0.0);
   
        vec3 color = (ambient + diffuse + (specular + reflection) * fresnel);

        color = pow(color, vec3(1.0 / 2.2));

        pixel_color = vec4(color, 1.0); 
    }
}
