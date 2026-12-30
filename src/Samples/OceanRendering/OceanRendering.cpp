#include <iostream>

#include "../../src/Core/Application.h"
#include "../../src/Core/GraphicsDevice.h"
#include "../../src/Core/RenderTarget.h"
#include "../../src/Core/Profiler.h"

#include "../../src/Utils/ModelLoader.h"
#include "../../src/Utils/TextureLoader.h"

#include "../../Assets/Camera.h"
#include "../../Assets/Model.h"

#include "./WaveSpectrum/WaveSpectrum.h"

#include <glm.hpp>
#include <gtc/type_ptr.hpp> 

#define PI 3.14159265359
#define WAVES_COUNT 32
#define TEST_PARAMETERS_ENABLED

#ifdef TEST_PARAMETERS_ENABLED
#define QUAD_GRID_VERTEX_COUNT 40
//#define QUAD_GRID_VERTEX_COUNT 400
#define QUAD_VERTEX_DISTANCE 32.0f
#else
// ORIGINAL PARAMETERS
#define QUAD_GRID_VERTEX_COUNT 360
#define QUAD_VERTEX_DISTANCE 32.0f
#endif

#define DISPLACEMENT_MAP_DIMENSION 256 
#define COMPUTE_SHADER_LOCAL_GROUP_SIZE 16 
#define COMPUTE_DISPATCH_GROUPS (DISPLACEMENT_MAP_DIMENSION / COMPUTE_SHADER_LOCAL_GROUP_SIZE)

#define WAVE_SPECTRUM_DIMENSION 256
#define CASCADED_WAVE_SPECTRUM_COUNT 4

// Note: Dispatch group counts should be computed by <target computations size> / <shader local group size> 

/*
    
    Notes on Cacaded wave spectrum.

    Change image of a single level to Texture2DArray with however many levels of cascade we'll have. 

    Adjust the dispatch calls to be based in the cascade level so we don't need to increase the number of IFFT dispatches.
*/

/*
    TODO's:
        - FFT for non-tiling water
           - [x] CPU implementation of Discrete Fourier Transform to understand the algorithm
           - [x] Generate wave spectrum
               - Note: ImGui isn't displaying it properly because it clamps the pixel value in [0.0, 1.0] and doesn't
               show pixels without alpha value populated
           - [x] Fix proper resources resizing/recreation (currently validation layer screams if I change any of wave spectrum parameters)
           - [x] Dispersion Relation
                - [x] Populate it with time
           - [x] CPU implementation of inverse DFT
           - [x] GPU implementation of IDFT 
           - [x] GPU implementation of IDFT for Normals
           - [x] Separate implementation of compute IDFT/FFT waves from FBM waves
           - [x] Disable IDFT
           - [x] Unique switch to toggle debug/test and real parameters
           - [x] IFFT
                - [x] IFFT Height
                - [x] IFFT Slopes
                - [x] Fix window minimizing.
                - [x] IFFT Chopier waves
                - [x] IFFT Jacobian
                    - [x] Jacobian Derivatives
                    - [x] Jacobian Foam 
                    - [x] Jacobian Foam Exponential Decay
                - [x] Cascaded Wave Spectrum.
            - [ ] Parameters fine tuning.
        - BRDF
        - HDR bloom pass(?).
        - cinematic tone mapper for HDR bloom pass(?).
*/

class OceanRendering : public Application::IScene {
public:
	OceanRendering() {
		settings.Title = "OceanRendering.exe";
		settings.Width = 1600;
		settings.Height = 900;
		settings.uiEnabled = true;
	};

	virtual void StartUp()																			override;
	virtual void CleanUp()																			override;
	virtual void Update(const float constantT, const float deltaT, InputSystem::Input& input)		override;
	virtual void RenderScene(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer)		override;
	virtual void RenderUI()																			override;
	virtual void Resize(uint32_t width, uint32_t height)											override;

    struct scene_data {
		alignas(16) glm::mat4 Projection = glm::mat4(1.0f);
		alignas(16) glm::mat4 View = glm::mat4(1.0f);
		alignas(16) glm::vec4 LightPosition = glm::vec4(4000.0f, 4000.0f, 264.0f, 0.25f);           // w is light strength
		alignas(16) glm::vec4 LightColor = glm::vec4(1.0f, 1.0f, 1.0f, 0.0f);                       // w is empty
        alignas(16) glm::vec4 LightProperties = glm::vec4(0.4f, 3.5f, 0.6f, 1.0f);                  // X = Ambient, Y = Diffuse, Z = Specular
        alignas(16) glm::vec4 WaterMaterial = glm::vec4(0.94f, 1.0f, 1.0f, 32.0f);                  // X = Ambient, Y = Diffuse, Z = Specular, W = Shininess
        alignas(16) glm::vec4 WaterColor = glm::vec4(0.00858454f, 0.105058f, 0.0814091f, 0.0f);     // w is empty 
		alignas(16) glm::vec4 Sun = glm::vec4(0.0f, 0.0f, 0.05f, 5.0f);                             // xy -> pos; z -> radius; w -> strength
		alignas(16) glm::vec4 ViewerPosition = glm::vec4(0.0f);
        alignas(16) glm::vec4 Displacement = glm::vec4(2.0f, 0.002f, 0.0f, 0.0f);                   // x -> choppiness scale factor, y -> height map scale factor 
        alignas(16) glm::vec4 LocalSpaceCameraFrustumPlanes[6] = {};
        alignas(4) int Flags = 0;
        alignas(4) int WaveCount = WAVES_COUNT;
        alignas(4) int ActiveWaveSpectrumCascades = CASCADED_WAVE_SPECTRUM_COUNT;
        alignas(4) float SpecularDisplacement = 3.00f;
        alignas(4) float TemporalPhaseExponent = 0.8f;
        alignas(4) float HeightMultiplier = 1.0f;
        alignas(4) float WindAngle = 0.5f;
        alignas(4) float WindSpeed = 2.0f;
        alignas(4) float DragMult = 3.0f;
        alignas(4) float Time = 0.0f;
        alignas(4) float DeltaTime = 0.0f;
        alignas(4) float WaterDepth = 16.5f;
        alignas(4) float SineFBMAmplitude = 0.3f;
        alignas(4) float SineFBMFrequency = 0.05f;
        alignas(4) float SineFBMWaveAmplitudeMultiplier = 0.780f; // must be smaller than 1.0
        alignas(4) float SineFBMFrequencyMultiplier = 1.315;  // must be greater than 1.0
//        alignas(4) float TessellationMinThreshold = 40.0f;
        alignas(4) float TessellationMinThreshold = 100.0f;
        alignas(4) float TessellationMaxThreshold = 2000.0f;
        alignas(4) float TessellationLevelMin = 1.0f;
        alignas(4) float TessellationLevelMax = 32.0f;
//        alignas(4) float TessellationStep = 6.0f;
        alignas(4) float TessellationStep = 3.5f;
        alignas(4) float ReflectionStrength = 0.660f;
        alignas(4) float ImageWidth = 0.0f;
        alignas(4) float ImageHeight = 0.0f;
        alignas(4) float FogDensity = 0.003f;
        alignas(4) float FogHeightFalloff = 0.03f;
        alignas(4) float FresnelGrazingAngle = 3.6f;
        alignas(4) float DispersionRelationWindSpeed = 8.0f;
    } SampleSceneData;

	struct push_constants {
		alignas(16) glm::mat4 Model = glm::mat4(1.0f);
        alignas(16) glm::vec4 Color = glm::vec4(1.0f);
        alignas(4) int IFFT_Stage = 0;
        alignas(4) int IFFT_Flags = 0;
        alignas(4) float IFFT_PIOverL = 0.0f;
        alignas(4) float IFFT_PatchSize[CASCADED_WAVE_SPECTRUM_COUNT];
	} FramePushConstants;

    struct wave_spectrum_data {
        glm::vec2 WindDirection = glm::vec2(0.0f);
        float WindSpeed = 0.0f;

        bool operator !=(const wave_spectrum_data &Other) {
            return (WindDirection != Other.WindDirection
                || WindSpeed != Other.WindSpeed);
        }
    } WaveSpectrumData;

    // Note: we don't need all that to be sent to the GPU.
    // TODO: shrink this data structure when sending to the GPU.
    struct wave_cascade_data {

        alignas(4) float PatchSize = 0.0f;
        alignas(4) float Choppiness = 0.0f;
        alignas(4) float Amplitude = 1.0f;
        alignas(4) float SmallWaveSuppressionThreshold = 0.0f;
        alignas(4) float FoamBias = 0.101f;
        alignas(4) float FoamDecayRate = 5.0f;
        alignas(4) float FoamHeightThreshold = 0.996f;
        alignas(4) float FoamAdd = 0.91f;
        alignas(4) float FoamMicroDetailWeight = 0.0f;
        alignas(4) float Padding1 = 0.0f;
        alignas(4) float Padding2 = 0.0f;
        alignas(4) float Padding3 = 0.0f;

        // Parameters that are different and triggers another spectrum generation
        // I'll put this in a separate function later
        bool operator !=(const wave_cascade_data &Other) {
            return (PatchSize != Other.PatchSize
                || Amplitude != Other.Amplitude
                || SmallWaveSuppressionThreshold != Other.SmallWaveSuppressionThreshold
                || Choppiness != Other.Choppiness);
        }

    } WaveCascade[CASCADED_WAVE_SPECTRUM_COUNT];

//	const glm::vec3 InitialCameraPosition = glm::vec3(-397.0f, 7.0f, -15.0f);
	const glm::vec3 InitialCameraPosition = glm::vec3(-397.0f, 53.0f, -15.0f);

	const float InitialCameraFov	= 45.0f;
	const float InitialCameraYaw	= -2.3f;
	const float InitialCameraPitch	= -1.9f;
private:
    enum IFFTPasses {
        IFFT_Pass_Height_Jacobian_XX,
        IFFT_Pass_Slopes,
        IFFT_Pass_Horizontal_Displacement,
        IFFT_Pass_Jacobian_YY_XY,

        IFFT_Passes_Count
    };

    enum WavePreset {
        Wave_Calm,
        Wave_Moderate,
        Wave_Rough,
        Wave_Storm,

        Wave_PresetCount
    };

    const char *WavePresetUI[WavePreset::Wave_PresetCount] = { "Calm", "Moderate", "Rough", "Storm" };

    WavePreset m_SelectedWavePreset = WavePreset::Wave_Rough;

	Assets::Camera m_Camera = {};

	uint32_t m_ScreenWidth	= 0;
	uint32_t m_ScreenHeight = 0;
    uint32_t m_SampleCount = 0;

    Graphics::Texture m_SkyboxTexture = {};

    std::shared_ptr<Assets::Model> m_WaterModel;
//    std::shared_ptr<Assets::Model> m_SkyboxCube;

    Graphics::RenderPassDescription m_OffscreenRenderPassDescription = {};
    Graphics::RenderPassDescription m_HDRPostEffectsRenderPassDescription = {};

//    Graphics::GPUImage m_DisplacementMap = {};
//    Graphics::GPUImage m_DisplacementNormalMap = {};
    Graphics::GPUImage m_OffscreenPassColor = {};
    Graphics::GPUImage m_OffscreenPassResolvedColor = {};
    Graphics::GPUImage m_OffscreenDepth = {};
    Graphics::GPUImage m_OffscreenResolvedDepth = {};

    Graphics::GPUImage m_PhillipsWaveSpectrum = {};
    Graphics::GPUImage m_WaveDispersionRelationHeight = {};     // XY -> Height, ZW -> Jacobian XX
    Graphics::GPUImage m_WaveDispersionRelationSlopes = {};
    Graphics::GPUImage m_WaveDispersionRelationJacobian = {};   // XY -> Jacobian YY, ZW -> Jacobian XY

    std::unique_ptr<Graphics::MultiAttachmentRenderTarget> m_OffscreenRenderTarget;
    std::unique_ptr<Graphics::MultiAttachmentRenderTarget> m_HDRPostProcessRenderTarget;
	std::unique_ptr<Graphics::PostEffectsRenderTarget> m_PostEffectsRenderTarget;

    Graphics::Shader m_DisplacementComputeShader = {};
    Graphics::Shader m_VertexShader = {};
    Graphics::Shader m_TessellationControlShader = {};
    Graphics::Shader m_TessellationEvaluationShader = {};
	Graphics::Shader m_FragShader = {};

    Graphics::Shader m_HDRPostProcessFragmentShader = {};
    Graphics::PipelineState m_HDRPostProcessPSO = {};

	Graphics::GPUBuffer m_SceneBuffer[Graphics::FRAMES_IN_FLIGHT] = {};
    Graphics::GPUBuffer m_WaveParametersBuffer = {};

    Graphics::PipelineState m_ComputeDisplacementPSO = {};
	Graphics::PipelineState m_DefaultPSO = {};
	Graphics::PipelineState m_WireframePSO = {};

    Graphics::InputLayout m_FrameInputLayout = {};
	VkDescriptorSetLayout m_FrameDescriptorSetLayout = VK_NULL_HANDLE;
	std::array<VkDescriptorSet, Graphics::FRAMES_IN_FLIGHT> m_FrameDescriptorSet = { VK_NULL_HANDLE };
//	std::array<VkDescriptorSet, Graphics::FRAMES_IN_FLIGHT> m_IFFT_DescriptorSet = { VK_NULL_HANDLE };

//    Graphics::InputLayout m_DisplacementComputeInputLayout = {};
//    VkDescriptorSetLayout m_DisplacementDescriptorSetLayout = VK_NULL_HANDLE;
//    std::array<VkDescriptorSet, Graphics::FRAMES_IN_FLIGHT> m_DisplacementComputeDescriptorSet = { VK_NULL_HANDLE };

    VkDescriptorSet m_ImGuiWaveDispersionRelationHeight = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiWaveDispersionRelationSlopes = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiPhillipsWaveSpectrumDescriptorSet = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiDisplacementTextureDescriptorSet = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiDisplacementNormalTextureDescriptorSet = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiIDFTResult = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiIFFTResult_Height = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiIFFTResult_Normal = VK_NULL_HANDLE;
    VkDescriptorSet m_ImGuiIFFTResult_HorizontalDisplacement = VK_NULL_HANDLE;

    Graphics::Shader m_SkyboxVertexShader = {};
    Graphics::Shader m_SkyboxFragmentShader = {};
    Graphics::PipelineState m_SkyboxPSO = {};

    Graphics::Shader m_PostEffectsVertexShader = {};
    Graphics::Shader m_PostEffectsFragmentShader = {};
    Graphics::PipelineState m_PostEffectsPSO = {};

    Graphics::InputLayout m_WaveComputePassesInputLayout = {};
    VkDescriptorSetLayout m_WaveComputePassesSetLayout = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, Graphics::FRAMES_IN_FLIGHT> m_WaveComputePassesSet = { VK_NULL_HANDLE };

    Graphics::PipelineState m_DispersionRelationComputePSO = {};
    Graphics::Shader m_WaveDispersionRelationComputeShader = {};

    Graphics::GPUImage m_IDFTResultImage = {};
    Graphics::PipelineState m_IDFTComputePSO = {};
    Graphics::Shader m_IDFTComputeShader = {};

    VkDescriptorSetLayout m_IFFT_DescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_IFFT_AssembleDescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorSet m_IFFT_AssembleDescriptorSet = VK_NULL_HANDLE;

    std::array<std::array<VkDescriptorSet, 2>, IFFTPasses::IFFT_Passes_Count>  m_IFFT_DescriptorSets = { VK_NULL_HANDLE };
    Graphics::PipelineState m_IFFT_PSO = {};
    Graphics::PipelineState m_IFFT_HorizontalDisplacementPSO = {};
    Graphics::PipelineState m_IFFT_AssemblePSO = {};
    Graphics::Shader m_IFFT_ComputeShader = {};
    Graphics::Shader m_IFFT_HorizontalDisplacementComputeShader = {};
    Graphics::Shader m_IFFT_AssembleComputeShader = {};
    Graphics::InputLayout m_IFFT_InputLayout = {};
    Graphics::InputLayout m_IFFT_AssembleInputLayout = {};
    Graphics::GPUImage m_IFFT_PingPongBuffers[2] = {};
    Graphics::GPUImage m_IFFT_Result[2];
    Graphics::GPUImage m_DisplacementMap = {};        // Height, Slope X, Slope Y, Jacobian
    Graphics::GPUImage m_NormalMap = {};        // Height, Slope X, Slope Y, Jacobian

