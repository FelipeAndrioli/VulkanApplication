#version 450

#define CASCADED_WAVE_SPECTRUM_COUNT 4

layout (local_size_x = 16, local_size_y = 16, local_size_z = CASCADED_WAVE_SPECTRUM_COUNT) in;

layout (set = 1, binding = 0) uniform sampler2DArray first_pass_source;
layout (set = 1, binding = 1) uniform sampler2DArray source_image;
layout (rgba32f, set = 1, binding = 2) uniform writeonly image2DArray target_image;
layout (rgba32f, set = 1, binding = 3) uniform image2DArray result_image;

// TODO: move ifft specifics to a separate push constants/buffer
layout (push_constant) uniform PushConstants {
	mat4 model;
    vec4 color;
    int stage;
    int flags;
    float pi_over_L;
    float patch_size[CASCADED_WAVE_SPECTRUM_COUNT];
} ifft_push_constants;

#define PI 3.14159265359f

void main() {

    bool first_pass             = bool(ifft_push_constants.flags & 1);
    bool last_pass              = bool(ifft_push_constants.flags & (1 << 1));
    bool vertical               = bool(ifft_push_constants.flags & (1 << 2));
    bool result_in_first_half   = bool(ifft_push_constants.flags & (1 << 3));

    ivec2 uv = ivec2(gl_GlobalInvocationID.xy);
    int layer = int(gl_GlobalInvocationID.z);
   
    int N = imageSize(target_image).x;

    if (uv.x >= N || uv.y >= N) {
        return;
    }

    // Current block size
    int L = 1 << ifft_push_constants.stage;

    // Stockham index sorting calculations 
    int coordinate_x = vertical ? uv.y : uv.x;
    int current_line = vertical ? uv.x : uv.y;

    int j = coordinate_x % L;
//    int k = coordinate_x / (2 * L);
    int k = coordinate_x >> (ifft_push_constants.stage + 1);    // optimization alternative of above line

    // locate the two dual inputs (butterflies) from the source texture 
    int src_x0 = k * L + j;
    int src_x1 = src_x0 + (N / 2);

    // Determines the correct coordinate to read from source textures
    ivec2 read_uv0 = vertical ? ivec2(current_line, src_x0) : ivec2(src_x0, current_line);
    ivec2 read_uv1 = vertical ? ivec2(current_line, src_x1) : ivec2(src_x1, current_line);

    // Read the complex values (x - real, y - imaginary) 
    vec4 val0;
    vec4 val1;

    ivec3 read_uv_layer0 = ivec3(read_uv0, layer);
    ivec3 read_uv_layer1 = ivec3(read_uv1, layer);

    if (first_pass) {

        // Note: This is an optimization bandwitdth optimization to avoid having
        // create and pass another texture to/from dispersion relation shader.
        vec2 h0 = texelFetch(first_pass_source, read_uv_layer0, 0).rg;
        vec2 h1 = texelFetch(first_pass_source, read_uv_layer1, 0).rg;

        vec2 k0_idx = vec2(read_uv0) - (float(N) * 0.5);
        vec2 k1_idx = vec2(read_uv1) - (float(N) * 0.5);

        /*
        vec2 k0_idx = vec2(
            read_uv0.x < N / 2 ? float(read_uv0.x) : float(read_uv0.x - N),
            read_uv0.y < N / 2 ? float(read_uv0.y) : float(read_uv0.y - N)
        );

        vec2 k1_idx = vec2(
            read_uv1.x < N / 2 ? float(read_uv1.x) : float(read_uv1.x - N),
            read_uv1.y < N / 2 ? float(read_uv1.y) : float(read_uv1.y - N)
        );
        */

        vec2 k0 = (2.0 * PI * k0_idx) / ifft_push_constants.patch_size[layer];
        vec2 k1 = (2.0 * PI * k1_idx) / ifft_push_constants.patch_size[layer];

        float len0 = length(k0);
        float len1 = length(k1);

        vec2 k0_norm = len0 > 0.0001 ? k0 / len0 : vec2(0.0);
        vec2 k1_norm = len1 > 0.0001 ? k1 / len1 : vec2(0.0);

        vec2 minus_i_h0 = vec2(h0.y, -h0.x);
        vec2 minus_i_h1 = vec2(h1.y, -h1.x);

        val0 = vec4(minus_i_h0 * k0_norm.x, minus_i_h0 * k0_norm.y);
        val1 = vec4(minus_i_h1 * k1_norm.x, minus_i_h1 * k1_norm.y);
    } else {
        val0 = texelFetch(source_image, read_uv_layer0, 0);
        val1 = texelFetch(source_image, read_uv_layer1, 0);
    }

    // compute twiddle factor for IFFT (positive exponent angle)
//    float angle = PI * float(j) / float(L);
    float angle = ifft_push_constants.pi_over_L * float(j);
    vec2 twiddle = vec2(cos(angle), sin(angle));
    // complex multiplication: val1 * twiddle
    vec4 twiddled_val1;

    // height (xy)
    twiddled_val1.x = val1.x * twiddle.x - val1.y * twiddle.y;
    twiddled_val1.y = val1.x * twiddle.y + val1.y * twiddle.x;

    // slope x (zw)
    twiddled_val1.z = val1.z * twiddle.x - val1.w * twiddle.y;
    twiddled_val1.w = val1.z * twiddle.y + val1.w * twiddle.x;

    // out of place butterfly addition/subtraction 
    vec4 result = vec4(0.0);

    // optimization alternative for division by L
    bool is_even = ((coordinate_x >> ifft_push_constants.stage) & 1) == 0;

//    if ((coordinate_x / L) % 2 == 0) {
    if (is_even) {
        // even indices get the sum 
        result = val0 + twiddled_val1;
    } else {
        // odd indices get the difference
        result = val0 - twiddled_val1;
    }

    ivec3 uv_layer = ivec3(uv, layer);

    if (last_pass) {
        result *= (1.0 / float(N * N)); 

        // Computes (-1)^(uv.x + uv.y)
        // If (uv.x + uv.y) is odd, sign_flip is -1.0
        float sign_flip = ((uv.x + uv.y) & 1) == 0 ? 1.0 : -1.0;
  
        float horizontal_displacement_x = result.x * sign_flip;
        float horizontal_displacement_z = result.z * sign_flip;
       
        vec4 texel_value = imageLoad(result_image, uv_layer);

        if (result_in_first_half) {
            texel_value.r = horizontal_displacement_x;
            texel_value.g = horizontal_displacement_z;
        } else {
            texel_value.b = horizontal_displacement_x;
            texel_value.a = horizontal_displacement_z;
        }

        imageStore(result_image, uv_layer, texel_value);
    } else {
        imageStore(target_image, uv_layer, result);
    }
}
