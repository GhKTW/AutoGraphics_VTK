#include "render/RenderEffects.h"

#include "mesh/MeshEditUtils.h"
#include "render/PostFxPass.h"
#include "render/ProceduralTextures.h"
#include "render/TextureLoader.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkDepthOfFieldPass.h>
#include <vtkFloatArray.h>
#include <vtkHDRReader.h>
#include <vtkImageData.h>
#include <vtkIdList.h>
#include <vtkIntArray.h>
#include <vtkLight.h>
#include <vtkLightCollection.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderStepsPass.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkSSAOPass.h>
#include <vtkSkybox.h>
#include <vtkTexture.h>
#include <vtkToneMappingPass.h>
#include <vtkOpenGLFXAAPass.h>

#ifdef RABIT_HAS_OSPRAY
#include <vtkOSPRayActorNode.h>
#include <vtkOSPRayLightNode.h>
#include <vtkOSPRayPass.h>
#include <vtkOSPRayRendererNode.h>
#endif
#include <vtkUnsignedCharArray.h>

namespace
{
constexpr double kDeg = 3.14159265358979323846 / 180.0;

// Studio corner soft boxes (fractions of the model size): front-left/right and rear-left/right,
// a little above the roof, angled down at the car.
constexpr double kSoftboxWidth = 0.22;
constexpr double kSoftboxTall = 0.30;
constexpr double kSoftboxRadiance = 55.0;

// Studio ceiling lamp bars (fractions of the model size).
constexpr int kLampCount = 10;
constexpr double kLampSpacing = 0.46;
constexpr double kLampWidth = 0.075;
constexpr double kLampLength = 4.6;
constexpr double kLampRadiance = 14.0;   // path tracer   // path tracer

double toSrgb(double linear)
{
    return std::pow(std::min(1.0, std::max(0.0, linear)), 1.0 / 2.2);
}
}

bool RenderEffects::rayTracingAvailable()
{
#ifdef RABIT_HAS_OSPRAY
    return true;
#else
    return false;
#endif
}

bool RenderSettings::set(const QString& key, double v)
{
    const bool b = v != 0.0;
    if (key == "pbr") pbr = b;
    else if (key == "coat") coat = b;
    else if (key == "ibl") ibl = b;
    else if (key == "sky") sky = b;
    else if (key == "floor") floor = b;
    else if (key == "floorcolor") floorColor = static_cast<int>(v);
    else if (key == "reflection") reflection = b;
    else if (key == "shadows") shadows = b;
    else if (key == "ssao") ssao = b;
    else if (key == "tone") tone = b;
    else if (key == "fxaa") fxaa = b;
    else if (key == "dof") dof = b;
    else if (key == "glass") glass = b;
    else if (key == "tex") textures = b;
    else if (key == "lamps") lamps = b;
    else if (key == "softbox") softboxes = b;
    else if (key == "rt") raytrace = b;
    else if (key == "denoise") denoise = b;
    else if (key == "post") post = b;
    else if (key == "poststrength") postStrength = v;
    else if (key == "contrast") postContrast = std::max(0.0, v);
    else if (key == "rtframes") rtFrames = std::max(1, static_cast<int>(v));
    else if (key == "env") env = static_cast<int>(v);
    else if (key == "exposure") exposure = v;
    else if (key == "lamp") lampPower = std::max(0.0, v);
    else if (key == "lampheight") lampHeight = std::max(0.05, v);
    else if (key == "dome") dome = std::max(0.0, v);
    else if (key == "sbpower") softboxPower = std::max(0.0, v);
    else if (key == "sbdist") softboxDistance = std::max(0.1, v);
    else if (key == "sbangle") softboxAngle = v;
    else if (key == "sbheight") softboxHeight = std::max(0.0, v);
    else if (key == "az") sunAzimuth = v;
    else if (key == "el") sunElevation = v;
    else return false;
    return true;
}

RenderEffects::RenderEffects(vtkRenderer* renderer, vtkRenderWindow* window)
    : m_renderer(renderer)
    , m_window(window)
{
    m_defaultMaterial.name = "default";
    m_defaultMaterial.baseColor[0] = 0.55;
    m_defaultMaterial.baseColor[1] = 0.58;
    m_defaultMaterial.baseColor[2] = 0.64;
    m_defaultMaterial.metallic = 0.7;
    m_defaultMaterial.roughness = 0.3;
    m_defaultMaterial.carPaint = true;
}

RenderEffects::~RenderEffects()
{
    if (m_enabled)
        teardown();
}

void RenderEffects::ensureObjects()
{
    if (m_objectsReady)
        return;

    m_floorMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    m_floorMapper->ScalarVisibilityOff();
    m_floorActor = vtkSmartPointer<vtkActor>::New();
    m_floorActor->SetMapper(m_floorMapper);
    m_floorActor->PickableOff();


    {
        vtkNew<vtkImageData> white;
        white->SetDimensions(1, 1, 1);
        vtkNew<vtkUnsignedCharArray> px;
        px->SetNumberOfComponents(3);
        px->SetNumberOfTuples(1);
        px->SetTuple3(0, 255, 255, 255);
        white->GetPointData()->SetScalars(px);
        m_whiteTexture = vtkSmartPointer<vtkTexture>::New();
        m_whiteTexture->SetInputData(white);
        m_whiteTexture->UseSRGBColorSpaceOn();
    }

    m_skybox = vtkSmartPointer<vtkSkybox>::New();
    m_skybox->SetProjectionToSphere();
    m_skybox->PickableOff();

    m_sun = vtkSmartPointer<vtkLight>::New();
    m_sun->SetLightTypeToSceneLight();
    m_sun->SetPositional(true);
    m_sun->SetColor(1.0, 0.96, 0.9);

    m_steps = vtkSmartPointer<vtkRenderStepsPass>::New();

    m_shadowMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    m_shadowMapper->ScalarVisibilityOff();
    m_shadowMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-3.0, -3.0);
    m_shadowActor = vtkSmartPointer<vtkActor>::New();
    m_shadowActor->SetMapper(m_shadowMapper);
    m_shadowActor->PickableOff();
    m_shadowActor->ForceTranslucentOn();
    m_shadowActor->GetProperty()->LightingOff();
    m_shadowActor->GetProperty()->SetColor(0.0, 0.0, 0.0);

    m_ssaoPass = vtkSmartPointer<vtkSSAOPass>::New();
    m_ssaoPass->SetKernelSize(128);
    m_ssaoPass->BlurOn();

    m_dofPass = vtkSmartPointer<vtkDepthOfFieldPass>::New();
    m_dofPass->AutomaticFocalDistanceOn();

    m_postPass = vtkSmartPointer<PostFxPass>::New();
    m_tonePass = vtkSmartPointer<vtkToneMappingPass>::New();
    m_tonePass->SetToneMappingType(vtkToneMappingPass::GenericFilmic);
    m_tonePass->SetUseACES(true);

    m_objectsReady = true;
}