    glm::vec2 m_AverageWaveDirection = glm::vec2(1.0f, 0.0f);

    glm::mat4 m_WaterModelMatrix = glm::mat4(1.0f);

    float m_SkyboxCubeSize = 2000.0f;
    float m_SkyboxRotation = 234.0f;
    float m_CameraFrustumOffset = 10.0f;

    bool m_RenderWireframe = false;
    bool m_DebugRenderNormals = false;
    bool m_CircularWavesEnabled = false;
    bool m_DebugRenderWorldSpacePos = false;
    bool m_FractalBrownianMotionDomainWarpingEnabled = true;
    bool m_TessellationEnabled = true;

#ifdef TEST_PARAMETERS_ENABLED
    bool m_ReflectionEnabled = false;
    bool m_RenderSkybox = false;
#else
    bool m_ReflectionEnabled = true;
    bool m_RenderSkybox = true;
#endif

    bool m_NoiseFoamEnabled = false;
    bool m_FogEnabled = false;
    bool m_RandomWaveDirectionEnabled = true;
    bool m_GenerateNormalPerFragment = true;
    bool m_GPUCullingFreeze = false;
    bool m_ResizeComputeResources = false;
    bool m_RegenerateIDFTResources = false;

    bool m_FBMWavesEnabled = false;
    bool m_IDFTWavesEnabled = false;
    bool m_IFFTWavesEnabled = true;
    bool m_IFFTHorizontalWavesEnabled = true;
    bool m_RegenerateIFFTResources = false;
    bool m_ResizeIFFTResources = false;
    bool m_RenderWaveDisplacementCascades = false;
    bool m_RenderWaveSpectrumCascades = false;
    bool m_RenderDispersionRelationHeightCascades = false;
    bool m_RenderSlopeJacobian = false;

    // Note: Should always start with true (can be fixed, I'm just not in the mood).
    bool m_DispersionRelationEnabled = true;

private:

    void CreateWaveComputePassesResources(bool ImageResizeOnly);
    void CreateWaveSpectrum();
    void CreateDispersionRelationWaveResources(const VkCommandBuffer *CommandBuffer = 0);
    void CreateIDFTComputeResources(const VkCommandBuffer *CommandBuffer = 0);
    void GenerateAndUploadWaveSpectrumData(Graphics::GPUImage *Target, const VkCommandBuffer *CommandBuffer = 0);

    void CreateDisplaySizeDependentResources(const uint32_t width, const uint32_t height);
    void RenderSkybox(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer);
    void RenderCube(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer, Graphics::PipelineState *pipeline);
    void RenderPostEffects(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer, Graphics::PipelineState *pipeline);
    void RenderModel(const VkCommandBuffer& commandBuffer, const uint32_t currentFrame, const std::shared_ptr<Assets::Model>& model, const Graphics::PipelineState& pipeline, const push_constants& pushContants) const;
    void ComputePass(
        const uint32_t currentFrame, 
        const VkCommandBuffer& commandBuffer, 
        Graphics::PipelineState *pipeline,
        uint32_t dispatchGroupsX, 
        uint32_t dispatchGroupsY,
        uint32_t dispatchGroupsZ = 1) const;
//    void DispersionRelationPass(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer, Graphics::PipelineState *pipeline) const;

    glm::vec2 CalculateScreenSpaceLightPos(const glm::mat4& Projection, const glm::mat4& View, const glm::vec3& WorldSpaceLightPos);
   
    void CreateIFFTResources(bool ImageResizeOnly = false, const VkCommandBuffer *CommandBuffer = 0);
    void WriteIFFTDescriptorSets(const VkCommandBuffer *CommandBuffer = 0);
    void DestroyIFFTResources();
    void DispersionRelation(const uint32_t currentFrame, const VkCommandBuffer &commandBuffer);
    void IFFT(
        const uint32_t CurrentFrame, 
        const VkCommandBuffer &CommandBuffer, 
        const Graphics::PipelineState &Pipeline,
        std::array<VkDescriptorSet, 2> PassDescriptorSets,
        const bool ResultInFirstHalf);

    void GenerateWaveCascade(WavePreset SelectedWavePreset);

    void CopyMultilayerImage(
        const VkCommandBuffer *CommandBuffer,
        Graphics::GPUImage *Source,
        Graphics::GPUImage *Target,
        uint32_t SourceWidth,
        uint32_t SourceHeight,
        int32_t StartingPositionX,
        int32_t StartingPositionY);
 };

void OceanRendering::CopyMultilayerImage(
    const VkCommandBuffer *CommandBuffer,
    Graphics::GPUImage *Source,
    Graphics::GPUImage *Target,
    uint32_t SourceWidth,
    uint32_t SourceHeight,
    int32_t StartingPositionX,
    int32_t StartingPositionY) {

    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    const uint32_t GapBetweenImages = 20;

    if (!Source || !Target || !Source->Created || !Target->Created || SourceWidth == 0 || SourceHeight == 0) {
        return;
    }

    const ResourceState OriginalSourceResourceState = gfxDevice->ConvertImageLayoutToResourceState(Source->ImageLayout);
    const ResourceState OriginalTargetResourceState =  gfxDevice->ConvertImageLayoutToResourceState(Target->ImageLayout);

    gfxDevice->TransitionImageLayout(CommandBuffer, *Source, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::COPY_SRC));
    gfxDevice->TransitionImageLayout(CommandBuffer, *Target, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::COPY_DST));

    int32_t StartingX = StartingPositionX + GapBetweenImages;
    int32_t StartingY = StartingPositionY + GapBetweenImages;

    const uint32_t Width = SourceWidth > Source->Description.Width ? Source->Description.Width : SourceWidth;
    const uint32_t Height = SourceHeight > Source->Description.Height ? Source->Description.Height : SourceHeight;

    for (size_t LayerIndex = 0; LayerIndex < SampleSceneData.ActiveWaveSpectrumCascades; LayerIndex++) {
        gfxDevice->CopyImage(CommandBuffer, Source, Target, Width, Height, StartingX, StartingY, LayerIndex, 0);

        StartingX += Width + GapBetweenImages;

        if (StartingX > Target->Description.Width || StartingX + Width > Target->Description.Width) {
            StartingY += Height + GapBetweenImages;
            StartingX = StartingPositionX + GapBetweenImages;
        }

        if (StartingY > Target->Description.Height || StartingY + Height > Target->Description.Height) {
            break;
        }
    }

    gfxDevice->TransitionImageLayout(CommandBuffer, *Source, gfxDevice->ConvertResourceStateToImageLayout(OriginalSourceResourceState));
    gfxDevice->TransitionImageLayout(CommandBuffer, *Target, gfxDevice->ConvertResourceStateToImageLayout(OriginalTargetResourceState));
}

void OceanRendering::GenerateWaveCascade(WavePreset SelectedWavePreset) {
    switch (SelectedWavePreset) {
    default:
    case WavePreset::Wave_Calm:
        {
            WaveSpectrumData.WindDirection = glm::normalize(glm::vec2(1.0f, 0.25f));
            WaveSpectrumData.WindSpeed     = 10.0f;

            WaveCascade[0].PatchSize     = 163.0f;
            WaveCascade[0].Choppiness    = 0.30f;
            WaveCascade[0].Amplitude     = 6.5f;
            WaveCascade[0].SmallWaveSuppressionThreshold = 35.0f;
            WaveCascade[0].FoamBias      = 0.05f;
            WaveCascade[0].FoamHeightThreshold = 0.60f;
            WaveCascade[0].FoamAdd       = 0.20f;
            WaveCascade[0].FoamDecayRate = 8.5f;

            WaveCascade[1].PatchSize     = 37.0f;
            WaveCascade[1].Choppiness    = 0.25f;
            WaveCascade[1].Amplitude     = 5.0f;
            WaveCascade[1].SmallWaveSuppressionThreshold = 7.0f;
            WaveCascade[1].FoamBias      = 0.05f;
            WaveCascade[1].FoamHeightThreshold = 0.65f;
            WaveCascade[1].FoamAdd       = 0.15f;
            WaveCascade[1].FoamDecayRate = 8.5f;

            WaveCascade[2].PatchSize     = 7.3f;
            WaveCascade[2].Choppiness    = 0.18f;
            WaveCascade[2].Amplitude     = 3.5f;
            WaveCascade[2].SmallWaveSuppressionThreshold = 1.4f;
            WaveCascade[2].FoamBias      = 0.02f;
            WaveCascade[2].FoamHeightThreshold = 0.80f;
            WaveCascade[2].FoamAdd       = 0.05f;
            WaveCascade[2].FoamDecayRate = 8.5f;

            WaveCascade[3].PatchSize     = 1.4f;
            WaveCascade[3].Choppiness    = 0.12f;
            WaveCascade[3].Amplitude     = 2.0f;
            WaveCascade[3].SmallWaveSuppressionThreshold = 0.05f;
            WaveCascade[3].FoamBias      = 0.0f;
            WaveCascade[3].FoamHeightThreshold = 1.0f; // Suppress foam on tiny ripples
            WaveCascade[3].FoamAdd       = 0.0f;
            WaveCascade[3].FoamDecayRate = 8.5f;
        } break;

    case WavePreset::Wave_Moderate:
        {
            WaveSpectrumData.WindDirection = glm::normalize(glm::vec2(1.0f, 0.15f));
            WaveSpectrumData.WindSpeed     = 36.0f;

            WaveCascade[0].PatchSize     = 211.0f;
            WaveCascade[0].Choppiness    = 0.62f;
            WaveCascade[0].Amplitude     = 22.0f;
            WaveCascade[0].SmallWaveSuppressionThreshold = 45.0f;
            WaveCascade[0].FoamBias      = 0.18f;
            WaveCascade[0].FoamHeightThreshold = 0.32f;
            WaveCascade[0].FoamAdd       = 0.65f;
            WaveCascade[0].FoamDecayRate = 5.5f;

            WaveCascade[1].PatchSize     = 47.0f;
            WaveCascade[1].Choppiness    = 0.48f;
            WaveCascade[1].Amplitude     = 16.0f;
            WaveCascade[1].SmallWaveSuppressionThreshold = 9.5f;
            WaveCascade[1].FoamBias      = 0.14f;
            WaveCascade[1].FoamHeightThreshold = 0.36f;
            WaveCascade[1].FoamAdd       = 0.50f;
            WaveCascade[1].FoamDecayRate = 5.5f;

            WaveCascade[2].PatchSize     = 9.7f;
            WaveCascade[2].Choppiness    = 0.34f;
            WaveCascade[2].Amplitude     = 10.0f;
            WaveCascade[2].SmallWaveSuppressionThreshold = 1.9f;
            WaveCascade[2].FoamBias      = 0.08f;
            WaveCascade[2].FoamHeightThreshold = 0.45f;
            WaveCascade[2].FoamAdd       = 0.30f;
            WaveCascade[2].FoamDecayRate = 5.5f;

            WaveCascade[3].PatchSize     = 1.9f;
            WaveCascade[3].Choppiness    = 0.20f;
            WaveCascade[3].Amplitude     = 5.5f;
            WaveCascade[3].SmallWaveSuppressionThreshold = 0.15f;
            WaveCascade[3].FoamBias      = 0.0f;
            WaveCascade[3].FoamHeightThreshold = 0.90f;
            WaveCascade[3].FoamAdd       = 0.05f;
            WaveCascade[3].FoamDecayRate = 5.5f;
        } break;

    case WavePreset::Wave_Rough:
        {
            WaveSpectrumData.WindDirection                  = glm::normalize(glm::vec2(1.02f, -0.48f));
            WaveSpectrumData.WindSpeed                      = 500.0f;

            WaveCascade[0].Amplitude                        = 150.0f;
            WaveCascade[0].SmallWaveSuppressionThreshold    = 15.0f;
            WaveCascade[0].Choppiness                       = -1.0f;
            WaveCascade[0].PatchSize                        = 1997.0f;
            WaveCascade[0].FoamBias                         = 2.3f;
            WaveCascade[0].FoamDecayRate                    = 2.5f;
            WaveCascade[0].FoamHeightThreshold              = 0.0f;
            WaveCascade[0].FoamAdd                          = 0.5f;
            WaveCascade[0].FoamMicroDetailWeight            = 0.5f;       // Index 0 holds edge softness!!

            WaveCascade[1].Amplitude                        = 100.0f;
            WaveCascade[1].SmallWaveSuppressionThreshold    = 7.0f;
            WaveCascade[1].Choppiness                       = -3.0f;
            WaveCascade[1].PatchSize                        = 941.0f;
            WaveCascade[1].FoamBias                         = 2.0f;
            WaveCascade[1].FoamDecayRate                    = 1.5f;
            WaveCascade[1].FoamHeightThreshold              = 0.5f;
            WaveCascade[1].FoamAdd                          = 0.4f;
            WaveCascade[1].FoamMicroDetailWeight            = 0.090f;

            WaveCascade[2].Amplitude                        = 70.0f;
            WaveCascade[2].SmallWaveSuppressionThreshold    = 0.5f;
            WaveCascade[2].Choppiness                       = -3.0f;
            WaveCascade[2].PatchSize                        = 257.0f;
            WaveCascade[2].FoamBias                         = 1.5f;
            WaveCascade[2].FoamDecayRate                    = 1.5f;
            WaveCascade[2].FoamHeightThreshold              = 0.5f;
            WaveCascade[2].FoamAdd                          = 0.4f;
            WaveCascade[2].FoamMicroDetailWeight            = 0.26f;

            WaveCascade[3].Amplitude                        = 50.0f;
            WaveCascade[3].SmallWaveSuppressionThreshold    = 0.0f;
            WaveCascade[3].Choppiness                       = -8.0f;
            WaveCascade[3].PatchSize                        = 97.0f;
            WaveCascade[3].FoamBias                         = 1.23f;
            WaveCascade[3].FoamDecayRate                    = 1.5f;
            WaveCascade[3].FoamHeightThreshold              = 0.082f;
            WaveCascade[3].FoamAdd                          = 0.46f;
            WaveCascade[3].FoamMicroDetailWeight            = 0.76f;
        
        } break;

    case WavePreset::Wave_Storm:
        {
            WaveSpectrumData.WindDirection                  = glm::normalize(glm::vec2(1.02f, -0.48f));
            WaveSpectrumData.WindSpeed                      = 2500.0f;

            WaveCascade[0].Amplitude                        = 1150.0f;
            WaveCascade[0].SmallWaveSuppressionThreshold    = 15.0f;
            WaveCascade[0].Choppiness                       = -0.5f;
            WaveCascade[0].PatchSize                        = 997.0f;
            WaveCascade[0].FoamBias                         = 2.3f;
            WaveCascade[0].FoamDecayRate                    = 2.5f;
            WaveCascade[0].FoamHeightThreshold              = 0.0f;
            WaveCascade[0].FoamAdd                          = 0.5f;
            WaveCascade[0].FoamMicroDetailWeight            = 0.5f;       // Index 0 holds edge softness!!

            WaveCascade[1].Amplitude                        = 700.0f;
            WaveCascade[1].SmallWaveSuppressionThreshold    = 7.0f;
            WaveCascade[1].Choppiness                       = -1.0f;
            WaveCascade[1].PatchSize                        = 541.0f;
            WaveCascade[1].FoamBias                         = 2.0f;
            WaveCascade[1].FoamDecayRate                    = 1.5f;
            WaveCascade[1].FoamHeightThreshold              = 1.3f;
            WaveCascade[1].FoamAdd                          = 0.4f;
            WaveCascade[1].FoamMicroDetailWeight            = 0.210f;

            WaveCascade[2].Amplitude                        = 500.0f;
            WaveCascade[2].SmallWaveSuppressionThreshold    = 1.0f;
            WaveCascade[2].Choppiness                       = -2.0f;
            WaveCascade[2].PatchSize                        = 257.0f;
            WaveCascade[2].FoamBias                         = 1.5f;
            WaveCascade[2].FoamDecayRate                    = 1.5f;
            WaveCascade[2].FoamHeightThreshold              = 1.0f;
            WaveCascade[2].FoamAdd                          = 0.4f;
            WaveCascade[2].FoamMicroDetailWeight            = 0.0f;

            WaveCascade[3].Amplitude                        = 200.0f;
            WaveCascade[3].SmallWaveSuppressionThreshold    = 0.0f;
            WaveCascade[3].Choppiness                       = -3.0f;
            WaveCascade[3].PatchSize                        = 97.0f;
            WaveCascade[3].FoamBias                         = 1.33f;
            WaveCascade[3].FoamDecayRate                    = 1.5f;
            WaveCascade[3].FoamHeightThreshold              = 0.1f;
            WaveCascade[3].FoamAdd                          = 0.46f;
            WaveCascade[3].FoamMicroDetailWeight            = 0.35f;
        } break;
    }
}

