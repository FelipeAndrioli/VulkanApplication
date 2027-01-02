# Ocean Rendering

![Water Surface Rendering IFFT](../../../screenshots/ifft_ocean_surface.gif)

# General notes 

    I started it with a sine wave sum, then added gerstner waves, then moved on 
    to Fractal Brownian Motion for the first part.

    For the second part I started with Inverse Discrete Fourier Transform 
    (IDFT) to make sure I understood the concept and then moved on to Inverse 
    Fast Fourier Transform (IFFT) for the optimized version of it. IFFT also 
    allowed the addition of foam through the Jacobian.

    It isn't looking as good as I wanted it to, but the time I gave to myself
    to work on this project came to an end, I may come back to it one day but 
    it's very unlikely.

# Limitations 

### Wave Spectrum 

    In the second part I chose Phillips wave spectrum, although not the best one 
    out there, it's the one referenced in Tessendorf's paper which I used as 
    base. After some research it's possible see that JONSWAP provides some much 
    better looking results.

### Foam 

    Even though I could get the foam working, it's quite hard to make it look 
    good and avoid tilling for smaller patch sizes while also keeping a good 
    resolution. It currently looks fine from an isometric like camera angle and 
    distance but getting closer it's possible to see many fragments and defects 
    in the current foam. I tried to experiment with a noise foam following some 
    Inigo Quilez articles, but it's also didn't look as good as I wanted. 
    Definitely someone with more shader knowledge could get it looking better. 
    Alternatively a texture could be used following the approach of Sea of 
    Thieves.

# Extra implementations 

## Tessellation 

    I implemented distance based tessellation so triangles closer to the camera 
    gets divided into smaller triangles to enhance detail level.

## Frustum Culling
    
    Frustum plane dimensions are sent to tessellation control shader so it 
    doesn't process the triangles outside of it. It also cull the outside 
    triangles that won't be processed by the further stages.

# Missing implementations 

- Better foam 
- JONSWAP wave spectrum
- BRDF 
- HRD Bloom Pass 
- Tone Mapper
- Smaller TODO's in the application