void RenderEffects::setEnabled(bool on)
{
    if (on == m_enabled)
        return;

    if (on)
    {
        ensureObjects();
        m_enabled = true;

        m_renderer->GetBackground(m_savedBackground);
        m_savedGradient = m_renderer->GetGradientBackground();

        rebuildPieces();
        buildFloor();
        buildStudioLights();
        install();
        applyAll();
    }
    else
    {
        teardown();
        m_enabled = false;
    }
}

void RenderEffects::install()
{
    m_renderer->AddActor(m_floorActor);
    m_renderer->AddActor(m_shadowActor);
    m_renderer->AddActor(m_skybox);
    for (Piece& p : m_pieces)
    {
        m_renderer->AddActor(p.actor);
        m_renderer->AddActor(p.mirror);
    }
    // Park the preview's lights (its automatic headlight) and keep the renderer from creating a
    // new one: the lit view uses only its own lights, added in applyLighting / applyStudioLights.
    m_savedLights.clear();
    vtkLightCollection* lights = m_renderer->GetLights();
    lights->InitTraversal();
    while (vtkLight* light = lights->GetNextItem())
        m_savedLights.emplace_back(light);
    m_renderer->RemoveAllLights();
    m_savedAutoLight = m_renderer->GetAutomaticLightCreation();
    m_renderer->AutomaticLightCreationOff();

    for (auto& a : m_softboxes)
        m_renderer->AddActor(a);
    for (auto& a : m_lampBars)
        m_renderer->AddActor(a);
}

void RenderEffects::teardown()
{
    // Passes keep their own GL objects; free them while the context is still alive.
    for (vtkRenderPass* pass : {static_cast<vtkRenderPass*>(m_tonePass.Get()), static_cast<vtkRenderPass*>(m_ssaoPass.Get()),
                                static_cast<vtkRenderPass*>(m_dofPass.Get()), static_cast<vtkRenderPass*>(m_steps.Get()),
                                static_cast<vtkRenderPass*>(m_postPass.Get()), static_cast<vtkRenderPass*>(m_fxaaPass.Get())})
    {
        if (pass)
            pass->ReleaseGraphicsResources(m_window);
    }
    m_renderer->RemoveActor(m_floorActor);
    m_renderer->RemoveActor(m_shadowActor);
    m_renderer->RemoveActor(m_skybox);
    for (Piece& p : m_pieces)
    {
        m_renderer->RemoveActor(p.actor);
        m_renderer->RemoveActor(p.mirror);
    }
    m_renderer->RemoveLight(m_sun);

    for (auto& a : m_softboxes)
        m_renderer->RemoveActor(a);
    for (auto& l : m_softboxLights)
        m_renderer->RemoveLight(l);
    for (auto& a : m_lampBars)
        m_renderer->RemoveActor(a);
    for (auto& l : m_lampLights)
        m_renderer->RemoveLight(l);

    for (auto& light : m_savedLights)
        m_renderer->AddLight(light);
    m_savedLights.clear();
    m_renderer->SetAutomaticLightCreation(m_savedAutoLight);

    m_renderer->SetPass(nullptr);
    m_renderer->SetUseFXAA(false);
    m_renderer->SetUseImageBasedLighting(false);
    m_renderer->SetEnvironmentTexture(nullptr);

    m_renderer->SetBackground(m_savedBackground);
    m_renderer->SetGradientBackground(m_savedGradient);
    m_renderer->GetActiveCamera()->SetFocalDisk(1.0);
}

void RenderEffects::setScene(vtkPolyData* visibleMesh, const QVector<MaterialInfo>& materials, const double bounds[6])
{
    m_mesh = visibleMesh;
    m_materials = materials;
    for (int i = 0; i < 6; ++i)
        m_bounds[i] = bounds[i];
    m_extent = std::max({m_bounds[1] - m_bounds[0], m_bounds[3] - m_bounds[2], m_bounds[5] - m_bounds[4], 1e-6});

    if (!m_enabled)
        return;

    for (Piece& p : m_pieces)
    {
        m_renderer->RemoveActor(p.actor);
        m_renderer->RemoveActor(p.mirror);
    }
    rebuildPieces();
    buildFloor();
    for (auto& a : m_softboxes)
        m_renderer->RemoveActor(a);
    for (auto& l : m_softboxLights)
        m_renderer->RemoveLight(l);
    for (auto& a : m_lampBars)
        m_renderer->RemoveActor(a);
    for (auto& l : m_lampLights)
        m_renderer->RemoveLight(l);
    buildStudioLights();
    for (auto& a : m_softboxes)
        m_renderer->AddActor(a);
    for (auto& a : m_lampBars)
        m_renderer->AddActor(a);
    for (Piece& p : m_pieces)
    {
        m_renderer->AddActor(p.actor);
        m_renderer->AddActor(p.mirror);
    }
    applyAll();
}

const MaterialInfo& RenderEffects::materialFor(int index) const
{
    if (index >= 0 && index < m_materials.size())
        return m_materials[index];
    return m_defaultMaterial;
}

void RenderEffects::rebuildPieces()
{
    m_pieces.clear();
    if (!m_mesh || m_mesh->GetNumberOfCells() == 0)
        return;

    auto* matIds = vtkIntArray::SafeDownCast(m_mesh->GetCellData()->GetArray("MatId"));

    std::map<int, std::vector<vtkIdType>> byMaterial;
    for (vtkIdType cid = 0; cid < m_mesh->GetNumberOfCells(); ++cid)
        byMaterial[matIds ? matIds->GetValue(cid) : -1].push_back(cid);

    const double zFloor = m_bounds[4];
    for (auto& [materialIndex, cells] : byMaterial)
    {
        Piece piece;
        piece.materialIndex = materialIndex;

        auto poly = MeshEditUtils::extractCellsKeepData(m_mesh, cells);
        piece.mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        piece.mapper->SetInputData(poly);
        piece.mapper->ScalarVisibilityOff();

        piece.actor = vtkSmartPointer<vtkActor>::New();
        piece.actor->SetMapper(piece.mapper);
        piece.actor->PickableOff();

        // Mirror image below the floor: seen through the slightly transparent floor.
        piece.mirror = vtkSmartPointer<vtkActor>::New();
        piece.mirror->ShallowCopy(piece.actor);
        piece.mirror->SetScale(1.0, 1.0, -1.0);
        piece.mirror->SetPosition(0.0, 0.0, 2.0 * zFloor);
        piece.mirror->PickableOff();

        m_pieces.push_back(piece);
    }
}

