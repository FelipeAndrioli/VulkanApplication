#version 450

#define PI 3.14159265359
#define MAX_WAVES 32
#define CASCADED_WAVE_SPECTRUM_COUNT 4

//layout(quads, equal_spacing, cw) in;
//layout(quads, fractional_odd_spacing, cw) in;
//layout(quads, fractional_even_spacing, cw) in;
//layout(triangles, equal_spacing, cw) in;

#ifdef QUAD_INTERPOLATION
layout(quads, fractional_odd_spacing, cw) in;
#else
layout(triangles, equal_spacing, cw) in;
//layout(triangles, fractional_odd_spacing, cw) in;
#endif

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

//layout (set = 0, binding = 1) uniform sampler2D displacement_map;
//layout (set = 0, binding = 2) uniform sampler2D normal_map;
layout (set = 0, binding = 4) uniform sampler2DArray ifft_displacement;      // R -> Displacement X, G -> Displacement Y, B -> Displacement Z
layout (set = 0, binding = 5) uniform sampler2DArray ifft_slopes;            // R -> Slope X, G -> Foam, B -> Slope Z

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
} push_constants;

layout (location = 0) in vec3 in_color[];
layout (location = 1) in vec3 in_normal[];
layout (location = 2) in vec3 in_pos[];

//layout (location = 0) out vec3 out_color;
layout (location = 0) out vec3 out_normal;
layout (location = 1) out vec3 out_world_space_position;
layout (location = 2) out vec3 out_model_space_position;
//layout (location = 4) out vec3 out_original_model_space_pos;
layout (location = 3) out highp vec2 out_uv;

struct wave_function_result {
    vec3 position;
    vec3 normal;
    float displacement_sum;
    float derivative_sum_x;
    float derivative_sum_z;
};

