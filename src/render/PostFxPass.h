#pragma once

#include <vtkImageProcessingPass.h>

class vtkOpenGLFramebufferObject;
class vtkOpenGLQuadHelper;
class vtkTextureObject;

// Cinematic post-processing applied to the finished (tone mapped) image in one full screen pass:
// bloom around very bright pixels (lamps, glints, chrome), vignette, a touch of chromatic
// aberration, S-curve colour grading and a static film grain.
//
// Same structure as vtkToneMappingPass: render the delegate into a texture, then draw a
// full screen quad that reads it.
class PostFxPass : public vtkImageProcessingPass
{
public:
    static PostFxPass* New();
    vtkTypeMacro(PostFxPass, vtkImageProcessingPass);

    void Render(const vtkRenderState* s) override;
    void ReleaseGraphicsResources(vtkWindow* w) override;

    // 0 = off ... 1 = default look ... 2 = strong
    vtkSetClampMacro(Strength, float, 0.0f, 3.0f);
    vtkGetMacro(Strength, float);

    // How much the colour grade's S-curve deepens shadows / brightens highlights.
    // 0 = none, 1 = the original look. Separate from Strength so dark parts can keep detail.
    vtkSetClampMacro(Contrast, float, 0.0f, 3.0f);
    vtkGetMacro(Contrast, float);

protected:
    PostFxPass() = default;
    ~PostFxPass() override;

    vtkOpenGLFramebufferObject* FrameBufferObject = nullptr;
    vtkTextureObject* ColorTexture = nullptr;
    vtkOpenGLQuadHelper* QuadHelper = nullptr;
    float Strength = 1.0f;
    float Contrast = 0.5f;

private:
    PostFxPass(const PostFxPass&) = delete;
    void operator=(const PostFxPass&) = delete;
};