void RenderEffects::buildFloor()
{
    const double cx = 0.5 * (m_bounds[0] + m_bounds[1]);
    const double cy = 0.5 * (m_bounds[2] + m_bounds[3]);
    const double half = m_extent * 30.0;
    const double z = m_bounds[4] - m_extent * 0.0015;
    const double tile = m_extent * 1.3;

    vtkNew<vtkPoints> points;
    const double xs[4] = {cx - half, cx + half, cx + half, cx - half};
    const double ys[4] = {cy - half, cy - half, cy + half, cy + half};

    vtkNew<vtkFloatArray> normals;
    normals->SetNumberOfComponents(3);
    normals->SetName("Normals");
    vtkNew<vtkFloatArray> tcoords;
    tcoords->SetNumberOfComponents(2);
    tcoords->SetName("TCoords");

    for (int i = 0; i < 4; ++i)
    {
        points->InsertNextPoint(xs[i], ys[i], z);
        normals->InsertNextTuple3(0.0, 0.0, 1.0);
        tcoords->InsertNextTuple2((xs[i] - (cx - half)) / tile, (ys[i] - (cy - half)) / tile);
    }

    vtkNew<vtkCellArray> polys;
    const vtkIdType quad[4] = {0, 1, 2, 3};
    polys->InsertNextCell(4, quad);

    vtkNew<vtkPolyData> poly;
    poly->SetPoints(points);
    poly->SetPolys(polys);
    poly->GetPointData()->SetNormals(normals);
    poly->GetPointData()->SetTCoords(tcoords);
    m_floorMapper->SetInputData(poly);
}

vtkSmartPointer<vtkTexture> RenderEffects::makeEnvironmentTexture(int env)
{
    if (env == 2 && m_hdrTexture)
        return m_hdrTexture;

    auto tex = vtkSmartPointer<vtkTexture>::New();
    tex->SetInputData(ProceduralTextures::environmentImage(m_settings.sunAzimuth, m_settings.sunElevation, env == 1, m_settings.raytrace, m_settings.dome));
    tex->SetColorModeToDirectScalars();
    tex->MipmapOn();
    tex->InterpolateOn();
    return tex;
}

bool RenderEffects::loadHdr(const QString& path, QString& errorMessage)
{
    vtkNew<vtkHDRReader> reader;
    const QByteArray utf8 = path.toUtf8();
    if (!reader->CanReadFile(utf8.constData()))
    {
        errorMessage = QStringLiteral("Not a readable Radiance .hdr file: %1").arg(path);
        return false;
    }
    reader->SetFileName(utf8.constData());
    reader->Update();

    vtkImageData* image = reader->GetOutput();
    int dims[3];
    image->GetDimensions(dims);
    if (dims[0] < 2 || dims[1] < 2)
    {
        errorMessage = QStringLiteral("The HDR image is empty.");
        return false;
    }

    m_hdrTexture = vtkSmartPointer<vtkTexture>::New();
    m_hdrTexture->SetInputConnection(reader->GetOutputPort());
    m_hdrTexture->SetColorModeToDirectScalars();
    m_hdrTexture->MipmapOn();
    m_hdrTexture->InterpolateOn();

    m_settings.env = 2;
    m_envKey = -1;
    if (m_enabled)
        applyAll();
    return true;
}

void RenderEffects::setSettings(const RenderSettings& settings)
{
    m_settings = settings;
    if (!rayTracingAvailable())
        m_settings.raytrace = false;   // keeps the raster stand-ins active in builds without OSPRay
    if (m_settings.env == 2 && !m_hdrTexture)
        m_settings.env = 1;
    if (m_enabled)
        applyAll();
}

void RenderEffects::applyAll()
{
    applyMaterials();
    applyEnvironment();
    applyFloor();
    applyLighting();
    applyStudioLights();
    buildShadow();
    applyPasses();
}

// Cached image textures. orm >= 0: build an occlusion/roughness/metallic texture from a roughness map.
vtkSmartPointer<vtkTexture> RenderEffects::textureFor(const QString& key, const QString& path, bool srgb, double orm)
{
    const QString cacheKey = key + QLatin1Char('|') + path + QLatin1Char('|') + QString::number(orm, 'f', 3);
    auto it = m_textureCache.find(cacheKey);
    if (it != m_textureCache.end())
        return it.value();

    vtkSmartPointer<vtkTexture> tex = orm >= 0.0 ? TextureLoader::makeOrm(path, orm) : TextureLoader::load(path, srgb);
    m_textureCache.insert(cacheKey, tex);   // a failed load is cached too (null)
    return tex;
}

