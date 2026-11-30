#include "render/PostFxPass.h"

#include <vtkObjectFactory.h>
#include <vtkOpenGLError.h>
#include <vtkOpenGLFramebufferObject.h>
#include <vtkOpenGLQuadHelper.h>
#include <vtkOpenGLRenderUtilities.h>
#include <vtkOpenGLRenderWindow.h>
#include <vtkOpenGLShaderCache.h>
#include <vtkOpenGLState.h>
#include <vtkRenderState.h>
#include <vtkRenderer.h>
#include <vtkShaderProgram.h>
#include <vtkTextureObject.h>

vtkStandardNewMacro(PostFxPass);

PostFxPass::~PostFxPass()
{
    // Graphics resources are released in ReleaseGraphicsResources().
}

void PostFxPass::Render(const vtkRenderState* s)
{
    vtkOpenGLClearErrorMacro();

    this->NumberOfRenderedProps = 0;

    vtkRenderer* r = s->GetRenderer();
    vtkOpenGLRenderWindow* renWin = static_cast<vtkOpenGLRenderWindow*>(r->GetRenderWindow());
    vtkOpenGLState* ostate = renWin->GetState();

    vtkOpenGLState::ScopedglEnableDisable bsaver(ostate, GL_BLEND);
    vtkOpenGLState::ScopedglEnableDisable dsaver(ostate, GL_DEPTH_TEST);

    if (this->DelegatePass == nullptr)
    {
        vtkWarningMacro("no delegate in PostFxPass.");
        return;
    }

    int x, y, w, h;
    r->GetTiledSizeAndOrigin(&w, &h, &x, &y);

    if (this->ColorTexture == nullptr)
    {
        this->ColorTexture = vtkTextureObject::New();
        this->ColorTexture->SetContext(renWin);
        this->ColorTexture->SetMinificationFilter(vtkTextureObject::Linear);
        this->ColorTexture->SetMagnificationFilter(vtkTextureObject::Linear);
        this->ColorTexture->Allocate2D(w, h, 4, VTK_FLOAT);
    }
    this->ColorTexture->Resize(w, h);

    if (this->FrameBufferObject == nullptr)
    {
        this->FrameBufferObject = vtkOpenGLFramebufferObject::New();
        this->FrameBufferObject->SetContext(renWin);
    }

    renWin->GetState()->PushFramebufferBindings();
    this->RenderDelegate(s, w, h, w, h, this->FrameBufferObject, this->ColorTexture);
    renWin->GetState()->PopFramebufferBindings();

    if (!this->QuadHelper)
    {
        std::string FSSource = vtkOpenGLRenderUtilities::GetFullScreenQuadFragmentShaderTemplate();

        vtkShaderProgram::Substitute(FSSource, "//VTK::FSQ::Decl",
            "uniform sampler2D source;\n"
            "uniform vec2 resolution;\n"
            "uniform float strength;\n"
            "uniform float contrast;\n"
            "float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }\n"
            "vec3 safeSample(vec2 uv)\n"
            "{\n"
            // stay inside the image: the texture wraps, which would bleed in the opposite edge
            "  vec3 c = texture2D(source, clamp(uv, 0.5 / resolution, 1.0 - 0.5 / resolution)).rgb;\n"
            "  return vec3(isnan(c.r) ? 1.0 : c.r, isnan(c.g) ? 1.0 : c.g, isnan(c.b) ? 1.0 : c.b);\n"
            "}\n"
            "//VTK::FSQ::Decl");

        vtkShaderProgram::Substitute(FSSource, "//VTK::FSQ::Impl",
            "  vec4 pixel = texture2D(source, texCoord);\n"
            "  vec2 uv = texCoord;\n"
            "  vec2 px = 1.0 / resolution;\n"
            "  vec2 dir = uv - vec2(0.5);\n"
            "  float d = length(dir * vec2(resolution.x / resolution.y, 1.0));\n"

            // chromatic aberration: red/blue drift apart towards the corners
            "  vec2 off = dir * (0.006 * strength) * d;\n"
            "  vec3 col;\n"
            "  col.r = safeSample(uv + off).r;\n"
            "  col.g = safeSample(uv).g;\n"
            "  col.b = safeSample(uv - off).b;\n"

            // bloom: only the (clipped) brightest pixels glow
            "  vec3 glow = vec3(0.0);\n"
            "  float wsum = 0.0;\n"
            "  float rad = resolution.y * 0.022;\n"
            "  for (int i = 0; i < 48; ++i)\n"
            "  {\n"
            "    float t = (float(i) + 0.5) / 48.0;\n"
            "    float rr = sqrt(t);\n"
            "    float a = float(i) * 2.39996323;\n"
            "    vec2 o = vec2(cos(a), sin(a)) * rr * rad * px;\n"
            "    vec3 c = safeSample(uv + o);\n"
            "    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
            "    float k = smoothstep(0.96, 1.0, lum);\n"
            "    float w = 1.0 - 0.7 * rr;\n"
            "    glow += c * k * w;\n"
            "    wsum += w;\n"
            "  }\n"
            "  glow /= wsum;\n"
            "  col += glow * 0.5 * strength;\n"

            // vignette
            "  float vig = smoothstep(0.40, 1.00, d);\n"
            "  col *= 1.0 - 0.50 * strength * vig;\n"

            // colour grade: gentle S-curve, cool shadows / warm highlights
            "  float l = dot(col, vec3(0.2126, 0.7152, 0.0722));\n"
            "  vec3 curved = col * col * (3.0 - 2.0 * col);\n"
            "  col = mix(col, curved, 0.35 * strength * contrast);\n"
            "  col *= mix(vec3(0.97, 1.0, 1.04), vec3(1.03, 1.0, 0.96), smoothstep(0.2, 0.85, l));\n"

            // static film grain (the same on every frame, so saved images are stable)
            "  float n = hash(uv * resolution) - 0.5;\n"
            "  col += n * 0.04 * strength * (1.0 - 0.6 * l);\n"

            "  gl_FragData[0] = vec4(clamp(col, 0.0, 1.0), pixel.a);\n"
            "//VTK::FSQ::Impl");

        this->QuadHelper = new vtkOpenGLQuadHelper(renWin,
            vtkOpenGLRenderUtilities::GetFullScreenQuadVertexShader().c_str(), FSSource.c_str(), "");
    }
    else
    {
        renWin->GetShaderCache()->ReadyShaderProgram(this->QuadHelper->Program);
    }

    if (!this->QuadHelper->Program || !this->QuadHelper->Program->GetCompiled())
    {
        vtkErrorMacro("Couldn't build the post-processing shader program.");
        return;
    }

    this->ColorTexture->Activate();
    this->QuadHelper->Program->SetUniformi("source", this->ColorTexture->GetTextureUnit());
    const float resolution[2] = {static_cast<float>(w), static_cast<float>(h)};
    this->QuadHelper->Program->SetUniform2f("resolution", resolution);
    this->QuadHelper->Program->SetUniformf("strength", this->Strength);
    this->QuadHelper->Program->SetUniformf("contrast", this->Contrast);

    ostate->vtkglDisable(GL_BLEND);
    ostate->vtkglDisable(GL_DEPTH_TEST);
    ostate->vtkglClear(GL_DEPTH_BUFFER_BIT);
    ostate->vtkglViewport(x, y, w, h);
    ostate->vtkglScissor(x, y, w, h);

    this->QuadHelper->Render();

    this->ColorTexture->Deactivate();

    vtkOpenGLCheckErrorMacro("failed after PostFxPass::Render");
}

void PostFxPass::ReleaseGraphicsResources(vtkWindow* w)
{
    this->Superclass::ReleaseGraphicsResources(w);

    if (this->QuadHelper)
    {
        delete this->QuadHelper;
        this->QuadHelper = nullptr;
    }
    if (this->FrameBufferObject)
    {
        this->FrameBufferObject->Delete();
        this->FrameBufferObject = nullptr;
    }
    if (this->ColorTexture)
    {
        this->ColorTexture->Delete();
        this->ColorTexture = nullptr;
    }
}
