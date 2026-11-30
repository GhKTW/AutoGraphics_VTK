#pragma once

#include "render/MaterialInfo.h"
#include "render/RenderSettings.h"

#include <QHash>
#include <QString>
#include <QVector>

#include <vector>

#include <vtkSmartPointer.h>

class vtkActor;
class vtkDepthOfFieldPass;
class PostFxPass;
class vtkLight;
class vtkOSPRayPass;
class vtkPolyData;
class vtkPolyDataMapper;
class vtkRenderPass;
class vtkRenderStepsPass;
class vtkRenderWindow;
class vtkRenderer;
class vtkSSAOPass;
class vtkSkybox;
class vtkTexture;
class vtkToneMappingPass;
class vtkOpenGLFXAAPass;

// The lit view: swaps the plain preview for a realistic scene made from VTK's PBR shading,
// image based lighting, skybox, SSAO, tone mapping, FXAA and depth of field, plus a projected
// soft shadow and a mirrored floor reflection, or the OSPRay path tracer.
class RenderEffects
{
public:
    RenderEffects(vtkRenderer* renderer, vtkRenderWindow* window);
    ~RenderEffects();

    bool enabled() const { return m_enabled; }

    // True when VTK was built with the OSPRay ray tracing module.
    static bool rayTracingAvailable();
    void setEnabled(bool on);

    // The currently visible mesh (cell arrays "MatId" / "PartId" are used when present),
    // the material table of the file and the bounds that the floor is placed under.
    void setScene(vtkPolyData* visibleMesh, const QVector<MaterialInfo>& materials, const double bounds[6]);

    void setSettings(const RenderSettings& settings);
    const RenderSettings& settings() const { return m_settings; }

    // Loads an equirectangular .hdr environment. Selects env preset 2 on success.
    bool loadHdr(const QString& path, QString& errorMessage);

private:
    struct Piece
    {
        vtkSmartPointer<vtkPolyDataMapper> mapper;
        vtkSmartPointer<vtkActor> actor;
        vtkSmartPointer<vtkActor> mirror;
        int materialIndex = -1;
    };

    void ensureObjects();
    void install();
    void teardown();

    void rebuildPieces();
    void buildFloor();
    void buildShadow();
    void buildStudioLights();
    void applyStudioLights();
    void placeSoftboxes();
    void placeLamps();
    // Adds or removes a light. A switched-off vtkLight is still handed to OSPRay (with zero
    // colour) and costs a shadow ray per bounce, so unused lights must leave the renderer.
    void showLight(vtkLight* light, bool on);
    void applyAll();
    void applyMaterials();
    void applyEnvironment();
    void applyFloor();
    void applyLighting();
    void applyPasses();

    const MaterialInfo& materialFor(int index) const;
    vtkSmartPointer<vtkTexture> makeEnvironmentTexture(int env);
    vtkSmartPointer<vtkTexture> textureFor(const QString& key, const QString& path, bool srgb, double orm);

private:
    vtkRenderer* m_renderer = nullptr;
    vtkRenderWindow* m_window = nullptr;

    bool m_enabled = false;
    bool m_objectsReady = false;
    RenderSettings m_settings;

    vtkSmartPointer<vtkPolyData> m_mesh;
    QVector<MaterialInfo> m_materials;
    MaterialInfo m_defaultMaterial;
    double m_bounds[6] = {-1, 1, -1, 1, 0, 1};
    double m_extent = 1.0;

    std::vector<Piece> m_pieces;
    QHash<QString, vtkSmartPointer<vtkTexture>> m_textureCache;

    vtkSmartPointer<vtkActor> m_floorActor;
    vtkSmartPointer<vtkPolyDataMapper> m_floorMapper;
    vtkSmartPointer<vtkActor> m_shadowActor;
    vtkSmartPointer<vtkPolyDataMapper> m_shadowMapper;
    vtkSmartPointer<vtkTexture> m_shadowTexture;
    double m_shadowAz = -1000.0;
    double m_shadowEl = -1000.0;
    int m_shadowEnv = -1;
    vtkIdType m_shadowCells = -1;
    unsigned long m_shadowMTime = 0;
    vtkSmartPointer<vtkSkybox> m_skybox;
    vtkSmartPointer<vtkLight> m_sun;

    vtkSmartPointer<vtkTexture> m_envTexture;
    vtkSmartPointer<vtkTexture> m_hdrTexture;
    int m_envKey = -1;
    bool m_envRayTracing = false;
    double m_envSunAz = 0.0;
    double m_envSunEl = 0.0;

    // Studio ceiling lamp bars (emissive quads; point lights stand in for the rasterizer).
    std::vector<vtkSmartPointer<vtkActor>> m_lampBars;
    std::vector<vtkSmartPointer<vtkLight>> m_lampLights;
    double m_lampPlaced = -1.0;   // height the bars were placed at
    double m_envDome = 1.0;

    // Studio corner soft boxes.
    std::vector<vtkSmartPointer<vtkActor>> m_softboxes;     // emissive quads
    std::vector<vtkSmartPointer<vtkLight>> m_softboxLights; // raster lighting only
    double m_softboxPlacement[6] = {0, 0, 0, 0, 0, 0};
    bool m_softboxPlaced = false;

    // render passes
    vtkSmartPointer<vtkRenderStepsPass> m_steps;
    vtkSmartPointer<vtkSSAOPass> m_ssaoPass;
    vtkSmartPointer<vtkDepthOfFieldPass> m_dofPass;
    vtkSmartPointer<vtkToneMappingPass> m_tonePass;
    vtkSmartPointer<PostFxPass> m_postPass;
    vtkSmartPointer<vtkOpenGLFXAAPass> m_fxaaPass;   // the renderer's own FXAA is skipped when render passes are set
    vtkSmartPointer<vtkOSPRayPass> m_osprayPass;
    vtkSmartPointer<vtkTexture> m_whiteTexture;   // switches on the emissive channel for lamps

    // renderer state to restore when render mode ends
    double m_savedBackground[3] = {0, 0, 0};
    bool m_savedGradient = false;
    std::vector<vtkSmartPointer<vtkLight>> m_savedLights;   // e.g. the preview's headlight
    bool m_savedAutoLight = true;
};