void RenderEffects::applyMaterials()
{
    for (Piece& piece : m_pieces)
    {
        const MaterialInfo& m = materialFor(piece.materialIndex);
        vtkProperty* p = piece.actor->GetProperty();

        const bool glass = m.glass && m_settings.glass;
        const bool lamp = m.lamp && m_settings.lamps;
        double opacity = m.opacity;

        if (m_settings.pbr)
        {
            p->SetInterpolationToPBR();
            p->SetColor(m.baseColor[0], m.baseColor[1], m.baseColor[2]);
            p->SetMetallic(m.metallic);
            p->SetRoughness(std::max(0.04, m.roughness));
            p->SetEmissiveFactor(m.emissive[0], m.emissive[1], m.emissive[2]);
            if (m_settings.coat && m.carPaint)
            {
                p->SetCoatStrength(1.0);
                p->SetCoatRoughness(0.03);
                p->SetCoatColor(1.0, 1.0, 1.0);
            }
            else
            {
                p->SetCoatStrength(0.0);
            }

            if (glass)
            {
                // See-through glass: smooth, no metal, a perfectly smooth coat for the reflections.
                // Headlight / tail lamp lenses are nearly clear, windows have a dark privacy tint.
                if (m.glassTinted)
                {
                    p->SetColor(0.012, 0.014, 0.017);
                    opacity = 0.38;
                }
                else
                {
                    p->SetColor(0.04, 0.045, 0.05);
                    opacity = 0.07;
                }
                p->SetMetallic(0.0);
                p->SetRoughness(0.02);
                p->SetCoatStrength(1.0);
                p->SetCoatRoughness(0.0);
                p->SetCoatColor(1.0, 1.0, 1.0);
            }

            if (lamp)
            {
                constexpr double kLampGlow = 12.0;
                p->SetEmissiveTexture(m_whiteTexture);
                p->SetEmissiveFactor(m.baseColor[0] * kLampGlow, m.baseColor[1] * kLampGlow, m.baseColor[2] * kLampGlow);
            }
            else
            {
                p->RemoveTexture("emissiveTex");
            }
        }
        else
        {
            // Classic Phong for comparison with PBR.
            p->SetInterpolationToPhong();
            p->SetColor(toSrgb(m.baseColor[0]), toSrgb(m.baseColor[1]), toSrgb(m.baseColor[2]));
            p->SetAmbient(0.12);
            p->SetDiffuse(0.85);
            p->SetSpecular(0.15 + 0.6 * m.metallic);
            p->SetSpecularColor(1.0, 1.0, 1.0);
            const double shininess = std::pow(1.0 - m.roughness, 2.0) * 100.0;
            p->SetSpecularPower(std::max(4.0, shininess));
            if (glass)
            {
                p->SetColor(0.01, 0.01, 0.015);
                p->SetSpecular(1.0);
                p->SetSpecularPower(250.0);
                opacity = m.glassTinted ? 0.38 : 0.07;
            }
        }
        p->SetOpacity(opacity);

        // Image textures linked in the model file.
        vtkSmartPointer<vtkTexture> baseTex, normalTex, ormTex;
        if (m_settings.textures)
        {
            if (!m.texBase.isEmpty())
                baseTex = textureFor("base", m.texBase, true, -1.0);
            if (!m.texNormal.isEmpty())
                normalTex = textureFor("normal", m.texNormal, false, -1.0);
            if (!m.texRoughness.isEmpty())
                ormTex = textureFor("orm", m.texRoughness, false, m.metallic);
        }

        if (m_settings.pbr)
        {
            piece.actor->SetTexture(nullptr);
            if (baseTex)
            {
                p->SetColor(1.0, 1.0, 1.0);   // the texture carries the colour
                p->SetBaseColorTexture(baseTex);
            }
            else
            {
                p->RemoveTexture("albedoTex");
            }

            if (normalTex)
                p->SetNormalTexture(normalTex);
            else
                p->RemoveTexture("normalTex");

            if (ormTex)
            {
                p->SetORMTexture(ormTex);   // scales the factors below: roughness / metallic come from the image
                p->SetRoughness(1.0);
                p->SetMetallic(1.0);
            }
            else
            {
                p->RemoveTexture("materialTex");
            }
        }
        else
        {
            p->RemoveTexture("albedoTex");
            p->RemoveTexture("normalTex");
            p->RemoveTexture("materialTex");
            if (baseTex)
                p->SetColor(1.0, 1.0, 1.0);
            piece.actor->SetTexture(baseTex);
            piece.mirror->SetTexture(baseTex);
        }
    }
}

void RenderEffects::applyEnvironment()
{
    const bool paramsChanged =
        m_envKey != m_settings.env ||
        (m_settings.env != 2 && m_envRayTracing != m_settings.raytrace) ||
        (m_settings.env != 2 && (m_envSunAz != m_settings.sunAzimuth || m_envSunEl != m_settings.sunElevation ||
                                    m_envDome != m_settings.dome));

    if (paramsChanged || !m_envTexture)
    {
        m_envTexture = makeEnvironmentTexture(m_settings.env);
        m_envKey = m_settings.env;
        m_envSunAz = m_settings.sunAzimuth;
        m_envSunEl = m_settings.sunElevation;
        m_envDome = m_settings.dome;
        m_envRayTracing = m_settings.raytrace;
    }

    m_renderer->SetEnvironmentUp(0.0, 0.0, 1.0);
    m_renderer->SetEnvironmentRight(1.0, 0.0, 0.0);
    m_renderer->SetEnvironmentTexture(m_envTexture);
    m_renderer->SetUseImageBasedLighting(m_settings.ibl);

    m_skybox->SetTexture(m_envTexture);

    // The studio's environment image only lights and reflects; a dark backdrop is shown instead.
    const bool studio = m_settings.env == 1;
    m_skybox->SetVisibility(m_settings.sky && !studio && !m_settings.raytrace);

    if (m_settings.sky && !studio)
    {
        m_renderer->SetGradientBackground(false);
    }
    else if (studio)
    {
        m_renderer->SetGradientBackground(true);
        m_renderer->SetBackground(0.035, 0.037, 0.042);  // bottom
        m_renderer->SetBackground2(0.012, 0.013, 0.016); // top
    }
    else
    {
        m_renderer->SetGradientBackground(true);
        m_renderer->SetBackground(0.88, 0.90, 0.93);   // bottom
        m_renderer->SetBackground2(0.55, 0.66, 0.82);  // top
    }
}

void RenderEffects::applyFloor()
{
    const bool show = m_settings.floor;
    m_floorActor->SetVisibility(show);

    // Plain painted / epoxy studio floor (linear albedo): white ~80 %, black ~3 %.
    const double albedo = m_settings.floorColor == 1 ? 0.03 : 0.80;
    vtkProperty* p = m_floorActor->GetProperty();
    if (m_settings.pbr)
    {
        p->SetInterpolationToPBR();
        p->SetColor(albedo, albedo, albedo);
        p->SetMetallic(0.0);
        p->SetRoughness(0.22);
        p->SetCoatStrength(m_settings.coat ? 0.8 : 0.0);
        p->SetCoatRoughness(0.04);
        p->SetCoatColor(1.0, 1.0, 1.0);
        p->SetSpecular(0.0);
    }
    else
    {
        p->SetInterpolationToPhong();
        p->SetColor(toSrgb(albedo), toSrgb(albedo), toSrgb(albedo));
        p->SetAmbient(0.25);
        p->SetDiffuse(0.8);
        p->SetSpecular(0.3);
        p->SetSpecularPower(30.0);
    }
    // With ray tracing the reflections and shadows are real: drop the raster fakes.
    const bool fakeReflection = m_settings.reflection && show && !m_settings.raytrace;
    p->SetOpacity(fakeReflection ? 0.82 : 1.0);

    for (Piece& piece : m_pieces)
        piece.mirror->SetVisibility(fakeReflection);
}