void OceanRendering::WriteIFFTDescriptorSets(const VkCommandBuffer *CommandBuffer) {

    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    uint32_t SourceIndex = 1;
    uint32_t TargetIndex = 0;

    gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_Result[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_Result[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));

    for (size_t IFFTPingPongIndex = 0; IFFTPingPongIndex < 2; IFFTPingPongIndex++) {

        gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_PingPongBuffers[TargetIndex], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
        gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_PingPongBuffers[SourceIndex], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[0], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Height_Jacobian_XX][IFFTPingPongIndex], 
            gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE), 
            m_WaveDispersionRelationHeight.ImageViews[1], 
            m_WaveDispersionRelationHeight.ImageSampler);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[1], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Height_Jacobian_XX][IFFTPingPongIndex], 
            m_IFFT_PingPongBuffers[SourceIndex]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[2], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Height_Jacobian_XX][IFFTPingPongIndex], 
            m_IFFT_PingPongBuffers[TargetIndex]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[3], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Height_Jacobian_XX][IFFTPingPongIndex], 
            m_IFFT_Result[0]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[0], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Slopes][IFFTPingPongIndex], 
            gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE), 
            m_WaveDispersionRelationSlopes.ImageViews[1], 
            m_WaveDispersionRelationSlopes.ImageSampler);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[1], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Slopes][IFFTPingPongIndex], 
            m_IFFT_PingPongBuffers[SourceIndex]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[2], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Slopes][IFFTPingPongIndex], 
            m_IFFT_PingPongBuffers[TargetIndex]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[3], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Slopes][IFFTPingPongIndex], 
            m_IFFT_Result[0]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[0], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Horizontal_Displacement][IFFTPingPongIndex], 
            gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE), 
            m_WaveDispersionRelationHeight.ImageViews[1], 
            m_WaveDispersionRelationHeight.ImageSampler);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[1], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Horizontal_Displacement][IFFTPingPongIndex], 
            m_IFFT_PingPongBuffers[SourceIndex]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[2], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Horizontal_Displacement][IFFTPingPongIndex], 
            m_IFFT_PingPongBuffers[TargetIndex]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[3], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Horizontal_Displacement][IFFTPingPongIndex], 
            m_IFFT_Result[1]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[0], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Jacobian_YY_XY][IFFTPingPongIndex], 
            gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE), 
            m_WaveDispersionRelationJacobian.ImageViews[1], 
            m_WaveDispersionRelationJacobian.ImageSampler);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[1], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Jacobian_YY_XY][IFFTPingPongIndex], 
            m_IFFT_PingPongBuffers[SourceIndex]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[2], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Jacobian_YY_XY][IFFTPingPongIndex], 
            m_IFFT_PingPongBuffers[TargetIndex]);

        gfxDevice->WriteDescriptor(
            m_IFFT_InputLayout.bindings[3], 
            m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Jacobian_YY_XY][IFFTPingPongIndex], 
            m_IFFT_Result[1]);

        TargetIndex = 1;
        SourceIndex = 0;
    }
}

void OceanRendering::CreateIFFTResources(bool ImageResizeOnly, const VkCommandBuffer *CommandBuffer) {

    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    Graphics::ImageDescription ImageDescription = {
        .Width          = WAVE_SPECTRUM_DIMENSION,
        .Height         = WAVE_SPECTRUM_DIMENSION,
        .MipLevels      = 1,
        .LayerCount     = CASCADED_WAVE_SPECTRUM_COUNT,
        .Format         = gfxDevice->ConvertFormat(Graphics::Format::R32G32B32A32_FLOAT),
        .Tiling         = VK_IMAGE_TILING_OPTIMAL,
        .Usage          = static_cast<VkImageUsageFlagBits>(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT),
        .MemoryProperty = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        .AspectFlags    = VK_IMAGE_ASPECT_COLOR_BIT,
        .ViewType       = CASCADED_WAVE_SPECTRUM_COUNT > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D,
        .MsaaSamples    = static_cast<VkSampleCountFlagBits>(1),
        .ImageType      = VK_IMAGE_TYPE_2D,
        .AddressMode    = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .AspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
    };

    gfxDevice->WaitIdle();
    gfxDevice->DestroyImage(m_IFFT_PingPongBuffers[0]);
    gfxDevice->DestroyImage(m_IFFT_PingPongBuffers[1]);
    gfxDevice->DestroyImage(m_IFFT_Result[0]);
    gfxDevice->DestroyImage(m_IFFT_Result[1]);
    gfxDevice->DestroyImage(m_DisplacementMap);
    gfxDevice->DestroyImage(m_NormalMap);

    gfxDevice->CreateImage(m_IFFT_PingPongBuffers[0], ImageDescription);
    gfxDevice->CreateImage(m_IFFT_PingPongBuffers[1], ImageDescription);
    gfxDevice->CreateImage(m_IFFT_Result[0], ImageDescription);
    gfxDevice->CreateImage(m_IFFT_Result[1], ImageDescription);
    gfxDevice->CreateImage(m_DisplacementMap, ImageDescription);
    gfxDevice->CreateImage(m_NormalMap, ImageDescription);

    gfxDevice->CreateImageView(m_IFFT_PingPongBuffers[0]);
    gfxDevice->CreateImageView(m_IFFT_PingPongBuffers[1]);
    gfxDevice->CreateImageView(m_IFFT_Result[0]);
    gfxDevice->CreateImageView(m_IFFT_Result[1]);
    gfxDevice->CreateImageView(m_DisplacementMap);
    gfxDevice->CreateImageView(m_NormalMap);

    gfxDevice->CreateImageSampler(m_IFFT_PingPongBuffers[0]);
    gfxDevice->CreateImageSampler(m_IFFT_PingPongBuffers[1]);
    gfxDevice->CreateImageSampler(m_IFFT_Result[0]);
    gfxDevice->CreateImageSampler(m_IFFT_Result[1]);
    gfxDevice->CreateImageSampler(m_DisplacementMap);
    gfxDevice->CreateImageSampler(m_NormalMap);

    gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_PingPongBuffers[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_PingPongBuffers[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_Result[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_Result[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_NormalMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
//        gfxDevice->TransitionImageLayout(*CommandBuffer, m_HorizontalDisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::COPY_DST));

    m_ImGuiIFFTResult_Height = ImGui_ImplVulkan_AddTexture(
        m_DisplacementMap.ImageSampler, 
        m_DisplacementMap.ImageView, 
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    m_ImGuiIFFTResult_Normal = ImGui_ImplVulkan_AddTexture(
        m_NormalMap.ImageSampler, 
        m_NormalMap.ImageView, 
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    m_IFFT_InputLayout = {
        .pushConstants = {},
        .bindings = {
            { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },   // First pass source 
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },   // Source Buffer
            { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },            // Target Buffer
            { 3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },            // Result Write
        }
    };

    m_IFFT_AssembleInputLayout = {
        .pushConstants = {},
        .bindings = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },           // Wave parameters
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },   // IFFT Result 0
            { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },   // IFFT Result 1
            { 3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },            // Resulting Height Map (R -> Displacement X, G -> Height, B -> Displacement Z, A -> 1)
            { 4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },            // Resulting Normal Map (R -> Slope X, G -> Jacobian, B -> Slope Z, A -> 1);
        }
    };

    gfxDevice->TransitionImageLayout(CommandBuffer, m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_NormalMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));

    if (ImageResizeOnly) {
        gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_PingPongBuffers[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
        gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_PingPongBuffers[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

        gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_Result[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
        gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_Result[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

        gfxDevice->WriteDescriptor(m_IFFT_AssembleInputLayout.bindings[0], m_IFFT_AssembleDescriptorSet, m_WaveParametersBuffer);

        gfxDevice->WriteDescriptor(
            m_IFFT_AssembleInputLayout.bindings[1], 
            m_IFFT_AssembleDescriptorSet, 
            gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE),
            m_IFFT_Result[0].ImageViews[0],
            m_IFFT_Result[0].ImageSampler);

        gfxDevice->WriteDescriptor(
            m_IFFT_AssembleInputLayout.bindings[2], 
            m_IFFT_AssembleDescriptorSet, 
            gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE),
            m_IFFT_Result[1].ImageViews[0],
            m_IFFT_Result[1].ImageSampler);

        gfxDevice->WriteDescriptor(m_IFFT_AssembleInputLayout.bindings[3], m_IFFT_AssembleDescriptorSet, m_DisplacementMap);
        gfxDevice->WriteDescriptor(m_IFFT_AssembleInputLayout.bindings[4], m_IFFT_AssembleDescriptorSet, m_NormalMap);

        WriteIFFTDescriptorSets(CommandBuffer);

        return;
    }

    gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_PingPongBuffers[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_IFFT_PingPongBuffers[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    gfxDevice->CreateDescriptorSetLayout(m_IFFT_DescriptorSetLayout, m_IFFT_InputLayout.bindings);

    for (size_t IFFTPingPongIndex = 0; IFFTPingPongIndex < 2; IFFTPingPongIndex++) {
        gfxDevice->CreateDescriptorSet(m_IFFT_DescriptorSetLayout, m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Height_Jacobian_XX][IFFTPingPongIndex]);
        gfxDevice->CreateDescriptorSet(m_IFFT_DescriptorSetLayout, m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Slopes][IFFTPingPongIndex]);
        gfxDevice->CreateDescriptorSet(m_IFFT_DescriptorSetLayout, m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Horizontal_Displacement][IFFTPingPongIndex]);
        gfxDevice->CreateDescriptorSet(m_IFFT_DescriptorSetLayout, m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Jacobian_YY_XY][IFFTPingPongIndex]);
    }

    gfxDevice->CreateDescriptorSetLayout(m_IFFT_AssembleDescriptorSetLayout, m_IFFT_AssembleInputLayout.bindings);

    gfxDevice->CreateDescriptorSet(m_IFFT_AssembleDescriptorSetLayout, m_IFFT_AssembleDescriptorSet);

    gfxDevice->WriteDescriptor(m_IFFT_AssembleInputLayout.bindings[0], m_IFFT_AssembleDescriptorSet, m_WaveParametersBuffer);
    gfxDevice->WriteDescriptor(m_IFFT_AssembleInputLayout.bindings[1], m_IFFT_AssembleDescriptorSet, m_IFFT_Result[0]);
    gfxDevice->WriteDescriptor(m_IFFT_AssembleInputLayout.bindings[2], m_IFFT_AssembleDescriptorSet, m_IFFT_Result[1]);
    gfxDevice->WriteDescriptor(m_IFFT_AssembleInputLayout.bindings[3], m_IFFT_AssembleDescriptorSet, m_DisplacementMap);
    gfxDevice->WriteDescriptor(m_IFFT_AssembleInputLayout.bindings[4], m_IFFT_AssembleDescriptorSet, m_NormalMap);

    WriteIFFTDescriptorSets(CommandBuffer);

    gfxDevice->TransitionImageLayout(m_IFFT_PingPongBuffers[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(m_IFFT_PingPongBuffers[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(m_IFFT_Result[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(m_IFFT_Result[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));

    Graphics::PipelineStateDescription IFFT_HeightSlopeXPipelineDescription = {};
    IFFT_HeightSlopeXPipelineDescription.Name = "IFFT Default PSO";
    IFFT_HeightSlopeXPipelineDescription.computeShader = &m_IFFT_ComputeShader;
    IFFT_HeightSlopeXPipelineDescription.psoInputLayout.push_back(m_FrameInputLayout);
    IFFT_HeightSlopeXPipelineDescription.psoInputLayout.push_back(m_IFFT_InputLayout);

    gfxDevice->CreatePipelineState(IFFT_HeightSlopeXPipelineDescription, m_IFFT_PSO, 0);

    Graphics::PipelineStateDescription IFFT_HorizontalDisplacementPipelineDescription = {};
    IFFT_HorizontalDisplacementPipelineDescription.Name = "IFFT Horizontal Displacement Optimization PSO";
    IFFT_HorizontalDisplacementPipelineDescription.computeShader = &m_IFFT_HorizontalDisplacementComputeShader;
    IFFT_HorizontalDisplacementPipelineDescription.psoInputLayout.push_back(m_FrameInputLayout);
    IFFT_HorizontalDisplacementPipelineDescription.psoInputLayout.push_back(m_IFFT_InputLayout);

    gfxDevice->CreatePipelineState(IFFT_HorizontalDisplacementPipelineDescription, m_IFFT_HorizontalDisplacementPSO, 0);

    Graphics::PipelineStateDescription IFFT_AssemblePipelineDescription = {};
    IFFT_AssemblePipelineDescription.Name = "IFFT Assemble PSO";
    IFFT_AssemblePipelineDescription.computeShader = &m_IFFT_AssembleComputeShader;
    IFFT_AssemblePipelineDescription.psoInputLayout.push_back(m_FrameInputLayout);
    IFFT_AssemblePipelineDescription.psoInputLayout.push_back(m_IFFT_AssembleInputLayout);

    gfxDevice->CreatePipelineState(IFFT_AssemblePipelineDescription, m_IFFT_AssemblePSO, 0);
}

void OceanRendering::DestroyIFFTResources() {
    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    gfxDevice->DestroyImage(m_IFFT_PingPongBuffers[0]);
    gfxDevice->DestroyImage(m_IFFT_PingPongBuffers[1]);
    gfxDevice->DestroyImage(m_IFFT_Result[0]);
    gfxDevice->DestroyImage(m_IFFT_Result[1]);
    gfxDevice->DestroyImage(m_DisplacementMap);
    gfxDevice->DestroyImage(m_NormalMap);

    gfxDevice->DestroyShader(m_IFFT_ComputeShader);
    gfxDevice->DestroyShader(m_IFFT_HorizontalDisplacementComputeShader);
    gfxDevice->DestroyShader(m_IFFT_AssembleComputeShader);

    gfxDevice->DestroyPipeline(m_IFFT_PSO);
    gfxDevice->DestroyPipeline(m_IFFT_HorizontalDisplacementPSO);
    gfxDevice->DestroyPipeline(m_IFFT_AssemblePSO);

    gfxDevice->DestroyDescriptorSetLayout(m_IFFT_DescriptorSetLayout);
    gfxDevice->DestroyDescriptorSetLayout(m_IFFT_AssembleDescriptorSetLayout);
}

void OceanRendering::DispersionRelation(const uint32_t currentFrame, const VkCommandBuffer &commandBuffer) {

    SCOPED_PROFILER_US("OceanRendering::DispersionRelation");

    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    gfxDevice->BindDescriptorSet(m_WaveComputePassesSet[currentFrame], commandBuffer, m_DispersionRelationComputePSO.pipelineLayout, 1, 1, false);
    gfxDevice->TransitionImageLayout(commandBuffer, m_WaveDispersionRelationHeight, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(commandBuffer, m_WaveDispersionRelationSlopes, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(commandBuffer, m_WaveDispersionRelationJacobian, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::UNORDERED_ACCESS));
    
    uint32_t dispersionRelationDispatchGroup = (WAVE_SPECTRUM_DIMENSION /  COMPUTE_SHADER_LOCAL_GROUP_SIZE);

    ComputePass(currentFrame, commandBuffer, &m_DispersionRelationComputePSO, dispersionRelationDispatchGroup, dispersionRelationDispatchGroup, SampleSceneData.ActiveWaveSpectrumCascades);
    gfxDevice->TransitionImageLayout(commandBuffer, m_WaveDispersionRelationHeight, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(commandBuffer, m_WaveDispersionRelationSlopes, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(commandBuffer, m_WaveDispersionRelationJacobian, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));
}

void OceanRendering::IFFT(
    const uint32_t CurrentFrame, 
    const VkCommandBuffer &CommandBuffer, 
    const Graphics::PipelineState &Pipeline,
    std::array<VkDescriptorSet, 2> PassDescriptorSets,
    const bool ResultInFirstHalf) {
    
	SCOPED_PROFILER_US("OceanRendering::IFFT");

    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    gfxDevice->TransitionImageLayout(
        CommandBuffer, 
        m_IFFT_PingPongBuffers[0], 
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS)
    );

    gfxDevice->TransitionImageLayout(
        CommandBuffer,
        m_IFFT_PingPongBuffers[1],
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE)
    );

    const uint32_t N = WAVE_SPECTRUM_DIMENSION;

    // Squared images
    const size_t Passes = std::log2(N);

    const uint32_t DispatchGroup = N / 16;
    const uint32_t ExternalPasses = 2;

    uint32_t WriteBufferIndex = 0;
    uint32_t ReadBufferIndex = 1;

    vkCmdBindPipeline(CommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, Pipeline.pipeline);

    //  - Run a 1D IFFT on all rows independently
    //  - Run a 1D IFFT on all columns independently

    for (size_t ExternalPass = 0; ExternalPass < ExternalPasses; ExternalPass++) {

        for (size_t CurrentPass = 0; CurrentPass < Passes; CurrentPass++) {

            const bool FirstOverallPass = CurrentPass == 0 && ExternalPass == 0;
            const bool LastOverallPass = ((ExternalPass == 1) && (CurrentPass == Passes - 1));
            const bool Vertical = (ExternalPass == 1);

            /*
                Shader expects the following flag structure:
                    Vertical pass | Last overall pass | First overall pass
            */

            FramePushConstants.IFFT_Stage = CurrentPass;
            FramePushConstants.IFFT_PIOverL = (PI / (1 << CurrentPass));
            FramePushConstants.IFFT_Flags = (
                    ResultInFirstHalf   << 3
                |   Vertical            << 2
                |   LastOverallPass     << 1
                |   FirstOverallPass);

            gfxDevice->TransitionImageLayout(
                    CommandBuffer,
                    m_IFFT_PingPongBuffers[WriteBufferIndex],
                    gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));

            gfxDevice->TransitionImageLayout(
                    CommandBuffer,
                    m_IFFT_PingPongBuffers[ReadBufferIndex],
                    gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

            gfxDevice->BindDescriptorSet(PassDescriptorSets[WriteBufferIndex], CommandBuffer, Pipeline.pipelineLayout, 1, 1, false);

            vkCmdPushConstants(CommandBuffer, Pipeline.pipelineLayout, VK_SHADER_STAGE_ALL, 0, sizeof(push_constants), &FramePushConstants);

            ComputePass(CurrentFrame, CommandBuffer, 0, DispatchGroup, DispatchGroup, SampleSceneData.ActiveWaveSpectrumCascades); 

            uint32_t Temp = WriteBufferIndex;
            WriteBufferIndex = ReadBufferIndex;
            ReadBufferIndex = Temp;
        }
    }

    gfxDevice->TransitionImageLayout(
        CommandBuffer, 
        m_IFFT_PingPongBuffers[0], 
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE)
    );

    gfxDevice->TransitionImageLayout(
        CommandBuffer,
        m_IFFT_PingPongBuffers[1],
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS)
    );
}

void OceanRendering::CreateWaveComputePassesResources(bool ImageResizeOnly) {
    
    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    m_WaveComputePassesInputLayout = {
        .pushConstants = {},
        .bindings = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },           // Wave specific parameters
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },   // Wave Spectrum 
            { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },            // Dispersion relation height storage
            { 3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },            // Dispersion relation slopes storage
            { 4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },            // Dispersion relation jacobian storage
        }
    };

    if (ImageResizeOnly) {
        for (int FrameIndex = 0; FrameIndex < Graphics::FRAMES_IN_FLIGHT; FrameIndex++) {
            gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[1], m_WaveComputePassesSet[FrameIndex], m_PhillipsWaveSpectrum);
            gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[2], m_WaveComputePassesSet[FrameIndex], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS), m_WaveDispersionRelationHeight.ImageViews[0], m_WaveDispersionRelationHeight.ImageSampler);
            gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[3], m_WaveComputePassesSet[FrameIndex], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS), m_WaveDispersionRelationSlopes.ImageViews[0], m_WaveDispersionRelationSlopes.ImageSampler);
            gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[4], m_WaveComputePassesSet[FrameIndex], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS), m_WaveDispersionRelationJacobian.ImageViews[0], m_WaveDispersionRelationJacobian.ImageSampler);
        }

        return;
    }

    gfxDevice->CreateDescriptorSetLayout(m_WaveComputePassesSetLayout, m_WaveComputePassesInputLayout.bindings);

    for (int FrameIndex = 0; FrameIndex < Graphics::FRAMES_IN_FLIGHT; FrameIndex++) {
        gfxDevice->CreateDescriptorSet(m_WaveComputePassesSetLayout, m_WaveComputePassesSet[FrameIndex]);
        gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[0], m_WaveComputePassesSet[FrameIndex], m_WaveParametersBuffer);
        gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[1], m_WaveComputePassesSet[FrameIndex], m_PhillipsWaveSpectrum);
        gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[2], m_WaveComputePassesSet[FrameIndex], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS), m_WaveDispersionRelationHeight.ImageViews[0], m_WaveDispersionRelationHeight.ImageSampler);
        gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[3], m_WaveComputePassesSet[FrameIndex], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS), m_WaveDispersionRelationSlopes.ImageViews[0], m_WaveDispersionRelationSlopes.ImageSampler);
        gfxDevice->WriteDescriptor(m_WaveComputePassesInputLayout.bindings[4], m_WaveComputePassesSet[FrameIndex], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS), m_WaveDispersionRelationJacobian.ImageViews[0], m_WaveDispersionRelationJacobian.ImageSampler);
    }
}

