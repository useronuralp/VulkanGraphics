..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe bokehPass.frag -o bokehPassFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe swapchain.frag -o swapchainFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe finalPassShader.frag -o finalPassShaderFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe upscaleShader.frag -o upscaleShaderFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe blurShader.frag -o	blurShaderFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe quadRender.vert -o	quadRenderVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe brightnessFilter.frag -o brightnessFilterFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe emissiveShader.frag -o	emissiveShaderFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe emissiveShader.vert -o	emissiveShaderVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe particle.frag -o particleFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe particle.vert -o particleVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe shadowPass.vert -o	shadowPassVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe pointShadowPass.frag -o pointShadowPassFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe pointShadowPass.vert -o pointShadowPassVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe pointShadowPass.geom -o pointShadowPassGEOM.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe PBRShader.vert -o PBRShaderVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe PBRShader.frag -o PBRShaderFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe cubemap.frag -o cubemapFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe cubemap.vert -o cubemapVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe Clouds.frag -o CloudsFRAG.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe Clouds.vert -o CloudsVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe cloudCompute.comp -o cloudComputeCOMP.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe noise3D.comp -o noise3DCOMP.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe ptCornell.comp -o ptCornellCOMP.spv
REM Ray tracing stages need SPIR-V 1.4+, so target Vulkan 1.3 (the default target is 1.0).
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptScene.rgen -o ptSceneRGEN.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptScene.rmiss -o ptSceneRMISS.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptScene.rchit -o ptSceneRCHIT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptScene.rahit -o ptSceneRAHIT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptShadow.rmiss -o ptShadowRMISS.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptBloomDownsample.comp -o ptBloomDownsampleCOMP.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptBloomUpsample.comp -o ptBloomUpsampleCOMP.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptDisplay.vert -o ptDisplayVERT.spv
..\..\vendor\VULKAN\1.4.328.1\Bin\glslc.exe --target-env=vulkan1.3 ptDisplay.frag -o ptDisplayFRAG.spv
pause