void RenderEffects::applyLighting()
{
    const double cx = 0.5 * (m_bounds[0] + m_bounds[1]);
    const double cy = 0.5 * (m_bounds[2] + m_bounds[3]);
    const double cz = 0.5 * (m_bounds[4] + m_bounds[5]);

    const double az = m_settings.sunAzimuth * kDeg;
    const double el = m_settings.sunElevation * kDeg;
    const double dist = m_extent * 5.0;

    m_sun->SetFocalPoint(cx, cy, cz);
    m_sun->SetPosition(cx + dist * std::cos(el) * std::cos(az),
                       cy + dist * std::cos(el) * std::sin(az),
                       cz + dist * std::sin(el));
    m_sun->SetConeAngle(m_settings.raytrace ? 180.0 : 30.0);   // spot cone for raster, point/sphere light for RT
#ifdef RABIT_HAS_OSPRAY
    vtkOSPRayLightNode::SetRadius(m_extent * 0.25, m_sun);       // area light -> soft shadows
    vtkOSPRayLightNode::SetLightScale(1.0);
#endif
    // PBR lights are in physical-ish units; Phong needs a much weaker light to avoid washing out.
    // No separate sun when the environment already lights the scene: path tracing (the sun is in
    // the HDR image) and the indoor studio (its own lamps only).
    showLight(m_sun, !(m_settings.ibl && (m_settings.raytrace || m_settings.env == 1)));
    m_sun->SetIntensity(m_settings.raytrace ? 30.0 : (m_settings.pbr ? (m_settings.ibl ? 2.5 : 3.5) : 0.8));
}

void RenderEffects::buildShadow()
{
    const bool show = m_settings.shadows && m_settings.floor && !m_settings.raytrace && m_mesh && m_mesh->GetNumberOfCells() > 0;
    m_shadowActor->SetVisibility(show);
    if (!show)
        return;

    // Skip the work when nothing relevant changed.
    if (m_shadowTexture && m_shadowAz == m_settings.sunAzimuth && m_shadowEl == m_settings.sunElevation && m_shadowEnv == m_settings.env &&
        m_shadowCells == m_mesh->GetNumberOfCells() && m_shadowMTime == m_mesh->GetMTime())
        return;
    m_shadowAz = m_settings.sunAzimuth;
    m_shadowEl = m_settings.sunElevation;
    m_shadowEnv = m_settings.env;
    m_shadowCells = m_mesh->GetNumberOfCells();
    m_shadowMTime = m_mesh->GetMTime();

    const int N = 1024;
    const double cx = 0.5 * (m_bounds[0] + m_bounds[1]);
    const double cy = 0.5 * (m_bounds[2] + m_bounds[3]);
    const double half = m_extent * 2.0;
    const double x0 = cx - half;
    const double y0 = cy - half;
    const double pxPerUnit = N / (2.0 * half);
    const double z0 = m_bounds[4];

    // Unit vector pointing to the sun (elevation clamped so the shadow stays finite).
    const double az = m_settings.sunAzimuth * kDeg;
    // in the studio (no sun) the shadow falls straight down
    const double el = (m_settings.env == 1 ? 90.0 : std::max(m_settings.sunElevation, 10.0)) * kDeg;
    const double L[3] = {std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)};

    std::vector<float> sunMask(static_cast<size_t>(N) * N, 0.0f);
    std::vector<float> aoMask(static_cast<size_t>(N) * N, 0.0f);

    auto rasterize = [&](std::vector<float>& mask, const double a[2], const double b[2], const double c[2], float weight)
    {
        const double ax = (a[0] - x0) * pxPerUnit, ay = (a[1] - y0) * pxPerUnit;
        const double bx = (b[0] - x0) * pxPerUnit, by = (b[1] - y0) * pxPerUnit;
        const double cxp = (c[0] - x0) * pxPerUnit, cyp = (c[1] - y0) * pxPerUnit;

        const int minX = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cxp}))));
        const int maxX = std::min(N - 1, static_cast<int>(std::ceil(std::max({ax, bx, cxp}))));
        const int minY = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cyp}))));
        const int maxY = std::min(N - 1, static_cast<int>(std::ceil(std::max({ay, by, cyp}))));
        if (minX > maxX || minY > maxY)
            return;

        const double det = (by - cyp) * (ax - cxp) + (cxp - bx) * (ay - cyp);
        if (std::fabs(det) < 1e-12)
            return;

        for (int y = minY; y <= maxY; ++y)
        {
            for (int x = minX; x <= maxX; ++x)
            {
                const double px = x + 0.5, py = y + 0.5;
                const double l1 = ((by - cyp) * (px - cxp) + (cxp - bx) * (py - cyp)) / det;
                const double l2 = ((cyp - ay) * (px - cxp) + (ax - cxp) * (py - cyp)) / det;
                const double l3 = 1.0 - l1 - l2;
                const double eps = -0.5 / std::max(1.0, std::sqrt(std::fabs(det)));
                if (l1 >= eps && l2 >= eps && l3 >= eps)
                {
                    float& m = mask[static_cast<size_t>(y) * N + x];
                    m = std::max(m, weight);
                }
            }
        }
    };

    vtkNew<vtkIdList> ids;
    const double contactHeight = 0.10 * m_extent;
    for (vtkIdType cid = 0; cid < m_mesh->GetNumberOfCells(); ++cid)
    {
        m_mesh->GetCellPoints(cid, ids);
        if (ids->GetNumberOfIds() != 3)
            continue;

        double p[3][3];
        double minH = 1e30;
        for (int i = 0; i < 3; ++i)
        {
            m_mesh->GetPoint(ids->GetId(i), p[i]);
            minH = std::min(minH, p[i][2] - z0);
        }

        double s[3][2];   // projected along the sun direction onto the floor
        double d[3][2];   // projected straight down
        for (int i = 0; i < 3; ++i)
        {
            const double t = (p[i][2] - z0) / L[2];
            s[i][0] = p[i][0] - t * L[0];
            s[i][1] = p[i][1] - t * L[1];
            d[i][0] = p[i][0];
            d[i][1] = p[i][1];
        }
        rasterize(sunMask, s[0], s[1], s[2], 1.0f);
        rasterize(aoMask, d[0], d[1], d[2], static_cast<float>(std::exp(-std::max(0.0, minH) / contactHeight)));
    }

    auto boxBlur = [N](std::vector<float>& img, int radius)
    {
        if (radius < 1)
            return;
        std::vector<float> tmp(img.size());
        const float norm = 1.0f / (2 * radius + 1);
        for (int pass = 0; pass < 2; ++pass)   // horizontal then vertical
        {
            for (int a = 0; a < N; ++a)
            {
                float sum = 0.0f;
                for (int k = -radius; k <= radius; ++k)
                {
                    const int idx = std::min(N - 1, std::max(0, k));
                    sum += pass == 0 ? img[static_cast<size_t>(a) * N + idx] : img[static_cast<size_t>(idx) * N + a];
                }
                for (int b = 0; b < N; ++b)
                {
                    const size_t dst = pass == 0 ? static_cast<size_t>(a) * N + b : static_cast<size_t>(b) * N + a;
                    tmp[dst] = sum * norm;
                    const int addIdx = std::min(N - 1, b + radius + 1);
                    const int subIdx = std::max(0, b - radius);
                    const size_t addPos = pass == 0 ? static_cast<size_t>(a) * N + addIdx : static_cast<size_t>(addIdx) * N + a;
                    const size_t subPos = pass == 0 ? static_cast<size_t>(a) * N + subIdx : static_cast<size_t>(subIdx) * N + a;
                    sum += img[addPos] - img[subPos];
                }
            }
            img.swap(tmp);
        }
    };
    auto blur = [&](std::vector<float>& img, double worldRadius)
    {
        const int r = std::max(1, static_cast<int>(worldRadius * pxPerUnit));
        for (int i = 0; i < 3; ++i)   // three box passes ~ gaussian
            boxBlur(img, std::max(1, r / 2));
    };
    blur(sunMask, m_extent * 0.012);
    blur(aoMask, m_extent * 0.045);

    vtkNew<vtkUnsignedCharArray> rgba;
    rgba->SetNumberOfComponents(4);
    rgba->SetNumberOfTuples(static_cast<vtkIdType>(N) * N);
    for (int i = 0; i < N * N; ++i)
    {
        const double sunA = std::min(1.0, static_cast<double>(sunMask[i])) * 0.55;
        const double aoA = std::min(1.0, static_cast<double>(aoMask[i]) * 1.4) * 0.5;
        const double alpha = 1.0 - (1.0 - sunA) * (1.0 - aoA);
        rgba->SetTuple4(i, 0, 0, 0, static_cast<unsigned char>(std::min(1.0, alpha) * 255.0));
    }

    vtkNew<vtkImageData> image;
    image->SetDimensions(N, N, 1);
    image->GetPointData()->SetScalars(rgba);

    m_shadowTexture = vtkSmartPointer<vtkTexture>::New();
    m_shadowTexture->SetInputData(image);
    m_shadowTexture->SetColorModeToDirectScalars();
    m_shadowTexture->InterpolateOn();
    m_shadowTexture->RepeatOff();
    m_shadowTexture->EdgeClampOn();
    m_shadowActor->SetTexture(m_shadowTexture);

    // Quad that carries the shadow, just above the floor.
    const double z = z0 - m_extent * 0.0007;
    vtkNew<vtkPoints> points;
    vtkNew<vtkFloatArray> tcoords;
    tcoords->SetNumberOfComponents(2);
    tcoords->SetName("TCoords");
    const double xs[4] = {x0, x0 + 2 * half, x0 + 2 * half, x0};
    const double ys[4] = {y0, y0, y0 + 2 * half, y0 + 2 * half};
    const double us[4] = {0, 1, 1, 0};
    const double vs[4] = {0, 0, 1, 1};
    for (int i = 0; i < 4; ++i)
    {
        points->InsertNextPoint(xs[i], ys[i], z);
        tcoords->InsertNextTuple2(us[i], vs[i]);
    }
    vtkNew<vtkCellArray> polys;
    const vtkIdType quad[4] = {0, 1, 2, 3};
    polys->InsertNextCell(4, quad);

    vtkNew<vtkPolyData> poly;
    poly->SetPoints(points);
    poly->SetPolys(polys);
    poly->GetPointData()->SetTCoords(tcoords);
    m_shadowMapper->SetInputData(poly);
}