void OceanRendering::CreateWaveSpectrum() {

    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    ImageDescription desc = {
        .Width          = WAVE_SPECTRUM_DIMENSION,
        .Height         = WAVE_SPECTRUM_DIMENSION,
        .MipLevels      = 1,
        .LayerCount     = CASCADED_WAVE_SPECTRUM_COUNT,
        .Format         = gfxDevice->ConvertFormat(Graphics::Format::R32G32B32A32_FLOAT),
        .Tiling         = VK_IMAGE_TILING_OPTIMAL,
        .Usage          = static_cast<VkImageUsageFlagBits>(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT),
        .MemoryProperty = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        .AspectFlags    = VK_IMAGE_ASPECT_COLOR_BIT,
//        .ViewType       = VK_IMAGE_VIEW_TYPE_2D,
        .ViewType       = CASCADED_WAVE_SPECTRUM_COUNT > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D,
        .MsaaSamples    = static_cast<VkSampleCountFlagBits>(1),
        .ImageType      = VK_IMAGE_TYPE_2D,
        .AddressMode    = VK_SAMPLER_ADDRESS_MODE_REPEAT, 
    };

    // Note: Command to wait idle is only being used here because I want to 
    // live test a resource, it might not even be needed if we don't need 
    // a m_DispersionRelationSet descriptor set per frame.
    gfxDevice->WaitIdle();
    gfxDevice->DestroyImage(m_PhillipsWaveSpectrum);

    gfxDevice->CreateImage(m_PhillipsWaveSpectrum, desc);
    gfxDevice->CreateImageView(m_PhillipsWaveSpectrum);
    gfxDevice->CreateImageSampler(m_PhillipsWaveSpectrum);

    gfxDevice->TransitionImageLayout(m_PhillipsWaveSpectrum, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    m_ImGuiPhillipsWaveSpectrumDescriptorSet = ImGui_ImplVulkan_AddTexture(
        m_PhillipsWaveSpectrum.ImageSampler, 
        m_PhillipsWaveSpectrum.ImageView, 
        gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));
}

void OceanRendering::GenerateAndUploadWaveSpectrumData(Graphics::GPUImage *Target, const VkCommandBuffer *CommandBuffer) {

    if (!Target) {
        return;
    }

    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    // RGBA * sizeof(float)
    const size_t BytesPerPixel = 4;
    // Squared dimension
    const size_t LayerSize = (static_cast<unsigned long long>(WAVE_SPECTRUM_DIMENSION) * WAVE_SPECTRUM_DIMENSION) * BytesPerPixel;

    const size_t MultilayerImageSize = LayerSize * CASCADED_WAVE_SPECTRUM_COUNT * sizeof(float);

    float* SpectrumFloat = new float[MultilayerImageSize];

    std::array<std::vector<glm::vec4>, CASCADED_WAVE_SPECTRUM_COUNT> Spectrum = {};

    for (size_t SpectrumIndex = 0; SpectrumIndex < CASCADED_WAVE_SPECTRUM_COUNT; SpectrumIndex++) {
        Spectrum[SpectrumIndex] = GenerateWaveSpectrum(
                WAVE_SPECTRUM_DIMENSION, 
                WaveCascade[SpectrumIndex].PatchSize, 
                WaveSpectrumData.WindSpeed, 
                WaveCascade[SpectrumIndex].Amplitude, 
                WaveCascade[SpectrumIndex].SmallWaveSuppressionThreshold, 
                WaveSpectrumData.WindDirection);
    
        assert(Spectrum[SpectrumIndex].size() == (WAVE_SPECTRUM_DIMENSION * WAVE_SPECTRUM_DIMENSION));
    }

    const size_t RowStride = WAVE_SPECTRUM_DIMENSION * BytesPerPixel;
    const size_t LayerStride = WAVE_SPECTRUM_DIMENSION * RowStride;

    for (size_t SpectrumIndex = 0; SpectrumIndex < CASCADED_WAVE_SPECTRUM_COUNT; SpectrumIndex++) {

        const size_t LayerOffset = SpectrumIndex * LayerStride;

        for (size_t Y = 0; Y < WAVE_SPECTRUM_DIMENSION; Y++) {
            for (size_t X = 0; X < WAVE_SPECTRUM_DIMENSION; X++) {
                const glm::vec4 &SpectrumPixel = Spectrum[SpectrumIndex][X + WAVE_SPECTRUM_DIMENSION * Y];

                size_t FloatIndex = (X * BytesPerPixel) + (Y * RowStride) + LayerOffset;

                SpectrumFloat[FloatIndex++] = SpectrumPixel.r;
                SpectrumFloat[FloatIndex++] = SpectrumPixel.g;
                SpectrumFloat[FloatIndex++] = SpectrumPixel.b;
                SpectrumFloat[FloatIndex++] = SpectrumPixel.a;

            }
        }
    }

    gfxDevice->TransitionImageLayout(CommandBuffer, *Target, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::COPY_DST));

    if (!CommandBuffer) {
        // Note: Since we're creating a new image anyway, we don't need to use 
        // frame command buffer to transition the image layout and instead we can 
        // do it with a single time command buffer.
        gfxDevice->UploadDataToImage(*Target, SpectrumFloat, MultilayerImageSize);
    } else {
        gfxDevice->UploadDataToImage(*Target, SpectrumFloat, MultilayerImageSize);
    }

    gfxDevice->TransitionImageLayout(CommandBuffer, *Target, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
}