#ifdef UNUSED
wave_function_result sine_wave(vec4 pos, float time, bool circular_waves_enabled) {
    float displacement_sum = 0.0;
    float derivative_sum_x = 0.0;
    float derivative_sum_z = 0.0;

    for (int wave_index = 0; wave_index < scene_gpu_data.wave_count; ++wave_index) {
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

wave_function_result gerstner_wave(vec4 pos, float time, bool circular_waves_enabled) {

    float pos_sum_x = 0.0;
    float pos_sum_y = 0.0;
    float pos_sum_z = 0.0;

    vec3 normal = vec3(0.0);
    vec3 tangent = vec3(0.0);
    vec3 binormal = vec3(0.0);

    for (int wave_index = 0; wave_index < scene_gpu_data.wave_count; ++wave_index) {
        wave_data wave = wave_gpu_data.wave[wave_index];

        float amplitude = wave.amplitude;
        float frequency = wave.direction.y;
        float speed = wave.direction.w;
        float steepness = wave.steepness / (frequency * amplitude * scene_gpu_data.wave_count);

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
    }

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

wave_function_result sine_wave_fractal_brownian_motion(
    vec4 pos, 
    float time, 
    float sine_fbm_amplitude,
    float sine_fbm_frequency,
    float sine_fbm_amplitude_multiplier,
    float sine_fbm_frequency_multiplier,
    float water_depth,
    float drag_mult,
    float wind_angle,
    float wind_speed,
    float temporal_phase_exponent,
    float height_multiplier,
    bool domain_warping_enabled,
    bool wave_random_direction_enabled) {

    float height_sum = 0.0;
    float weight_sum = 0.0;
  
    vec2 position = pos.xz;
    vec2 displacement_accumulation = vec2(0.0);

    float amplitude = sine_fbm_amplitude;
    float frequency = sine_fbm_frequency;
    float direction_seed = 0.0;

    vec2 derivative_sum = vec2(0.0);
    float chop_sum = 0.0;

    for (int octave_index = 0; octave_index < scene_gpu_data.wave_count; octave_index++) {
      
        float angle_variation = sin(float(octave_index) * 45.321) * 0.785;
        float current_angle = wind_angle + angle_variation;
        float wave_speed = float(sqrt(9.81 / frequency) * wind_speed);

        vec2 dir = vec2(0.0);

        if (wave_random_direction_enabled) {
            dir = vec2(sin(direction_seed), cos(direction_seed));
        } else {
            dir = vec2(cos(current_angle), sin(current_angle));
        }

        float spatial_phase = float(dot(position, dir) * frequency);
        float temporal_phase = time * wave_speed * pow(float(frequency), temporal_phase_exponent);
        float x = spatial_phase + temporal_phase;
        float f = exp(sin(x) - 1.);
        float base_derivative = f * cos(x);
    
        height_sum += f * amplitude;
        weight_sum += amplitude;

        vec2 derivative = dir * base_derivative * amplitude;
        derivative_sum += derivative;

        if (domain_warping_enabled) {
            float chop = sin(x) * (-base_derivative) * amplitude * drag_mult;
            chop_sum += length(dir) * chop;

            mat2 rot = mat2(cos(0.5), sin(0.5), -sin(0.5), cos(0.5));

            vec2 offset = rot * (dir * sin(x) * (-base_derivative) * amplitude * drag_mult);
           
            displacement_accumulation += offset;
            position += offset;
        }

        amplitude *= sine_fbm_amplitude_multiplier;
        frequency *= sine_fbm_frequency_multiplier;

        direction_seed += 1232.399963;
    }

    float height = weight_sum > 0.0 ? ((height_sum / weight_sum) * height_multiplier) * water_depth - water_depth: 0.0;

    wave_function_result result;

    result.position = vec3(pos.x + displacement_accumulation.x, height, pos.z + displacement_accumulation.y);
    result.normal = normalize(vec3(-derivative_sum.x, 1.0 - chop_sum * 0.5, -derivative_sum.y));

    return result;
}

void main() {

#ifdef QUAD_INTERPOLATION
    // Quad interpolation begin
    float u = gl_TessCoord.x;
    float v = gl_TessCoord.y;

    vec3 color_bottom = mix(in_color[0], in_color[1], u);
    vec3 color_top = mix(in_color[3], in_color[2], u);
    out_color = mix(color_bottom, color_top, v);

    vec4 p0 = gl_in[0].gl_Position;
    vec4 p1 = gl_in[1].gl_Position;
    vec4 p2 = gl_in[2].gl_Position;
    vec4 p3 = gl_in[3].gl_Position;

    vec4 pos_bottom = mix(p0, p1, u);
    vec4 pos_top = mix(p3, p2, u);
    precise vec4 interpolated_pos = mix(pos_bottom, pos_top, v);
    precise vec4 original_interpolated_pos = interpolated_pos;

    vec3 n0 = in_normal[0];
    vec3 n1 = in_normal[1];
    vec3 n2 = in_normal[2];
    vec3 n3 = in_normal[3];

    vec3 normal_bottom = mix(n0, n1, u);
    vec3 normal_top = mix(n3, n2, u);
//    out_normal = mix(normal_bottom, normal_top, v);
    // Quad interpolation end
#else
    // Triangle interpolation begin 
    vec3 barycentric_coordinates = gl_TessCoord.xyz;

    precise vec4 interpolated_pos = barycentric_coordinates.x * gl_in[0].gl_Position + 
        barycentric_coordinates.y * gl_in[1].gl_Position + 
        barycentric_coordinates.z * gl_in[2].gl_Position;

    precise vec4 original_interpolated_pos = interpolated_pos;
   
//    out_normal = barycentric_coordinates.x * in_normal[0] +
//        barycentric_coordinates.y * in_normal[1] +
//        barycentric_coordinates.z * in_normal[2];
    // Triangle interpolation end 
#endif

    float time = scene_gpu_data.time;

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

    if (fbm_waves_enabled) {
        wave_function_result w = sine_wave_fractal_brownian_motion(
            interpolated_pos, 
            time, 
            scene_gpu_data.sine_fbm_amplitude,
            scene_gpu_data.sine_fbm_frequency,
            scene_gpu_data.sine_fbm_amplitude_multiplier,
            scene_gpu_data.sine_fbm_frequency_multiplier,
            scene_gpu_data.water_depth,
            scene_gpu_data.drag_mult,
            scene_gpu_data.wind_angle,
            scene_gpu_data.wind_speed,
            scene_gpu_data.temporal_phase_exponent,
            scene_gpu_data.height_multiplier,
            domain_warping_enabled,
            wave_random_direction_enabled);

        interpolated_pos = vec4(w.position, 1.0);
        out_normal = normalize(mat3(push_constants.model) * w.normal.xyz);

        /*
        interpolated_pos.y = texture(displacement_map, interpolated_pos.xz).r;

        float displacement_scale = scene_gpu_data.displacement.x;
        float water_mesh_vertex_count = scene_gpu_data.displacement.y;
        float displacement_map_dimension = scene_gpu_data.displacement.z;

        float uv_x = mix(0.0, water_mesh_vertex_count, interpolated_pos.x);
        float uv_y = mix(0.0, water_mesh_vertex_count, interpolated_pos.z);

        vec2 uv = vec2(uv_x, uv_y) * displacement_scale;
        */

//        out_uv = uv;
    }
//    vec3 displacement = texture(displacement_map, uv).rgb;
//    vec3 displacement_normal = texture(normal_map, uv).rgb;

//    interpolated_pos.xyz = vec3(interpolated_pos.x, 0.0, interpolated_pos.z);
//    interpolated_pos.xyz = displacement;
//    interpolated_pos.y = displacement.y;

//    out_normal = normalize(mat3(push_constants.model) * displacement_normal);

#ifdef IDFT_DISABLED
    if (idft_waves_enabled) {
        // Note: scene_gpu_data.displacement.x is a fixed displacement amount 
        // calculated by QUAD_GRID_VERTEX_COUNT / DISPLACEMENT_MAP_DIMENSION, 
        // where quad grid vertex count is the whole water mesh size, and the 
        // displacement map dimension is just an arbitrary value, I'll test and 
        // decide what's the best approach.
        //
        // Note: scene_gpu_data.displacement.y is a displacement amount set by 
        // the UI.
        //
        // Note: The term 'displacement' is used in above notes to refer to a 
        // texture offset. The final variable name might be changed.

//        vec4 idft_result = texture(idft, interpolated_pos.xz * scene_gpu_data.displacement.x);
//        vec4 idft_result = texture(idft, interpolated_pos.xz * scene_gpu_data.displacement.y);

        vec2 tex_coords = interpolated_pos.xz * scene_gpu_data.displacement.y;

        vec4 idft_result = texture(idft, tex_coords);

        interpolated_pos.y = idft_result.x;

        float scale = scene_gpu_data.displacement.y;

//        out_normal = normalize(vec3(-idft_result.y * scale, 1.0, -idft_result.z * scale));;
//        out_normal = vec3(idft_result.y, 1.0, idft_result.z);
    }
#endif

    vec3 original_pos = interpolated_pos.xyz;

    if (ifft_waves_enabled) {

        const mat2 ROT_MAT = mat2(0.7986, -0.6018, 0.6018, 0.7986);
        const mat2 INV_ROT = transpose(ROT_MAT);

        vec4 displacement = vec4(0.0);
        vec4 slopes = vec4(0.0);

        for (int wave_spectrum_index = 0; wave_spectrum_index < scene_gpu_data.active_wave_spectrum_cascades; wave_spectrum_index++) {
          
            float choppiness_factor = wave_parameters.parameters[wave_spectrum_index].choppiness;
            float patch_size = wave_parameters.parameters[wave_spectrum_index].patch_size;

            vec2 cascade_uv = original_pos.xz / patch_size;
           
            vec4 cascade_displacement = texture(ifft_displacement, vec3(cascade_uv, float(wave_spectrum_index)));
            vec4 cascade_slope = vec4(0.0);

            if (!generate_normal_per_fragment) {
                cascade_slope = texture(ifft_slopes, vec3(cascade_uv, float(wave_spectrum_index)));
            }

            if (wave_spectrum_index <= 1) {
                vec2 uv2 = (ROT_MAT * original_pos.xz) / (patch_size * 0.431);
                vec4 displacement2 = texture(ifft_displacement, vec3(uv2, float(wave_spectrum_index)));

                displacement2.xz = INV_ROT * displacement2.xz;

                cascade_displacement = mix(cascade_displacement, (cascade_displacement + displacement2) * 0.72, 0.5);

                if (!generate_normal_per_fragment) {
                    vec4 cascade_slope2 = texture(ifft_slopes, vec3(uv2, float(wave_spectrum_index)));
           
                    cascade_slope2.xz = INV_ROT * cascade_slope2.xz;

                    cascade_slope = mix(cascade_slope, (cascade_slope + cascade_slope2) * 0.72, 0.5);
                }
            }

            displacement += cascade_displacement;
            slopes += cascade_slope;
        }

        interpolated_pos.y += displacement.g;

        if (ifft_horizontal_waves_enabled) {
            interpolated_pos.x += displacement.r;
            interpolated_pos.z += displacement.b;
        }

        if (!generate_normal_per_fragment) {
            out_normal = normalize(mat3(push_constants.model) * vec3(-slopes.r, 1.0, -slopes.b));
        }
    }

    out_uv = original_pos.xz;
    out_world_space_position = vec3(push_constants.model * interpolated_pos);
    out_model_space_position = interpolated_pos.xyz;

    gl_Position = scene_gpu_data.projection 
        * scene_gpu_data.view 
        * vec4(out_world_space_position, 1.0);
}