void RenderEffects::buildStudioLights()
{
    // Corner soft boxes. Built directly in world space: each quad faces a point on the car.
    m_softboxes.clear();
    m_softboxLights.clear();
    {
        for (int i = 0; i < 4; ++i)   // front-left, front-right, rear-left, rear-right
        {
            {
                // corners and normal are filled in by placeSoftboxes()
                vtkNew<vtkPoints> pts;
                pts->SetNumberOfPoints(4);
                for (int k = 0; k < 4; ++k)
                    pts->SetPoint(k, 0.0, 0.0, 0.0);
                vtkNew<vtkFloatArray> nrm;
                nrm->SetNumberOfComponents(3);
                nrm->SetName("Normals");
                for (int k = 0; k < 4; ++k)
                    nrm->InsertNextTuple3(0.0, 0.0, -1.0);
                vtkNew<vtkCellArray> tris;   // 2 triangles: few emitters for the path tracer
                const vtkIdType t1[3] = {0, 1, 2};
                const vtkIdType t2[3] = {0, 2, 3};
                tris->InsertNextCell(3, t1);
                tris->InsertNextCell(3, t2);
                vtkNew<vtkPolyData> quad;
                quad->SetPoints(pts);
                quad->SetPolys(tris);
                quad->GetPointData()->SetNormals(nrm);

                vtkNew<vtkPolyDataMapper> mapper;
                mapper->SetInputData(quad);
                auto box = vtkSmartPointer<vtkActor>::New();
                box->SetMapper(mapper);
                box->PickableOff();
                vtkProperty* p = box->GetProperty();
                p->SetInterpolationToPBR();
                p->SetColor(1.0, 0.98, 0.95);
                p->SetDiffuse(1.0);
                p->SetEmissiveTexture(m_whiteTexture);
                p->SetEmissiveFactor(4.0, 3.9, 3.8);
                m_softboxes.push_back(box);

                // the rasterizer cannot light with geometry: a spot light per soft box
                auto light = vtkSmartPointer<vtkLight>::New();
                light->SetLightTypeToSceneLight();
                light->SetPositional(true);
                light->SetConeAngle(55.0);
                light->SetColor(1.0, 0.98, 0.95);
                light->SetIntensity(0.6);
                m_softboxLights.push_back(light);
            }
        }
    }

    // Ceiling lamp bars: one downward-facing quad each (2 emissive triangles keep the path
    // tracer's light sampling cheap), running along the car, evenly spaced across it.
    m_lampBars.clear();
    m_lampLights.clear();
    {
        const double cx = 0.5 * (m_bounds[0] + m_bounds[1]);
        const double cy = 0.5 * (m_bounds[2] + m_bounds[3]);
        for (int i = 0; i < kLampCount; ++i)
        {
            const double x = cx + (i - 0.5 * (kLampCount - 1)) * kLampSpacing * m_extent;
            const double hx = 0.5 * kLampWidth * m_extent;
            const double hy = 0.5 * kLampLength * m_extent;
            vtkNew<vtkPoints> pts;
            pts->InsertNextPoint(x - hx, cy - hy, 0.0);
            pts->InsertNextPoint(x - hx, cy + hy, 0.0);
            pts->InsertNextPoint(x + hx, cy + hy, 0.0);
            pts->InsertNextPoint(x + hx, cy - hy, 0.0);
            vtkNew<vtkFloatArray> nrm;
            nrm->SetNumberOfComponents(3);
            nrm->SetName("Normals");
            for (int k = 0; k < 4; ++k)
                nrm->InsertNextTuple3(0.0, 0.0, -1.0);
            vtkNew<vtkCellArray> tris;
            const vtkIdType t1[3] = {0, 1, 2};
            const vtkIdType t2[3] = {0, 2, 3};
            tris->InsertNextCell(3, t1);
            tris->InsertNextCell(3, t2);
            vtkNew<vtkPolyData> quad;
            quad->SetPoints(pts);
            quad->SetPolys(tris);
            quad->GetPointData()->SetNormals(nrm);

            vtkNew<vtkPolyDataMapper> mapper;
            mapper->SetInputData(quad);
            auto bar = vtkSmartPointer<vtkActor>::New();
            bar->SetMapper(mapper);
            bar->PickableOff();
            vtkProperty* p = bar->GetProperty();
            p->SetInterpolationToPBR();
            p->SetColor(1.0, 0.97, 0.93);
            p->SetDiffuse(1.0);
            p->SetEmissiveTexture(m_whiteTexture);
            p->SetEmissiveFactor(4.0, 3.9, 3.75);
            p->SetBackfaceCulling(true);
            m_lampBars.push_back(bar);

            auto light = vtkSmartPointer<vtkLight>::New();   // raster stand-in
            light->SetLightTypeToSceneLight();
            light->SetPositional(true);
            light->SetConeAngle(180.0);
            light->SetColor(1.0, 0.97, 0.93);
            light->SetPosition(x, cy, 1.0);
            light->SetFocalPoint(x, cy, 0.0);
            m_lampLights.push_back(light);
        }
    }

    m_softboxPlaced = false;   // new actors: place them
    m_lampPlaced = -1.0;
    placeSoftboxes();
    placeLamps();
}