void OceanRendering::CreateDispersionRelationWaveResources(const VkCommandBuffer *CommandBuffer) {

    Graphics::GraphicsDevice *gfxDevice = Graphics::GetDevice();

    /*
    ImageDescription DispersionRelationHeightDescription = {
        .Width          = WAVE_SPECTRUM_DIMENSION,
        .Height         = WAVE_SPECTRUM_DIMENSION,
        .MipLevels      = 1,
        .LayerCount     = 1,
        .Format         = gfxDevice->ConvertFormat(Graphics::Format::R32G32_FLOAT),
        .Tiling         = VK_IMAGE_TILING_OPTIMAL,
        .Usage          = static_cast<VkImageUsageFlagBits>(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT),
        .MemoryProperty = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        .AspectFlags    = VK_IMAGE_ASPECT_COLOR_BIT,
        .ViewType       = VK_IMAGE_VIEW_TYPE_2D,
        .MsaaSamples    = static_cast<VkSampleCountFlagBits>(1),
        .ImageType      = VK_IMAGE_TYPE_2D,
        .AddressMode    = VK_SAMPLER_ADDRESS_MODE_REPEAT, 
        .AspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
        .MultiViewImage = true
    };
    */

    ImageDescription DispersionRelationImageDescription = {
        .Width          = WAVE_SPECTRUM_DIMENSION,
        .Height         = WAVE_SPECTRUM_DIMENSION,
        .MipLevels      = 1,
        .LayerCount     = CASCADED_WAVE_SPECTRUM_COUNT,
        .Format         = gfxDevice->ConvertFormat(Graphics::Format::R32G32B32A32_FLOAT),
        .Tiling         = VK_IMAGE_TILING_OPTIMAL,
        .Usage          = static_cast<VkImageUsageFlagBits>(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT),
        .MemoryProperty = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        .AspectFlags    = VK_IMAGE_ASPECT_COLOR_BIT,
        .ViewType       = CASCADED_WAVE_SPECTRUM_COUNT > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D,
        .MsaaSamples    = static_cast<VkSampleCountFlagBits>(1),
        .ImageType      = VK_IMAGE_TYPE_2D,
        .AddressMode    = VK_SAMPLER_ADDRESS_MODE_REPEAT, 
        .AspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
        .MultiViewImage = true
    };

    gfxDevice->DestroyImage(m_WaveDispersionRelationHeight);
    gfxDevice->DestroyImage(m_WaveDispersionRelationSlopes);
    gfxDevice->DestroyImage(m_WaveDispersionRelationJacobian);

    gfxDevice->CreateImage(m_WaveDispersionRelationHeight, DispersionRelationImageDescription);
    gfxDevice->CreateImageView(m_WaveDispersionRelationHeight.Image, m_WaveDispersionRelationHeight.ImageViews[0], DispersionRelationImageDescription);       // dispersion relation compute shader output
    gfxDevice->CreateImageView(m_WaveDispersionRelationHeight.Image, m_WaveDispersionRelationHeight.ImageViews[1], DispersionRelationImageDescription);       // IFFT shader input
    gfxDevice->CreateImageSampler(m_WaveDispersionRelationHeight);

    gfxDevice->CreateImage(m_WaveDispersionRelationSlopes, DispersionRelationImageDescription);
    gfxDevice->CreateImageView(m_WaveDispersionRelationSlopes.Image, m_WaveDispersionRelationSlopes.ImageViews[0], DispersionRelationImageDescription);       // dispersion relation compute shader output
    gfxDevice->CreateImageView(m_WaveDispersionRelationSlopes.Image, m_WaveDispersionRelationSlopes.ImageViews[1], DispersionRelationImageDescription);       // IFFT shader input
    gfxDevice->CreateImageSampler(m_WaveDispersionRelationSlopes);

    gfxDevice->CreateImage(m_WaveDispersionRelationJacobian, DispersionRelationImageDescription);
    gfxDevice->CreateImageView(m_WaveDispersionRelationJacobian.Image, m_WaveDispersionRelationJacobian.ImageViews[0], DispersionRelationImageDescription);       // dispersion relation compute shader output
    gfxDevice->CreateImageView(m_WaveDispersionRelationJacobian.Image, m_WaveDispersionRelationJacobian.ImageViews[1], DispersionRelationImageDescription);       // IFFT shader input
    gfxDevice->CreateImageSampler(m_WaveDispersionRelationJacobian);

    // Note: Since we're creating a new image anyway, we don't need to use 
    // frame command buffer to transition the image layout and instead we can 
    // do it with a single time command buffer.

    gfxDevice->TransitionImageLayout(CommandBuffer, m_WaveDispersionRelationHeight, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_WaveDispersionRelationSlopes, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(CommandBuffer, m_WaveDispersionRelationJacobian, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));

    m_ImGuiWaveDispersionRelationHeight = ImGui_ImplVulkan_AddTexture(
        m_WaveDispersionRelationHeight.ImageSampler, 
        m_WaveDispersionRelationHeight.ImageViews[1], 
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    m_ImGuiWaveDispersionRelationSlopes = ImGui_ImplVulkan_AddTexture(
        m_WaveDispersionRelationSlopes.ImageSampler, 
        m_WaveDispersionRelationSlopes.ImageViews[1], 
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
}

void OceanRendering::CreateIDFTComputeResources(const VkCommandBuffer *CommandBuffer) {

	Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

    ImageDescription desc = {
        .Width          = WAVE_SPECTRUM_DIMENSION,
        .Height         = WAVE_SPECTRUM_DIMENSION,
//        .Width          = 512,
//        .Height         = 512,
        .MipLevels      = 1,
        .LayerCount     = 1,
        .Format         = gfxDevice->ConvertFormat(Graphics::Format::R32G32B32A32_FLOAT),
        .Tiling         = VK_IMAGE_TILING_OPTIMAL,
        .Usage          = static_cast<VkImageUsageFlagBits>(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT),
        .MemoryProperty = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        .AspectFlags    = VK_IMAGE_ASPECT_COLOR_BIT,
        .ViewType       = CASCADED_WAVE_SPECTRUM_COUNT > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D,
        .MsaaSamples    = static_cast<VkSampleCountFlagBits>(1),
        .ImageType      = VK_IMAGE_TYPE_2D,
        .AddressMode    = VK_SAMPLER_ADDRESS_MODE_REPEAT,
    };

    gfxDevice->DestroyImage(m_IDFTResultImage);

    gfxDevice->CreateImage(m_IDFTResultImage, desc);
    gfxDevice->CreateImageView(m_IDFTResultImage);
    gfxDevice->CreateImageSampler(m_IDFTResultImage);

    if (CommandBuffer) {
        gfxDevice->TransitionImageLayout(*CommandBuffer, m_IDFTResultImage, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    } else {
        gfxDevice->TransitionImageLayout(m_IDFTResultImage, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    }

    m_ImGuiIDFTResult = ImGui_ImplVulkan_AddTexture(
        m_IDFTResultImage.ImageSampler, 
        m_IDFTResultImage.ImageView, 
        gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
}

void OceanRendering::CreateDisplaySizeDependentResources(const uint32_t width, const uint32_t height) {

	Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

    gfxDevice->DestroyImage(m_OffscreenPassColor);
    gfxDevice->DestroyImage(m_OffscreenDepth);
    gfxDevice->DestroyImage(m_OffscreenResolvedDepth);
    gfxDevice->DestroyImage(m_OffscreenPassResolvedColor);

    gfxDevice->CreateRenderTarget(
        m_OffscreenPassColor, 
        Graphics::Format::R32G32B32A32_FLOAT, 
        m_ScreenWidth, 
        m_ScreenHeight, 
        m_SampleCount);

    gfxDevice->CreateRenderTarget(
        m_OffscreenPassResolvedColor, 
        Graphics::Format::R32G32B32A32_FLOAT, 
        m_ScreenWidth, 
        m_ScreenHeight, 
        1);

    gfxDevice->CreateDepthOnlyBuffer(
        m_OffscreenDepth,
        { m_ScreenWidth, m_ScreenHeight },
        static_cast<VkSampleCountFlagBits>(m_SampleCount),
        1);

    gfxDevice->CreateImageSampler(m_OffscreenDepth);

    gfxDevice->CreateDepthOnlyBuffer(
        m_OffscreenResolvedDepth,
        { m_ScreenWidth, m_ScreenHeight },
        VK_SAMPLE_COUNT_1_BIT,
        1);
     
    gfxDevice->CreateImageSampler(m_OffscreenResolvedDepth);

    m_OffscreenRenderPassDescription.Attachments.clear();

    m_OffscreenRenderPassDescription.Attachments.push_back(
        Graphics::RenderPassAttachment::RenderTarget(
            m_OffscreenPassColor, 
            gfxDevice->ConvertFormat(m_OffscreenPassColor.Description.Format),
            m_SampleCount,
            Graphics::RenderPassAttachment::AttachmentLoadOp::CLEAR,
            Graphics::RenderPassAttachment::AttachmentStoreOp::STORE,
            Graphics::ResourceState::UNDEFINED, 
            Graphics::ResourceState::RENDERTARGET, 
            Graphics::ResourceState::RENDERTARGET));

    m_OffscreenRenderPassDescription.Attachments.push_back(
        Graphics::RenderPassAttachment::Depth(
            m_OffscreenDepth,
            gfxDevice->ConvertFormat(m_OffscreenDepth.Description.Format),
            m_SampleCount,
            Graphics::RenderPassAttachment::AttachmentLoadOp::CLEAR,
            Graphics::RenderPassAttachment::AttachmentStoreOp::STORE,
            Graphics::ResourceState::UNDEFINED,
            Graphics::ResourceState::DEPTH,
            Graphics::ResourceState::DEPTH_READONLY));

    m_OffscreenRenderPassDescription.Attachments.push_back(
        Graphics::RenderPassAttachment::ResolveDepth(
            m_OffscreenResolvedDepth,
            gfxDevice->ConvertFormat(m_OffscreenResolvedDepth.Description.Format),
            Graphics::RenderPassAttachment::AttachmentLoadOp::CLEAR,
            Graphics::RenderPassAttachment::AttachmentStoreOp::STORE,
            Graphics::ResourceState::UNDEFINED,
            Graphics::ResourceState::DEPTH,
            Graphics::ResourceState::DEPTH_READONLY));

    m_OffscreenRenderPassDescription.Attachments.push_back(
        Graphics::RenderPassAttachment::Resolve(
            m_OffscreenPassResolvedColor,
            gfxDevice->ConvertFormat(m_OffscreenPassResolvedColor.Description.Format),
            1,
            Graphics::RenderPassAttachment::AttachmentLoadOp::CLEAR,
            Graphics::RenderPassAttachment::AttachmentStoreOp::STORE,
            Graphics::ResourceState::UNDEFINED, 
            Graphics::ResourceState::RENDERTARGET, 
            Graphics::ResourceState::RENDERTARGET));

    m_HDRPostEffectsRenderPassDescription.Attachments.clear();

    m_HDRPostEffectsRenderPassDescription.Attachments.push_back(
        Graphics::RenderPassAttachment::RenderTarget(
            m_OffscreenPassResolvedColor,
            gfxDevice->ConvertFormat(m_OffscreenPassResolvedColor.Description.Format),
            1,
            Graphics::RenderPassAttachment::AttachmentLoadOp::LOAD,
            Graphics::RenderPassAttachment::AttachmentStoreOp::STORE,
            Graphics::ResourceState::RENDERTARGET,
            Graphics::ResourceState::RENDERTARGET,
            Graphics::ResourceState::SHADER_RESOURCE));
}

void OceanRendering::RenderSkybox(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer) {
    SCOPED_PROFILER_US("OceanRendering::RenderSkybox");

    FramePushConstants.Color.r = m_SkyboxCubeSize;
    FramePushConstants.Color.g = glm::radians(m_SkyboxRotation);

    glm::mat4 scale = glm::scale(glm::mat4(1.0f), glm::vec3(m_SkyboxCubeSize));
    glm::mat4 rotation = glm::rotate(glm::mat4(1.0f), glm::radians(m_SkyboxRotation), glm::vec3(0.0f, 1.0f, 0.0f));
    
    FramePushConstants.Model = rotation * scale;

    vkCmdPushConstants(commandBuffer, m_SkyboxPSO.pipelineLayout, VK_SHADER_STAGE_ALL, 0, sizeof(push_constants), &FramePushConstants);

    RenderCube(currentFrame, commandBuffer, &m_SkyboxPSO);
}

void OceanRendering::RenderCube(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer, Graphics::PipelineState *pipeline) {
	SCOPED_PROFILER_US("OceanRendering::RenderCube");

	Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
    vkCmdDraw(commandBuffer, 36, 1, 0, 0);
}

void OceanRendering::RenderPostEffects(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer, Graphics::PipelineState *pipeline) {
    SCOPED_PROFILER_US("OceanRendering::RenderPostEffects");

	Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
}

glm::vec2 OceanRendering::CalculateScreenSpaceLightPos(const glm::mat4& Projection, const glm::mat4& View, const glm::vec3& WorldSpaceLightPos) {

    glm::vec4 screenSpaceLightPos = Projection * View * glm::vec4(WorldSpaceLightPos.x, WorldSpaceLightPos.y, WorldSpaceLightPos.z, 1.0);
    screenSpaceLightPos /=  screenSpaceLightPos.w;

    return glm::vec2(screenSpaceLightPos.x, screenSpaceLightPos.y);
}

void OceanRendering::StartUp() {

    // TODO: This function needs some better organization

    Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

    m_ScreenWidth	= settings.Width;
	m_ScreenHeight	= settings.Height;
    m_SampleCount   = static_cast<uint32_t>(gfxDevice->GetMsaaSamples());

    CreateDisplaySizeDependentResources(m_ScreenWidth, m_ScreenHeight);

    m_OffscreenRenderTarget = std::make_unique<Graphics::MultiAttachmentRenderTarget>(
        m_ScreenWidth,
        m_ScreenHeight,
        m_SampleCount,
        m_OffscreenRenderPassDescription);

    m_HDRPostProcessRenderTarget = std::make_unique<Graphics::MultiAttachmentRenderTarget>(
        m_ScreenWidth,
        m_ScreenHeight,
        1,
        m_HDRPostEffectsRenderPassDescription);

    m_PostEffectsRenderTarget = std::make_unique<Graphics::PostEffectsRenderTarget>(m_ScreenWidth, m_ScreenHeight);

	m_Camera.Init(InitialCameraPosition, InitialCameraFov, InitialCameraYaw, InitialCameraPitch, m_ScreenWidth, m_ScreenHeight);
    m_Camera.Far = 16000.0f;
    m_Camera.MovementSpeed = 1.0f;

    m_SkyboxTexture = TextureLoader::LoadCubemapTexture("./Textures/kloofendal_48d_partly_cloudy_puresky_8k.hdr");

    m_WaterModel = ModelLoader::LoadMultiQuadModel(QUAD_GRID_VERTEX_COUNT, QUAD_GRID_VERTEX_COUNT, glm::vec3(0.0f), QUAD_VERTEX_DISTANCE);
	m_WaterModel->ModelIndex = 0;

    for (int i = 0; i < Graphics::FRAMES_IN_FLIGHT; i++) {
        m_SceneBuffer[i] = gfxDevice->CreateStorageBuffer(sizeof(scene_data));
    }

    m_WaveParametersBuffer = gfxDevice->CreateStorageBuffer(sizeof(wave_cascade_data) * CASCADED_WAVE_SPECTRUM_COUNT);

    gfxDevice->LoadShader(VK_SHADER_STAGE_VERTEX_BIT, m_VertexShader, "../src/Samples/OceanRendering/vertex.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, m_TessellationControlShader, "../src/Samples/OceanRendering/tessellation_control.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, m_TessellationEvaluationShader, "../src/Samples/OceanRendering/tessellation_evaluation.glsl");
	gfxDevice->LoadShader(VK_SHADER_STAGE_FRAGMENT_BIT, m_FragShader, "../src/Samples/OceanRendering/fragment.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_VERTEX_BIT, m_PostEffectsVertexShader, "../src/Samples/OceanRendering/post_effects_vertex.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_FRAGMENT_BIT, m_HDRPostProcessFragmentShader, "../src/Samples/OceanRendering/hdr_post_effects_fragment.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_VERTEX_BIT, m_SkyboxVertexShader, "../src/Samples/OceanRendering/skybox_vertex.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_FRAGMENT_BIT, m_SkyboxFragmentShader, "../src/Samples/OceanRendering/skybox_fragment.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_FRAGMENT_BIT, m_PostEffectsFragmentShader, "../src/Samples/OceanRendering/post_effects_fragment.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_COMPUTE_BIT, m_IFFT_ComputeShader, "../src/Samples/OceanRendering/ifft_compute.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_COMPUTE_BIT, m_IFFT_HorizontalDisplacementComputeShader, "../src/Samples/OceanRendering/ifft_horizontal_displacement_compute.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_COMPUTE_BIT, m_IFFT_AssembleComputeShader, "../src/Samples/OceanRendering/ifft_assemble_compute.glsl");
    gfxDevice->LoadShader(VK_SHADER_STAGE_COMPUTE_BIT, m_WaveDispersionRelationComputeShader, "../src/Samples/OceanRendering/dispersion_relation_compute.glsl");
//    gfxDevice->LoadShader(VK_SHADER_STAGE_COMPUTE_BIT, m_DisplacementComputeShader, "../src/Samples/OceanRendering/surface_displacement_compute.glsl");

#ifdef IDFT_DISABLED
    gfxDevice->LoadShader(VK_SHADER_STAGE_COMPUTE_BIT, m_IDFTComputeShader, "../src/Samples/OceanRendering/idft_compute.glsl");
#endif

    /*
    ImageDescription displacementImageDesc = {
        .Width          = DISPLACEMENT_MAP_DIMENSION,
        .Height         = DISPLACEMENT_MAP_DIMENSION,
        .MipLevels      = 1,
        .LayerCount     = 1,
        .Format         = gfxDevice->ConvertFormat(Graphics::Format::R32G32B32A32_FLOAT),
        .Tiling         = VK_IMAGE_TILING_OPTIMAL,
        .Usage          = static_cast<VkImageUsageFlagBits>(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT),
        .MemoryProperty = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        .AspectFlags    = VK_IMAGE_ASPECT_COLOR_BIT,
        .ViewType       = VK_IMAGE_VIEW_TYPE_2D,
        .MsaaSamples    = static_cast<VkSampleCountFlagBits>(1),
        .ImageType      = VK_IMAGE_TYPE_2D,
        .AddressMode    = VK_SAMPLER_ADDRESS_MODE_REPEAT, 
	};

    gfxDevice->CreateImage(m_DisplacementMap, displacementImageDesc);
    gfxDevice->CreateImageView(m_DisplacementMap);
    gfxDevice->CreateImageSampler(m_DisplacementMap);
    gfxDevice->TransitionImageLayout(m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::UNORDERED_ACCESS));

    displacementImageDesc.Format = gfxDevice->ConvertFormat(Graphics::Format::R16G16B16A16_FLOAT);

    gfxDevice->CreateImage(m_DisplacementNormalMap, displacementImageDesc);
    gfxDevice->CreateImageView(m_DisplacementNormalMap);
    gfxDevice->CreateImageSampler(m_DisplacementNormalMap);
    gfxDevice->TransitionImageLayout(m_DisplacementNormalMap, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::UNORDERED_ACCESS));

    m_DisplacementComputeInputLayout = {
        .pushConstants = {},
        .bindings = {
            { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },   // wave specific parameters 
            { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },    // Output displacement texture for compute pipeline
            { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },    // Output displacement normal texture for compute pipeline
        }
    };

    gfxDevice->CreateDescriptorSetLayout(m_DisplacementDescriptorSetLayout, m_DisplacementComputeInputLayout.bindings);

    for (int i = 0; i < Graphics::FRAMES_IN_FLIGHT; i++) {
        gfxDevice->CreateDescriptorSet(m_DisplacementDescriptorSetLayout, m_DisplacementComputeDescriptorSet[i]);
        gfxDevice->WriteDescriptor(m_DisplacementComputeInputLayout.bindings[0], m_DisplacementComputeDescriptorSet[i], m_WaveParametersUBO);
        gfxDevice->WriteDescriptor(m_DisplacementComputeInputLayout.bindings[1], m_DisplacementComputeDescriptorSet[i], m_DisplacementMap);
        gfxDevice->WriteDescriptor(m_DisplacementComputeInputLayout.bindings[2], m_DisplacementComputeDescriptorSet[i], m_DisplacementNormalMap);
    }
    */

	m_FrameInputLayout = {
		.pushConstants = {
			{ VK_SHADER_STAGE_ALL, 0, sizeof(push_constants) }
		},
		.bindings = {
			{ 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL },			
//            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT },                                     // Resulting displacement texture 
//            { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT },                                     // Resulting displacement normal texture 
			{ 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },	                                                    // Skybox texture
			{ 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },	                                                    // Offscreen pass color result texture
			{ 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },	                                                    // Offscreen pass depth result texture
			{ 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT },	                                    // Displacement X, Displacement Y, Displacement Z 
			{ 5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT | VK_SHADER_STAGE_FRAGMENT_BIT },	    // Slope X, Foam, Slope Z  
			{ 6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT | VK_SHADER_STAGE_FRAGMENT_BIT },	            // Wave Data  
		}
	};

    /*
    Graphics::PipelineStateDescription displacememntComputePsoDesc = {};
    displacememntComputePsoDesc.Name = "Surface displacement compute PSO";
    displacememntComputePsoDesc.computeShader = &m_DisplacementComputeShader;
    displacememntComputePsoDesc.psoInputLayout.push_back(m_FrameInputLayout);
//    displacememntComputePsoDesc.psoInputLayout.push_back(m_DisplacementComputeInputLayout);

    gfxDevice->CreatePipelineState(displacememntComputePsoDesc, m_ComputeDisplacementPSO, 0);
    */
//    gfxDevice->TransitionImageLayout(m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));
//    gfxDevice->TransitionImageLayout(m_DisplacementNormalMap, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));

#ifdef IDFT_DISABLED
    CreateIDFTComputeResources();

    gfxDevice->TransitionImageLayout(m_IDFTResultImage, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
#endif

    /*
    m_ImGuiDisplacementTextureDescriptorSet = ImGui_ImplVulkan_AddTexture(
            m_DisplacementMap.ImageSampler, 
            m_DisplacementMap.ImageView, 
            gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));

    m_ImGuiDisplacementNormalTextureDescriptorSet = ImGui_ImplVulkan_AddTexture(
            m_DisplacementNormalMap.ImageSampler, 
            m_DisplacementNormalMap.ImageView, 
            gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));
    */

    GenerateWaveCascade(m_SelectedWavePreset);
    CreateWaveSpectrum();
    // TODO: Check what we really need from this function and then merge it with
    // 'CreateDispersionRelationWaveResources' function.
    CreateDispersionRelationWaveResources();
    CreateWaveComputePassesResources(false);
    CreateIFFTResources();
    GenerateAndUploadWaveSpectrumData(&m_PhillipsWaveSpectrum);

    gfxDevice->TransitionImageLayout(m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(m_NormalMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    gfxDevice->CreateDescriptorSetLayout(m_FrameDescriptorSetLayout, m_FrameInputLayout.bindings);

	for (int i = 0; i < Graphics::FRAMES_IN_FLIGHT; i++) {

        gfxDevice->CreateDescriptorSet(m_FrameDescriptorSetLayout, m_FrameDescriptorSet[i]);
		gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[0], m_FrameDescriptorSet[i], m_SceneBuffer[i]);
//        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[1], m_FrameDescriptorSet[i], m_DisplacementMap);
//        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[2], m_FrameDescriptorSet[i], m_DisplacementNormalMap);
        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[1], m_FrameDescriptorSet[i], m_SkyboxTexture);
        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[2], m_FrameDescriptorSet[i], m_OffscreenPassResolvedColor);
        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[3], m_FrameDescriptorSet[i], m_OffscreenResolvedDepth);
        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[4], m_FrameDescriptorSet[i], m_DisplacementMap);
        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[5], m_FrameDescriptorSet[i], m_NormalMap);
        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[6], m_FrameDescriptorSet[i], m_WaveParametersBuffer);
	}

    Graphics::PipelineStateDescription psoDesc = {};

    psoDesc.Name = "Default PSO";
    psoDesc.vertexShader = &m_VertexShader;
    psoDesc.tessellationControlShader = &m_TessellationControlShader;
    psoDesc.tessellationEvaluationShader = &m_TessellationEvaluationShader;
    psoDesc.tessellationPatchControlPoints = 3;
    psoDesc.topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
    psoDesc.fragmentShader = &m_FragShader;
    psoDesc.psoInputLayout.push_back(m_FrameInputLayout);
    psoDesc.cullMode = VK_CULL_MODE_NONE;

    gfxDevice->CreatePipelineState(psoDesc, m_DefaultPSO, *m_OffscreenRenderTarget.get());

    psoDesc.Name = "Wireframe PSO";
    psoDesc.lineWidth = 2.0f;
    psoDesc.polygonMode = VK_POLYGON_MODE_LINE;

    gfxDevice->CreatePipelineState(psoDesc, m_WireframePSO, *m_OffscreenRenderTarget.get());

    Graphics::PipelineStateDescription hdrPostProcessDesc = {};
    hdrPostProcessDesc.Name = "HDR Post Effects";
    hdrPostProcessDesc.vertexShader = &m_PostEffectsVertexShader;
    hdrPostProcessDesc.fragmentShader = &m_HDRPostProcessFragmentShader;
    hdrPostProcessDesc.noVertex = true;
    hdrPostProcessDesc.cullMode = VK_CULL_MODE_NONE;
    hdrPostProcessDesc.psoInputLayout.push_back(m_FrameInputLayout);

    hdrPostProcessDesc.colorBlendingEnable = true;
    hdrPostProcessDesc.colorBlendingDesc.blendEnable = VK_TRUE;
    hdrPostProcessDesc.colorBlendingDesc.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    hdrPostProcessDesc.colorBlendingDesc.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    hdrPostProcessDesc.colorBlendingDesc.colorBlendOp = VK_BLEND_OP_ADD;

    gfxDevice->CreatePipelineState(hdrPostProcessDesc, m_HDRPostProcessPSO, *m_HDRPostProcessRenderTarget.get());
    
    Graphics::PipelineStateDescription skyboxDesc = {};
    skyboxDesc.Name = "Skybox";
    skyboxDesc.vertexShader = &m_SkyboxVertexShader;
    skyboxDesc.fragmentShader = &m_SkyboxFragmentShader;
    skyboxDesc.noVertex = true;
    skyboxDesc.psoInputLayout.push_back(m_FrameInputLayout);

    gfxDevice->CreatePipelineState(skyboxDesc, m_SkyboxPSO, *m_OffscreenRenderTarget.get());

    Graphics::PipelineStateDescription postEffectsDesc = {};
    postEffectsDesc.Name = "Post Effects PSO";
    postEffectsDesc.vertexShader = &m_PostEffectsVertexShader;
    postEffectsDesc.fragmentShader = &m_PostEffectsFragmentShader;
    postEffectsDesc.noVertex = true;
    postEffectsDesc.cullMode = VK_CULL_MODE_NONE;
    postEffectsDesc.attachmentCount = 1;
    postEffectsDesc.psoInputLayout.push_back(m_FrameInputLayout);

    gfxDevice->CreatePipelineState(postEffectsDesc, m_PostEffectsPSO, *gfxDevice->GetSwapChain().RenderTarget.get());

#ifdef IDFT_DISABLED
    Graphics::PipelineStateDescription IDFTPipelineDesc = {};
    IDFTPipelineDesc.Name = "IDFT Compute PSO";
    IDFTPipelineDesc.computeShader = &m_IDFTComputeShader;
    IDFTPipelineDesc.psoInputLayout.push_back(m_FrameInputLayout);
    IDFTPipelineDesc.psoInputLayout.push_back(m_WaveComputePassesInputLayout);

    gfxDevice->CreatePipelineState(IDFTPipelineDesc, m_IDFTComputePSO, 0);
#endif

    Graphics::PipelineStateDescription DispersionPipelineDesc = {};
    DispersionPipelineDesc.Name = "Dispersion Relation PSO";
    DispersionPipelineDesc.computeShader = &m_WaveDispersionRelationComputeShader;
    DispersionPipelineDesc.psoInputLayout.push_back(m_FrameInputLayout);
    DispersionPipelineDesc.psoInputLayout.push_back(m_WaveComputePassesInputLayout);

    gfxDevice->CreatePipelineState(DispersionPipelineDesc, m_DispersionRelationComputePSO, 0);
}

void OceanRendering::CleanUp() {
	
	Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

	m_OffscreenRenderTarget.reset();
    m_HDRPostProcessRenderTarget.reset();
    m_PostEffectsRenderTarget.reset();

    for (size_t i = 0; i < Graphics::FRAMES_IN_FLIGHT; i++) {
        gfxDevice->DestroyBuffer(m_SceneBuffer[i]);
    }

    gfxDevice->DestroyBuffer(m_WaveParametersBuffer);

    gfxDevice->DestroyDescriptorSetLayout(m_FrameDescriptorSetLayout);
//    gfxDevice->DestroyDescriptorSetLayout(m_DisplacementDescriptorSetLayout);

    gfxDevice->DestroyShader(m_VertexShader);
    gfxDevice->DestroyShader(m_TessellationControlShader);
    gfxDevice->DestroyShader(m_TessellationEvaluationShader);
   	gfxDevice->DestroyShader(m_FragShader);

	gfxDevice->DestroyPipeline(m_DefaultPSO);
	gfxDevice->DestroyPipeline(m_WireframePSO);

    gfxDevice->DestroyImage(m_SkyboxTexture);
    gfxDevice->DestroyShader(m_SkyboxVertexShader);
    gfxDevice->DestroyShader(m_SkyboxFragmentShader);
    gfxDevice->DestroyPipeline(m_SkyboxPSO);

    gfxDevice->DestroyShader(m_PostEffectsVertexShader);
    gfxDevice->DestroyShader(m_PostEffectsFragmentShader);
    gfxDevice->DestroyPipeline(m_PostEffectsPSO);

    gfxDevice->DestroyShader(m_HDRPostProcessFragmentShader);
    gfxDevice->DestroyPipeline(m_HDRPostProcessPSO);

    gfxDevice->DestroyImage(m_OffscreenPassColor);
    gfxDevice->DestroyImage(m_OffscreenDepth);
    gfxDevice->DestroyImage(m_OffscreenResolvedDepth);
    gfxDevice->DestroyImage(m_OffscreenPassResolvedColor);

    // Displacement Compute Resources
    gfxDevice->DestroyShader(m_DisplacementComputeShader);
    gfxDevice->DestroyPipeline(m_ComputeDisplacementPSO);

    // Wave Spectrum and Dispersion Relation Resources
    gfxDevice->DestroyImage(m_PhillipsWaveSpectrum);
    gfxDevice->DestroyDescriptorSetLayout(m_WaveComputePassesSetLayout);
    gfxDevice->DestroyImage(m_WaveDispersionRelationHeight);
    gfxDevice->DestroyImage(m_WaveDispersionRelationSlopes);
    gfxDevice->DestroyImage(m_WaveDispersionRelationJacobian);
    gfxDevice->DestroyShader(m_WaveDispersionRelationComputeShader);
    gfxDevice->DestroyPipeline(m_DispersionRelationComputePSO);

    gfxDevice->DestroyImage(m_IDFTResultImage);
    gfxDevice->DestroyShader(m_IDFTComputeShader);
    gfxDevice->DestroyPipeline(m_IDFTComputePSO);

    DestroyIFFTResources();
}

void OceanRendering::Update(const float constantT, const float deltaT, InputSystem::Input& input) {
	
	SCOPED_PROFILER_US("OceanRendering::Update");

	m_Camera.OnUpdate(deltaT, input);

    m_WaterModel->OnUpdate(deltaT);

	Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

    glm::vec2 screenSpaceLightPos = CalculateScreenSpaceLightPos(m_Camera.ProjectionMatrix, m_Camera.ViewMatrix, SampleSceneData.LightPosition);

    m_WaterModelMatrix = m_WaterModel->GetModelMatrix();

    SampleSceneData.Sun.x = screenSpaceLightPos.x;
    SampleSceneData.Sun.y = screenSpaceLightPos.y;
    SampleSceneData.Projection		= m_Camera.ProjectionMatrix;
	SampleSceneData.View			= m_Camera.ViewMatrix;
    SampleSceneData.ViewerPosition  = glm::vec4(m_Camera.Position, 1.0f);
    SampleSceneData.Time            = constantT;
    SampleSceneData.DeltaTime       = deltaT;
    SampleSceneData.ImageWidth      = static_cast<float>(m_ScreenWidth);
    SampleSceneData.ImageHeight     = static_cast<float>(m_ScreenHeight);
    SampleSceneData.Flags           = (m_NoiseFoamEnabled                               << 12
                                        | m_FogEnabled                                  << 11
                                        | m_IFFTHorizontalWavesEnabled                  << 10
                                        | m_IFFTWavesEnabled                            << 9
                                        | m_FBMWavesEnabled                             << 8
                                        | m_GenerateNormalPerFragment                   << 7
                                        | m_RandomWaveDirectionEnabled                  << 6 
                                        | m_ReflectionEnabled                           << 5
                                        | m_TessellationEnabled                         << 4
                                        | m_FractalBrownianMotionDomainWarpingEnabled   << 3
                                        | m_DebugRenderWorldSpacePos                    << 2
                                        | m_CircularWavesEnabled                        << 1
                                        | m_DebugRenderNormals);
//    SampleSceneData.Displacement.x = (float)QUAD_GRID_VERTEX_COUNT / (float)DISPLACEMENT_MAP_DIMENSION;
//    SampleSceneData.Displacement.y = (float)QUAD_GRID_VERTEX_COUNT;
//    SampleSceneData.Displacement.y = 1.0 / WaveCascade.PatchSize;
    SampleSceneData.Displacement.z = (float)DISPLACEMENT_MAP_DIMENSION;

    if (!m_GPUCullingFreeze) {
        const glm::mat4 viewProj = m_Camera.ProjectionMatrix * m_Camera.ViewMatrix;

        const glm::vec4 r0 = glm::vec4(viewProj[0][0], viewProj[1][0], viewProj[2][0], viewProj[3][0]);
        const glm::vec4 r1 = glm::vec4(viewProj[0][1], viewProj[1][1], viewProj[2][1], viewProj[3][1]);
        const glm::vec4 r2 = glm::vec4(viewProj[0][2], viewProj[1][2], viewProj[2][2], viewProj[3][2]);
        const glm::vec4 r3 = glm::vec4(viewProj[0][3], viewProj[1][3], viewProj[2][3], viewProj[3][3]);

        // Gribb-Hartmann method to create frustum planes from viewProj matrix
        // is faster than geometric frustum construction since with heavy 
        // trigonometric functions (e.g., cos, tan).
        std::array<glm::vec4, 6> cameraFrustumPlanes = {};

        // After the vertex is multiplied by the view matrix, below can be concoluded
        // -w < x < w
        // -w < x                       -> x' is the inside halfspace of the left clipping plane
        // (v . row3) < (v . row0)
        // 0 < (v . row3) + (v . row0)
        // 0 < v . (row3 + row0)
        cameraFrustumPlanes[0] = glm::normalize(r3 + r0);   // left plane
        cameraFrustumPlanes[1] = glm::normalize(r3 - r0);   // right plane
        cameraFrustumPlanes[2] = glm::normalize(r3 + r1);   // bottom plane
        cameraFrustumPlanes[3] = glm::normalize(r3 - r1);   // top plane
        cameraFrustumPlanes[4] = glm::normalize(r2);        // near plane
        cameraFrustumPlanes[5] = glm::normalize(r3 - r2);   // far plane

        SampleSceneData.LocalSpaceCameraFrustumPlanes[0] = cameraFrustumPlanes[0] * m_WaterModelMatrix;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[1] = cameraFrustumPlanes[1] * m_WaterModelMatrix;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[2] = cameraFrustumPlanes[2] * m_WaterModelMatrix;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[3] = cameraFrustumPlanes[3] * m_WaterModelMatrix;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[4] = cameraFrustumPlanes[4] * m_WaterModelMatrix;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[5] = cameraFrustumPlanes[5] * m_WaterModelMatrix;
       
        SampleSceneData.LocalSpaceCameraFrustumPlanes[0] /= glm::length(glm::vec3(SampleSceneData.LocalSpaceCameraFrustumPlanes[0]));
        SampleSceneData.LocalSpaceCameraFrustumPlanes[1] /= glm::length(glm::vec3(SampleSceneData.LocalSpaceCameraFrustumPlanes[1]));
        SampleSceneData.LocalSpaceCameraFrustumPlanes[2] /= glm::length(glm::vec3(SampleSceneData.LocalSpaceCameraFrustumPlanes[2]));
        SampleSceneData.LocalSpaceCameraFrustumPlanes[3] /= glm::length(glm::vec3(SampleSceneData.LocalSpaceCameraFrustumPlanes[3]));
        SampleSceneData.LocalSpaceCameraFrustumPlanes[4] /= glm::length(glm::vec3(SampleSceneData.LocalSpaceCameraFrustumPlanes[4]));
        SampleSceneData.LocalSpaceCameraFrustumPlanes[5] /= glm::length(glm::vec3(SampleSceneData.LocalSpaceCameraFrustumPlanes[5]));

        SampleSceneData.LocalSpaceCameraFrustumPlanes[0] += m_CameraFrustumOffset;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[1] += m_CameraFrustumOffset;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[2] += m_CameraFrustumOffset;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[3] += m_CameraFrustumOffset;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[4] += m_CameraFrustumOffset;
        SampleSceneData.LocalSpaceCameraFrustumPlanes[5] += m_CameraFrustumOffset;
       
    }

	gfxDevice->UpdateBuffer(m_SceneBuffer[gfxDevice->GetCurrentFrameIndex()], 0, &SampleSceneData, sizeof(scene_data));
    gfxDevice->UpdateBuffer(m_WaveParametersBuffer, 0, &WaveCascade, sizeof(wave_cascade_data) * CASCADED_WAVE_SPECTRUM_COUNT);

    for (size_t WaveSpectrumIndex = 0; WaveSpectrumIndex < CASCADED_WAVE_SPECTRUM_COUNT; WaveSpectrumIndex++) {
        FramePushConstants.IFFT_PatchSize[WaveSpectrumIndex] = WaveCascade[WaveSpectrumIndex].PatchSize;
    }
}

void OceanRendering::RenderModel(
        const VkCommandBuffer& commandBuffer, 
        const uint32_t currentFrame, 
        const std::shared_ptr<Assets::Model>& model, 
        const Graphics::PipelineState& pipeline,
        const push_constants& pushContants) const {

    SCOPED_PROFILER_US("OceanRendering::RenderModel");

    Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.pipeline);

    VkDeviceSize offsets[] = { sizeof(uint32_t) * model->TotalIndices };

    vkCmdBindVertexBuffers(commandBuffer, 0, 1, &model->DataBuffer.Handle, offsets);
    vkCmdBindIndexBuffer(commandBuffer, model->DataBuffer.Handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(commandBuffer, pipeline.pipelineLayout, VK_SHADER_STAGE_ALL, 0, sizeof(push_constants), &FramePushConstants);

    for (const auto& mesh: model->Meshes) { 
        vkCmdDrawIndexed(
            commandBuffer, 
            static_cast<uint32_t>(mesh.Indices.size()), 
            1, 
            static_cast<uint32_t>(mesh.IndexOffset), 
            static_cast<int32_t>(mesh.VertexOffset),
            0);
    }
}

void OceanRendering::ComputePass(
    const uint32_t currentFrame, 
    const VkCommandBuffer& commandBuffer, 
    Graphics::PipelineState *pipeline,
    uint32_t dispatchGroupsX, 
    uint32_t dispatchGroupsY,
    uint32_t dispatchGroupsZ) const {

    SCOPED_PROFILER_US(
        pipeline && pipeline->description.Name.size() > 0 
        ? pipeline->description.Name.c_str() 
        : "Compute Pass"
    );

    Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

    // Pipeline might have been externally binded, so if it's passed we bind it 
    // otherwise we assume it's already binded.
    if (pipeline) {
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->pipeline);
    }

    vkCmdDispatch(commandBuffer, dispatchGroupsX, dispatchGroupsY, dispatchGroupsZ);
}