void RenderEffects::placeLamps()
{
    const double zFloor = m_bounds[4];
    const double z = zFloor + m_settings.lampHeight * m_extent;
    if (m_lampPlaced == z)   // touching the actors would restart the path tracer
        return;
    m_lampPlaced = z;
    for (auto& bar : m_lampBars)
        bar->SetPosition(0.0, 0.0, z);
    for (auto& light : m_lampLights)
    {
        double p[3];
        light->GetPosition(p);
        light->SetPosition(p[0], p[1], z - 0.05 * m_extent);
        light->SetFocalPoint(p[0], p[1], zFloor);
    }
}

void RenderEffects::placeSoftboxes()
{
    if (m_softboxes.size() != 4)
        return;

    const double e = m_extent;
    const double cx = 0.5 * (m_bounds[0] + m_bounds[1]);
    const double cy = 0.5 * (m_bounds[2] + m_bounds[3]);
    const double zFloor = m_bounds[4];

    // only rebuild when something changed: a modified actor restarts the path tracer
    const double placement[6] = {cx, cy, zFloor, m_settings.softboxDistance, m_settings.softboxAngle, m_settings.softboxHeight};
    if (m_softboxPlaced && std::equal(placement, placement + 6, m_softboxPlacement))
        return;
    std::copy(placement, placement + 6, m_softboxPlacement);
    m_softboxPlaced = true;

    const double a = m_settings.softboxAngle * kDeg;
    int i = 0;
    for (int side = -1; side <= 1; side += 2)       // left / right (x)
    {
        for (int end = -1; end <= 1; end += 2, ++i) // front / rear (y = length)
        {
            const double pos[3] = {cx + side * m_settings.softboxDistance * e * std::sin(a),
                                   cy + end * m_settings.softboxDistance * e * std::cos(a),
                                   zFloor + m_settings.softboxHeight * e};
            // aim at the body, a bit towards this end of the car
            const double target[3] = {cx, cy + end * 0.18 * e, zFloor + 0.12 * e};

            double n[3] = {target[0] - pos[0], target[1] - pos[1], target[2] - pos[2]};
            vtkMath::Normalize(n);
            double up[3] = {0.0, 0.0, 1.0};
            if (std::fabs(n[2]) > 0.999)   // straight down: any horizontal "up" will do
                up[0] = 1.0, up[2] = 0.0;
            double right[3], vert[3];
            vtkMath::Cross(up, n, right);
            vtkMath::Normalize(right);
            vtkMath::Cross(n, right, vert);

            const double hw = 0.5 * kSoftboxWidth * e;
            const double hh = 0.5 * kSoftboxTall * e;
            auto* quad = vtkPolyData::SafeDownCast(m_softboxes[i]->GetMapper()->GetInput());
            if (!quad)
                continue;
            vtkPoints* pts = quad->GetPoints();
            const double corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            for (int k = 0; k < 4; ++k)
                pts->SetPoint(k, pos[0] + corners[k][0] * hw * right[0] + corners[k][1] * hh * vert[0],
                                 pos[1] + corners[k][0] * hw * right[1] + corners[k][1] * hh * vert[1],
                                 pos[2] + corners[k][0] * hw * right[2] + corners[k][1] * hh * vert[2]);
            pts->Modified();
            vtkDataArray* nrm = quad->GetPointData()->GetNormals();
            for (int k = 0; k < 4; ++k)
                nrm->SetTuple3(k, n[0], n[1], n[2]);
            nrm->Modified();
            quad->Modified();
            m_softboxes[i]->Modified();

            m_softboxLights[i]->SetPosition(pos[0], pos[1], pos[2]);
            m_softboxLights[i]->SetFocalPoint(target[0], target[1], target[2]);
        }
    }
}