void OceanRendering::RenderScene(const uint32_t currentFrame, const VkCommandBuffer& commandBuffer) {

	SCOPED_PROFILER_US("OceanRendering::RenderScene");

	Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();

    if (m_IFFTWavesEnabled) {
        if (m_ResizeIFFTResources) {
            CreateWaveSpectrum();
            CreateDispersionRelationWaveResources(&commandBuffer);
            CreateWaveComputePassesResources(true);
            CreateIFFTResources(true);

            for (int i = 0; i < Graphics::FRAMES_IN_FLIGHT; i++) {
                gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[4], m_FrameDescriptorSet[i], m_DisplacementMap);
                gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[5], m_FrameDescriptorSet[i], m_NormalMap);
            }

            m_RegenerateIFFTResources = true;
            m_ResizeIFFTResources = false;
        }

        if (m_RegenerateIFFTResources) {
            GenerateAndUploadWaveSpectrumData(&m_PhillipsWaveSpectrum);
            m_RegenerateIFFTResources = false;
        }
    }

#ifdef IDFT_DISABLED
    if (m_IDFTWavesEnabled) {
        if (m_ResizeComputeResources) {
            CreateWaveSpectrum();
            CreateDispersionRelationWaveResources(&commandBuffer);
            CreateIDFTComputeResources(&commandBuffer);
            CreateWaveComputePassesResources(true);

            m_RegenerateIDFTResources = true;
        }

        if (m_RegenerateIDFTResources) {
//            GenerateAndUploadWaveSpectrumData(&m_PhillipsWaveSpectrum, &commandBuffer);
            GenerateAndUploadWaveSpectrumData(&m_PhillipsWaveSpectrum);
            m_RegenerateIDFTResources = false;
        }

        if (m_ResizeComputeResources) {
            gfxDevice->TransitionImageLayout(commandBuffer, m_IDFTResultImage, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

            for (int i = 0; i < Graphics::FRAMES_IN_FLIGHT; i++) {
                gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[4], m_FrameDescriptorSet[i], m_IDFTResultImage);
            }

            m_ResizeComputeResources = false;
        }

        if (m_IDFTResultImage.ImageLayout != gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS)) {
            gfxDevice->TransitionImageLayout(commandBuffer, m_IDFTResultImage, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
        }

         gfxDevice->BindDescriptorSet(m_FrameDescriptorSet[currentFrame], commandBuffer, m_DefaultPSO.pipelineLayout, 0, 1, false);

        gfxDevice->TransitionImageLayout(commandBuffer, m_IDFTResultImage, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));

        uint32_t idftDispatchGroup = 512 / COMPUTE_SHADER_LOCAL_GROUP_SIZE;
        ComputePass(currentFrame, commandBuffer, &m_IDFTComputePSO, idftDispatchGroup, idftDispatchGroup);

        gfxDevice->TransitionImageLayout(commandBuffer, m_IDFTResultImage, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    } else {
        if (m_IDFTResultImage.ImageLayout != gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE)) {
            gfxDevice->TransitionImageLayout(commandBuffer, m_IDFTResultImage, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
        }
    }
#endif

    /*
    gfxDevice->BindDescriptorSet(m_DisplacementComputeDescriptorSet[currentFrame], commandBuffer, m_ComputeDisplacementPSO.pipelineLayout, 1, 1, false);
    gfxDevice->TransitionImageLayout(commandBuffer, m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(commandBuffer, m_DisplacementNormalMap, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::UNORDERED_ACCESS));
    ComputePass(currentFrame, commandBuffer, &m_ComputeDisplacementPSO, COMPUTE_DISPATCH_GROUPS, COMPUTE_DISPATCH_GROUPS);
    gfxDevice->TransitionImageLayout(commandBuffer, m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(commandBuffer, m_DisplacementNormalMap, gfxDevice->ConvertResourceStateToImageLayout(Graphics::ResourceState::SHADER_RESOURCE));
    */

    gfxDevice->BindDescriptorSet(m_FrameDescriptorSet[currentFrame], commandBuffer, m_DefaultPSO.pipelineLayout, 0, 1, false);

    if (m_DispersionRelationEnabled) {
        DispersionRelation(currentFrame, commandBuffer);
    }

    gfxDevice->TransitionImageLayout(commandBuffer, m_IFFT_Result[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(commandBuffer, m_IFFT_Result[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));

    IFFT(currentFrame, commandBuffer, m_IFFT_PSO, m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Height_Jacobian_XX], true);
    IFFT(currentFrame, commandBuffer, m_IFFT_PSO, m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Slopes], false);
    IFFT(currentFrame, commandBuffer, m_IFFT_HorizontalDisplacementPSO, m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Horizontal_Displacement], true);
    IFFT(currentFrame, commandBuffer, m_IFFT_PSO, m_IFFT_DescriptorSets[IFFTPasses::IFFT_Pass_Jacobian_YY_XY], false);

    gfxDevice->TransitionImageLayout(commandBuffer, m_IFFT_Result[0], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(commandBuffer, m_IFFT_Result[1], gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    gfxDevice->TransitionImageLayout(commandBuffer, m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));
    gfxDevice->TransitionImageLayout(commandBuffer, m_NormalMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::UNORDERED_ACCESS));

    gfxDevice->BindDescriptorSet(m_IFFT_AssembleDescriptorSet, commandBuffer, m_IFFT_AssemblePSO.pipelineLayout, 1, 1, false);
    ComputePass(currentFrame, commandBuffer, &m_IFFT_AssemblePSO, COMPUTE_DISPATCH_GROUPS, COMPUTE_DISPATCH_GROUPS, 1);

    gfxDevice->TransitionImageLayout(commandBuffer, m_DisplacementMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));
    gfxDevice->TransitionImageLayout(commandBuffer, m_NormalMap, gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE));

    gfxDevice->BindDescriptorSet(m_FrameDescriptorSet[currentFrame], commandBuffer, m_DefaultPSO.pipelineLayout, 0, 1);
	m_OffscreenRenderTarget->Begin(commandBuffer);

    FramePushConstants.Color.g = glm::radians(m_SkyboxRotation);
    FramePushConstants.Model = m_WaterModelMatrix;

    if (m_RenderWireframe) {
        RenderModel(commandBuffer, currentFrame, m_WaterModel, m_WireframePSO, FramePushConstants);
    } else {
        RenderModel(commandBuffer, currentFrame, m_WaterModel, m_DefaultPSO, FramePushConstants);
    }

    if (m_RenderSkybox) {
        RenderSkybox(currentFrame, commandBuffer);
    }

	m_OffscreenRenderTarget->End(commandBuffer);

    m_HDRPostProcessRenderTarget->Begin(commandBuffer);

    RenderPostEffects(currentFrame, commandBuffer, &m_HDRPostProcessPSO);

    m_HDRPostProcessRenderTarget->End(commandBuffer);

    m_OffscreenPassResolvedColor.ImageLayout = gfxDevice->ConvertResourceStateToImageLayout(ResourceState::SHADER_RESOURCE);

    // Note: I'll copy into the last pass result before copying it to the swap chain,
    // copying to the swap chain is quite annoying given how I designed it.

    if (m_RenderWaveDisplacementCascades) {
        CopyMultilayerImage(&commandBuffer, &m_DisplacementMap, &m_OffscreenPassResolvedColor, 400, 400, 100, 100);
    }

    if (m_RenderWaveSpectrumCascades) {
        CopyMultilayerImage(&commandBuffer, &m_PhillipsWaveSpectrum, &m_OffscreenPassResolvedColor, 400, 400, 100, 100);
    }

    if (m_RenderDispersionRelationHeightCascades) {
        CopyMultilayerImage(&commandBuffer, &m_WaveDispersionRelationHeight, &m_OffscreenPassResolvedColor, 400, 400, 100, 100);
    }

    if (m_RenderSlopeJacobian) {
        CopyMultilayerImage(&commandBuffer, &m_NormalMap, &m_OffscreenPassResolvedColor, 400, 400, 100, 100);
    }

    gfxDevice->GetSwapChain().RenderTarget->Begin(commandBuffer);
    RenderPostEffects(currentFrame, commandBuffer, &m_PostEffectsPSO);
}