void RenderEffects::showLight(vtkLight* light, bool on)
{
    const bool present = m_renderer->GetLights()->IsItemPresent(light) != 0;
    if (on && !present)
        m_renderer->AddLight(light);
    else if (!on && present)
        m_renderer->RemoveLight(light);
}

void RenderEffects::applyStudioLights()
{
    const bool boxes = m_settings.env == 1 && m_settings.softboxes;
    const double power = m_settings.softboxPower;
    for (auto& box : m_softboxes)
    {
        box->SetVisibility(boxes);
        box->GetProperty()->SetEmissiveFactor(4.0 * power, 3.9 * power, 3.8 * power);
        // Like editor lights, a soft box seen from behind does not block the rasterized view.
        // (The path tracer ignores culling: there the quad is a real object.)
        box->GetProperty()->SetBackfaceCulling(true);
#ifdef RABIT_HAS_OSPRAY
        // luminous geometry: in the path tracer the quads are the actual light sources
        vtkOSPRayActorNode::SetLuminosity(m_settings.raytrace ? kSoftboxRadiance * power : 0.0, box->GetProperty());
        box->GetProperty()->Modified();
#endif
    }
    for (auto& light : m_softboxLights)
    {
        light->SetIntensity(1.8 * power);
        showLight(light, boxes && !m_settings.raytrace && power > 0.0);
    }

    placeSoftboxes();

    const bool studio = m_settings.env == 1;
    const double lp = m_settings.lampPower;
    for (auto& bar : m_lampBars)
    {
        bar->SetVisibility(studio && lp > 0.0);
        bar->GetProperty()->SetEmissiveFactor(4.0 * lp, 3.9 * lp, 3.75 * lp);
#ifdef RABIT_HAS_OSPRAY
        vtkOSPRayActorNode::SetLuminosity(m_settings.raytrace ? kLampRadiance * lp : 0.0, bar->GetProperty());
        bar->GetProperty()->Modified();
#endif
    }
    for (auto& light : m_lampLights)
    {
        light->SetIntensity(0.4 * lp);
        showLight(light, studio && !m_settings.raytrace && lp > 0.0);
    }
    placeLamps();
}

void RenderEffects::applyPasses()
{
    vtkSmartPointer<vtkRenderPass> top = m_steps;

#ifdef RABIT_HAS_OSPRAY
    if (m_settings.raytrace)
    {
        if (!m_osprayPass)
            m_osprayPass = vtkSmartPointer<vtkOSPRayPass>::New();

        vtkOSPRayRendererNode::SetRendererType("pathtracer", m_renderer);
        vtkOSPRayRendererNode::SetSamplesPerPixel(1, m_renderer);   // one sample per Render(); the viewer accumulates
        vtkOSPRayRendererNode::SetMaxFrames(1, m_renderer);
        // In the dark studio light rarely escapes, so paths would run to the depth limit;
        // 8 bounces still cover paint -> glass -> floor reflections. Russian roulette from the
        // 3rd bounce ends the dim paths early.
        vtkOSPRayRendererNode::SetMaxDepth(12, m_renderer);
        vtkOSPRayRendererNode::SetRouletteDepth(5, m_renderer);

        // OIDN runs once the accumulation is complete (it is slow, so not on every frame).
        vtkOSPRayRendererNode::SetEnableDenoiser(m_settings.denoise ? 1 : 0, m_renderer);
        vtkOSPRayRendererNode::SetDenoiserThreshold(std::max(1, m_settings.rtFrames - 8), m_renderer);

        const bool showEnv = m_settings.sky && m_settings.env != 1;   // studio: backdrop on screen, env as light
        vtkOSPRayRendererNode::SetBackgroundMode(
            showEnv ? vtkOSPRayRendererNode::Environment : vtkOSPRayRendererNode::Both, m_renderer);

        // Real depth of field comes from the camera aperture.
        m_renderer->GetActiveCamera()->SetFocalDisk(m_settings.dof ? m_extent * 0.004 : 0.0);

        top = m_osprayPass;
        if (m_settings.tone)
        {
            m_tonePass->SetExposure(static_cast<float>(m_settings.exposure * 1.0));   // the path tracer output is darker than the raster IBL
            m_tonePass->SetDelegatePass(top);
            top = m_tonePass;
        }
        if (m_settings.post)
        {
            m_postPass->SetStrength(static_cast<float>(m_settings.postStrength));
            m_postPass->SetContrast(static_cast<float>(m_settings.postContrast));
            m_postPass->SetDelegatePass(top);
            top = m_postPass;
        }
        m_renderer->SetPass(top);
        m_renderer->SetUseFXAA(false);
        return;
    }
#endif

    if (m_settings.ssao)
    {
        m_ssaoPass->SetRadius(m_extent * 0.06);
        m_ssaoPass->SetBias(m_extent * 0.002);
        m_ssaoPass->SetDelegatePass(top);
        top = m_ssaoPass;
    }

    vtkCamera* cam = m_renderer->GetActiveCamera();
    if (m_settings.dof)
    {
        cam->SetFocalDisk(m_extent * 0.12);   // aperture grows with the model size; focus = viewport centre
        m_dofPass->SetDelegatePass(top);
        top = m_dofPass;
    }
    else
    {
        cam->SetFocalDisk(1.0);
    }

    if (m_settings.tone)
    {
        m_tonePass->SetExposure(static_cast<float>(m_settings.exposure));
        m_tonePass->SetDelegatePass(top);
        top = m_tonePass;
    }

    // FXAA works on the final, tone mapped colours (before the film grain is added)
    if (m_settings.fxaa)
    {
        if (!m_fxaaPass)
            m_fxaaPass = vtkSmartPointer<vtkOpenGLFXAAPass>::New();
        m_fxaaPass->SetDelegatePass(top);
        top = m_fxaaPass;
    }

    if (m_settings.post)
    {
        m_postPass->SetStrength(static_cast<float>(m_settings.postStrength));
        m_postPass->SetContrast(static_cast<float>(m_settings.postContrast));
        m_postPass->SetDelegatePass(top);
        top = m_postPass;
    }

    m_renderer->SetPass(top);
    m_renderer->SetUseFXAA(false);
}