void OceanRendering::RenderUI() {
	ImGui::SeparatorText("Scene Settings");

	m_Camera.OnUIRender("Main Camera - Settings");

    ImGui::SeparatorText("Models Settings");
    m_WaterModel->OnUIRender();

    if (ImGui::TreeNode("Skybox Settings")) {
        ImGui::DragFloat("Cube Size", &m_SkyboxCubeSize, 1.0f, 0.0f, 2000.0f);
        ImGui::DragFloat("Rotation (Y)", &m_SkyboxRotation, 1.0f, -360.0f, 360.0f);
        ImGui::TreePop();
    }

    const bool CurrentRenderWaveDisplacementCascades = m_RenderWaveDisplacementCascades;
    const bool CurrentRenderWaveSpectrumCascades = m_RenderWaveSpectrumCascades;
    const bool CurrentRenderDispersionRelationHeightCascades = m_RenderDispersionRelationHeightCascades;
    const bool CurrentRenderJacobianSlopesCascades = m_RenderSlopeJacobian;

    if (ImGui::TreeNode("Pipeline Settings")) {
        ImGui::DragFloat("Fog Density",                     &SampleSceneData.FogDensity, 0.001f, -10.0f, 10.0f);
        ImGui::DragFloat("Fog Height Falloff",              &SampleSceneData.FogHeightFalloff, 0.001f, -10.0f, 10.0f);
        ImGui::DragFloat("Fresnel Grazing Angle",           &SampleSceneData.FresnelGrazingAngle, 0.1f, 0.0f, 10.0f);
        ImGui::Checkbox("Render Wireframe",				    &m_RenderWireframe);
        ImGui::Checkbox("Render Skybox",                    &m_RenderSkybox);
        ImGui::Checkbox("Tessellation Enabled",             &m_TessellationEnabled);
        ImGui::Checkbox("Reflection Enabled",               &m_ReflectionEnabled);
        ImGui::Checkbox("Generate normal per fragment",     &m_GenerateNormalPerFragment);
        ImGui::Checkbox("Debug - Render World Space Pos",   &m_DebugRenderWorldSpacePos);
        ImGui::Checkbox("Debug - Render Normals",           &m_DebugRenderNormals);
        ImGui::Checkbox("GPU Culling Freeze",               &m_GPUCullingFreeze);
        ImGui::Checkbox("Render Wave Cascades",             &m_RenderWaveDisplacementCascades);

        if (m_RenderWaveDisplacementCascades && m_RenderWaveDisplacementCascades != CurrentRenderWaveDisplacementCascades) {
            m_RenderWaveSpectrumCascades = false;
            m_RenderDispersionRelationHeightCascades = false;
            m_RenderSlopeJacobian = false;
        }

        ImGui::Checkbox("Render Wave Spectrum",             &m_RenderWaveSpectrumCascades);

        if (m_RenderWaveSpectrumCascades && m_RenderWaveSpectrumCascades != CurrentRenderWaveSpectrumCascades) {
            m_RenderDispersionRelationHeightCascades = false;
            m_RenderSlopeJacobian = false;
            m_RenderWaveDisplacementCascades = false;
        }

        ImGui::Checkbox("Render Dispersion Relation Height",&m_RenderDispersionRelationHeightCascades);

        if (m_RenderDispersionRelationHeightCascades && m_RenderDispersionRelationHeightCascades != CurrentRenderDispersionRelationHeightCascades) {
            m_RenderWaveSpectrumCascades = false;
            m_RenderSlopeJacobian = false;
            m_RenderWaveDisplacementCascades = false;
        }

        ImGui::Checkbox("Render Jacobian/Slopes Cascades",  &m_RenderSlopeJacobian);

        if (m_RenderSlopeJacobian && m_RenderSlopeJacobian != CurrentRenderDispersionRelationHeightCascades) {
            m_RenderDispersionRelationHeightCascades = false;
            m_RenderWaveSpectrumCascades = false;
            m_RenderWaveDisplacementCascades = false;
        }

        ImGui::Checkbox("Render Fog",                       &m_FogEnabled);

        if (m_TessellationEnabled) {
            ImGui::DragFloat("Tessellation Min Threshold",  &SampleSceneData.TessellationMinThreshold, 1.0f, 0.0f, 1000.0f);
            ImGui::DragFloat("Tessellation Max Threshold",  &SampleSceneData.TessellationMaxThreshold, 1.0f, 0.0f, 1000.0f);
            ImGui::DragFloat("Tessellation Level Min",      &SampleSceneData.TessellationLevelMin, 1.0f, 1.0f, 64.0f);
            ImGui::DragFloat("Tessellation Level Max",      &SampleSceneData.TessellationLevelMax, 1.0f, 1.0f, 64.0f);
            ImGui::DragFloat("Tessellation Step",           &SampleSceneData.TessellationStep, 0.1f, 0.0f, 50.0f);
        }

        ImGui::TreePop();
    }

    if (ImGui::TreeNode("Water Material Settings")) {
        ImGui::ColorPicker3("Water Color",              (float*)&SampleSceneData.WaterColor);
        ImGui::DragFloat3("Water Lighting (Ambient/Diffuse/Specular)", (float*)&SampleSceneData.WaterMaterial, 0.1f, 0.0f, 200.0f);
        ImGui::DragFloat("Water Shininess",             &SampleSceneData.WaterMaterial.w, 1.0f, 0.0f, 3000.0f);
        ImGui::DragFloat("Water Reflection Strength" ,  &SampleSceneData.ReflectionStrength, 0.01f, -10.0f, 10.0f);
        ImGui::DragFloat("Specular Displacement",       &SampleSceneData.SpecularDisplacement, 0.01f, -2.0f, 2.0f);

        ImGui::TreePop();
    }

    if (ImGui::TreeNode("Light Settings")) {
        ImGui::DragFloat3("Light Direction",(float*)&SampleSceneData.LightPosition, 1.0f, -4000.0f, 4000.0f);
        ImGui::DragFloat("Light Strength",  &SampleSceneData.LightPosition.w, 0.02f, 0.0f, 200.0f);
        ImGui::DragFloat3("Light Properties (Ambient/Diffuse/Specular)", (float*)&SampleSceneData.LightProperties, 0.1f, 0.0f, 200.0f);
        ImGui::ColorPicker3("Light Color",  (float*)&SampleSceneData.LightColor);
        ImGui::DragFloat("Sun Radius",	    &SampleSceneData.Sun.z, 0.01f, 0.0f, 5.0f);
        ImGui::DragFloat("Sun Strength",	&SampleSceneData.Sun.w, 0.01f, 0.0f, 5.0f);

        ImGui::TreePop();
    }

    ImGui::Checkbox("(FBM) Fractal Brownian Motion Waves enabled", &m_FBMWavesEnabled);

    if (m_FBMWavesEnabled && m_IFFTWavesEnabled) {
        m_IFFTWavesEnabled = false;
    }

    ImGui::Checkbox("(IFFT) Inverse Fast Fourier Transform Waves enabled", &m_IFFTWavesEnabled);

    if (m_IFFTWavesEnabled && m_FBMWavesEnabled) {
        m_FBMWavesEnabled = false;  
    }

#ifdef IDFT_DISABLED
    if (m_FBMWavesEnabled && m_IDFTWavesEnabled) {
        m_IDFTWavesEnabled = false;
    }

    ImGui::Checkbox("(IDFT) Inverse Discrete Fourier Transform Waves enabled", &m_IDFTWavesEnabled);

    if (m_FBMWavesEnabled && m_IDFTWavesEnabled) {
        m_FBMWavesEnabled = false;
    }
#endif

    if (m_FBMWavesEnabled && ImGui::TreeNode("FBM Wave Settings")) {
        ImGui::DragInt("Wave Count",                                        &SampleSceneData.WaveCount, 1.0f, 0, 200);
        ImGui::Checkbox("Circular Waves Enabled",                           &m_CircularWavesEnabled);
        ImGui::Checkbox("Random Wave Direction Enabled",                    &m_RandomWaveDirectionEnabled);
        ImGui::Checkbox("Fractal Brownian Motion Domain Warping Enabled",   &m_FractalBrownianMotionDomainWarpingEnabled);
        ImGui::DragFloat("Water Depth",                                     &SampleSceneData.WaterDepth, 0.01f, 0.0f, 50.0f);
        ImGui::DragFloat("Sine FBM Wave Amplitude",                         &SampleSceneData.SineFBMAmplitude, 0.001f, 0.0f, 100.0f);
        ImGui::DragFloat("Sine FBM Wave Frequency",                         &SampleSceneData.SineFBMFrequency, 0.001f, 0.0f, 100.0f);
        ImGui::DragFloat("Sine FBM Wave Amplitude Multiplier",              &SampleSceneData.SineFBMWaveAmplitudeMultiplier, 0.001f, 0.0f, 1.0f);
        ImGui::DragFloat("Sine FBM Wave Frequency Multiplier",              &SampleSceneData.SineFBMFrequencyMultiplier, 0.001f, 1.0f, 10.0f);
        ImGui::DragFloat("Drag Mult",                                       &SampleSceneData.DragMult, 1.0f, -100.0f, 100.0f);
        ImGui::DragFloat("Wind Angle",                                      &SampleSceneData.WindAngle, 0.01f, -90.0f, 90.0f);
        ImGui::DragFloat("Wind Speed",                                      &SampleSceneData.WindSpeed, 0.01f, 0.0f, 10.0f);
        ImGui::DragFloat("Temporal Phase Exponent",                         &SampleSceneData.TemporalPhaseExponent, 0.01f, 0.0f, 10.0f);
        ImGui::DragFloat("Height Multiplier",                               &SampleSceneData.HeightMultiplier, 0.01f, 0.0f, 10.0f);

        ImGui::TreePop();
    }

#ifdef IDFT_DISABLED
    if (m_IDFTWavesEnabled && ImGui::TreeNode("IDFT Wave Settings")) {

        wave_cascade_data CurrentParameters = WaveCascade;

        ImGui::DragFloat("Displacement texture scale", &SampleSceneData.Displacement.y, 0.001f, 0.0f, 10.0f);
        ImGui::DragInt("Dimension", (int*)&WAVE_SPECTRUM_DIMENSION, 1.0, 10, 2048);
        ImGui::DragFloat("Patch size", &WaveCascade.PatchSize, 1.0f, 0.0f, 2000.0f);
        ImGui::DragFloat("Wind speed", &WaveCascade.WindSpeed, 1.0f, 0.0f, 200.0f);
        ImGui::DragFloat("Amplitude", &WaveCascade.Amplitude, 0.01f, 0.0f, 200.0f);
        ImGui::DragFloat("Small wave suppression threshold", &WaveCascade.SmallWaveSuppressionThreshold, 0.01f, 0.0f, 10.0f);
        ImGui::DragFloat2("Wind direction", (float*)&WaveCascade.WindDirection, 0.01f, -90.0f, 90.0f);

        if (CurrentParameters != WaveCascade) {
            m_RegenerateIDFTResources = true;
        }

        if (CurrentParameters.Dimension != WAVE_SPECTRUM_DIMENSION) {
            m_ResizeComputeResources = true;
        }

        ImGui::TreePop();
    }
#endif

    if (m_IFFTWavesEnabled && ImGui::TreeNode("IFFT Wave Settings")) {

        ImGui::DragInt("Active Cascades", &SampleSceneData.ActiveWaveSpectrumCascades, 1.0f, 1, CASCADED_WAVE_SPECTRUM_COUNT);

        bool RegenerateWavePreset = false;

        static const char *CurrentWavePreset = WavePresetUI[m_SelectedWavePreset];

        if (ImGui::BeginCombo("Wave Preset", CurrentWavePreset)) {

            for (int ItemIndex = 0; ItemIndex < IM_ARRAYSIZE(WavePresetUI); ItemIndex++) {
                bool IsSelected = (CurrentWavePreset == WavePresetUI[ItemIndex]);

                if (ImGui::Selectable(WavePresetUI[ItemIndex], IsSelected)) {
                    CurrentWavePreset = WavePresetUI[ItemIndex];
                    m_SelectedWavePreset = (WavePreset)ItemIndex;
                    RegenerateWavePreset = true;
                }

                if (IsSelected) {
                    ImGui::SetItemDefaultFocus();
                }
            }

            ImGui::EndCombo();
        }


        ImGui::Checkbox("Horizontal waves enabled", &m_IFFTHorizontalWavesEnabled);
        ImGui::Checkbox("Dispersion Relation enabled", &m_DispersionRelationEnabled);

        wave_spectrum_data CurrentWaveSpectrumData = WaveSpectrumData;
       
        ImGui::Checkbox("Noise foam enabled", &m_NoiseFoamEnabled);

        ImGui::DragFloat("Dispersion Relation Wind speed",      &SampleSceneData.DispersionRelationWindSpeed, 0.1f, 0.0f, 200.0f);
        ImGui::DragFloat("Spectrum Wind speed",                 &WaveSpectrumData.WindSpeed, 1.0f, 0.0f, 1000.0f);
        ImGui::DragFloat2("Wind direction",                     (float*)&WaveSpectrumData.WindDirection, 0.01f, -90.0f, 90.0f);

        if (RegenerateWavePreset) {
            GenerateWaveCascade(m_SelectedWavePreset);
        }

       if (CurrentWaveSpectrumData != WaveSpectrumData) {
            m_RegenerateIFFTResources = true;
       }

        for (size_t WaveSpectrumIndex = 0; WaveSpectrumIndex < SampleSceneData.ActiveWaveSpectrumCascades; WaveSpectrumIndex++) {
            
            std::string WaveSpectrumID = "Wave Spectrum ";

            WaveSpectrumID.append(std::to_string(WaveSpectrumIndex));

            if (ImGui::TreeNode(WaveSpectrumID.c_str())) { 
                wave_cascade_data CurrentParameters = WaveCascade[WaveSpectrumIndex];

                ImGui::DragFloat("Amplitude",                   &WaveCascade[WaveSpectrumIndex].Amplitude, 0.1f, 0.0f, 10.0f);
                ImGui::DragFloat("Small wave suppression",      &WaveCascade[WaveSpectrumIndex].SmallWaveSuppressionThreshold, 0.1f, 0.0f, 10.0f);
                ImGui::DragFloat("Choppiness Scale Factor",     &WaveCascade[WaveSpectrumIndex].Choppiness, 0.1f, -20.0f, 0.0f);
                ImGui::DragFloat("Patch size",                  &WaveCascade[WaveSpectrumIndex].PatchSize, 1.0f, 0.0f, 20000.0f);
                ImGui::DragFloat("Foam Bias",                   &WaveCascade[WaveSpectrumIndex].FoamBias, 0.1f, -10.0f, 10.0f);
                ImGui::DragFloat("Foam Decay Rate",             &WaveCascade[WaveSpectrumIndex].FoamDecayRate, 0.1f, -10.0f, 10.0f);
                ImGui::DragFloat("Foam Threshold",              &WaveCascade[WaveSpectrumIndex].FoamHeightThreshold, 0.1f, 0.0f, 10.0f);
                ImGui::DragFloat("Foam Add",                    &WaveCascade[WaveSpectrumIndex].FoamAdd, 0.1f, -10.0f, 10.0f);

                if (WaveSpectrumIndex == 0) {
                    ImGui::DragFloat("Foam edge softness", &WaveCascade[WaveSpectrumIndex].FoamMicroDetailWeight, 0.01f, 0.0f, 1.0f);
                } else {
                    ImGui::DragFloat("Foam micro detail weight", &WaveCascade[WaveSpectrumIndex].FoamMicroDetailWeight, 0.01f, 0.0f, 1.0f);
                }

                if (CurrentParameters != WaveCascade[WaveSpectrumIndex]) {
                    m_RegenerateIFFTResources = true;
                }

                ImGui::TreePop();
            }
        }

        ImGui::TreePop();
    }

    ImGui::SeparatorText("Textures preview");

#ifdef IDFT_DISABLED
    if (ImGui::TreeNode("IDFT Result")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiIDFTResult,
            ImVec2(512.0f, 512.0f)
        );

        ImGui::TreePop();
    }
#endif

    if (ImGui::TreeNode("IFFT Result - Height Map")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiIFFTResult_Height,
            ImVec2(400.0f, 400.0f)
        );

        ImGui::TreePop();
    }

    if (ImGui::TreeNode("IFFT Result - Normal Map")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiIFFTResult_Normal,
            ImVec2(400.0f, 400.0f)
        );

        ImGui::TreePop();
    }

    if (ImGui::TreeNode("IFFT Result - Horizontal Map")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiIFFTResult_HorizontalDisplacement,
            ImVec2(400.0f, 400.0f)
        );

        ImGui::TreePop();
    }

    if (ImGui::TreeNode("Wave Spectrum - Dispersion Relation Height")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiWaveDispersionRelationHeight,
            ImVec2(400.0f, 400.0f)
        );

        ImGui::TreePop();
    }

    if (ImGui::TreeNode("Wave Spectrum - Dispersion Relation Slopes")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiWaveDispersionRelationSlopes,
            ImVec2(400.0f, 400.0f)
        );

        ImGui::TreePop();
    }

    // Wave Spectrum final image will contain values greater than 1.0, and
    // smaller than 0.0, those are being "ignored" by ImGui pipeline. The image
    // will also contain 0.0 or negative values in the alpha channel since we're
    // using it as a "buffer" of data rather than an image per se, those are also 
    // being "ignored" by ImGui pipeline. Expect to see only the conjugate part 
    // (blue and alpha channels) of the spectrum in a range from 0.0 to 1.0.
    //
    // I might populate the alpha channel later just for the sake of visualization 
    // but need to understand first how displacement calculation will be impacted 
    // if doing so.
    if (ImGui::TreeNode("Wave Spectrum")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiPhillipsWaveSpectrumDescriptorSet,
            ImVec2(400.0f, 400.0f)
        );

        ImGui::TreePop();
    }

    /*
    if (ImGui::TreeNode("Displacement Preview")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiDisplacementTextureDescriptorSet, 
            ImVec2(400.0f, 400.0f)
        );
        ImGui::TreePop();
    }

    if (ImGui::TreeNode("Displacement Normal Preview")) {
        ImGui::Image(
            (ImTextureID)m_ImGuiDisplacementNormalTextureDescriptorSet, 
            ImVec2(400.0f, 400.0f)
        );
        ImGui::TreePop();
    }
    */
}

void OceanRendering::Resize(uint32_t width, uint32_t height) {
	m_ScreenWidth	= width;
	m_ScreenHeight	= height;

	m_Camera.Resize(m_ScreenWidth, m_ScreenHeight);

    CreateDisplaySizeDependentResources(m_ScreenWidth, m_ScreenHeight);

	m_OffscreenRenderTarget->Resize(m_ScreenWidth, m_ScreenHeight, m_OffscreenRenderPassDescription);
    m_HDRPostProcessRenderTarget->Resize(m_ScreenWidth, m_ScreenHeight, m_HDRPostEffectsRenderPassDescription);

	Graphics::GraphicsDevice* gfxDevice = Graphics::GetDevice();
   
    for (int i = 0; i < Graphics::FRAMES_IN_FLIGHT; i++) {
        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[2], m_FrameDescriptorSet[i], m_OffscreenPassResolvedColor);
        gfxDevice->WriteDescriptor(m_FrameInputLayout.bindings[3], m_FrameDescriptorSet[i], m_OffscreenResolvedDepth);
	}
}

RUN_APPLICATION(OceanRendering);
