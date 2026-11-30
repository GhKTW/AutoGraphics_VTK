#pragma once

#include "render/MaterialInfo.h"
#include "render/RenderSettings.h"

#include <QElapsedTimer>
#include <QPoint>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <memory>
#include <vector>

#include <vtkAlgorithm.h>

#include <vtkSmartPointer.h>

#include <vtkCleanPolyData.h>
#include <vtkNew.h>
#include <vtkPolyDataNormals.h>

class BrushSelector;
class RenderEffects;
class QVTKOpenGLNativeWidget;
class vtkActor;
class vtkCellPicker;
class vtkGenericOpenGLRenderWindow;
class vtkLookupTable;
class vtkPolyData;
class vtkPolyDataMapper;
class vtkRegularPolygonSource;
class vtkRenderer;

class VtkViewerWidget : public QWidget
{
    Q_OBJECT

public:
    explicit VtkViewerWidget(QWidget* parent = nullptr);
    ~VtkViewerWidget() override;

    enum class ColorMode
    {
        Gray,       // single colour
        ByPart,     // a distinct colour per part
        Material    // material diffuse colours from the file (FBX)
    };

    // partNames: optional names for the "PartId" cell array already present in the
    // mesh (FBX). Without names, parts are the connected components of the mesh.
    // materials: optional material table (cell array "MatId" indexes into it), used by render mode.
    bool loadMesh(vtkAlgorithm* pipeline,
                  const QStringList& partNames = QStringList(),
                  const QVector<MaterialInfo>& materials = QVector<MaterialInfo>());

    void resetCamera();
    // Puts the camera on a sphere around the model: azimuth around +Z, elevation above the floor.
    void setCameraAngles(double azimuthDeg, double elevationDeg, double zoom = 1.0);
    void setWireframeMode();
    void setSurfaceMode();
    void setSurfaceWithEdgesMode();

    void setBrushMode(bool enabled);
    void setBrushRadiusPixels(double radiusPixels);
    void clearBrushSelection();
    void deleteBrushSelection();

    // Parts: connected components of the loaded mesh.
    int partCount() const { return static_cast<int>(m_partCellCounts.size()); }
    long long partTriangleCount(int part) const;
    QString partName(int part) const;
    bool hasMaterialColors() const;
    bool isPartVisible(int part) const;
    void setPartVisible(int part, bool visible);
    void setAllPartsVisible(bool visible);
    void isolatePart(int part);
    void highlightPart(int part);
    void setColorMode(ColorMode mode);

    // Camera: when disabled the view is locked (no orbit / zoom / fly). Clicking
    // a part to select it still works.
    void setNavigationEnabled(bool enabled);
    bool navigationEnabled() const { return m_navEnabled; }

    // Render mode: PBR materials, environment lighting, sky, studio floor, shadows,
    // SSAO, tone mapping ... see RenderSettings. Independent of navigation.
    void setRenderMode(bool enabled);
    bool renderMode() const { return m_renderMode; }
    void setRenderSettings(const RenderSettings& settings);
    const RenderSettings& renderSettings() const { return m_renderSettings; }
    bool loadEnvironmentHdr(const QString& path, QString& errorMessage);
    bool rayTracingAvailable() const;

    // Saves the current view as a PNG (scale > 1 renders in tiles).
    bool saveImage(const QString& path, int scale, QString& errorMessage);

    // Floor grid.
    void setFloorVisible(bool visible);
    bool floorVisible() const { return m_floorVisible; }

signals:
    void partsChanged();
    // Path tracer progress: frames accumulated so far / target (0, 0 when not ray tracing).
    void rayTracingProgress(int done, int total);
    void partPicked(int part);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Layer
    {
        vtkSmartPointer<vtkPolyDataMapper> mapper;
        vtkSmartPointer<vtkActor> actor;
    };

    void setupVtk();
    void requestRender();
    void initializeEditableMeshFromPipeline(vtkAlgorithm* pipeline, const QStringList& partNames);
    void rebuildEditableMesh();
    void refreshMainMesh();
    void refreshSelectionOverlay();
    void refreshPartHighlight();
    void applyColorMode();
    void rebuildPartLookupTable();
    void setBrushCursorVisible(bool visible);
    void ensureEffects();
    void restartRayTracing();
    bool litView() const;
    RenderSettings activeSettings() const;
    void updateView();
    void rtTick();
    void updateFloorLayerVisibility();

    void initLayer(Layer& layer);
    void buildFloor(const double bounds[6]);

    // Fly camera (hold right mouse button: look with mouse, move with WASD/QE).
    bool handleFlyEvent(QEvent* event);
    void startFly(const QPoint& pos);
    void stopFly();
    void lookAround(double dxPixels, double dyPixels);
    void flyTick();

    int pickPartAt(const QPoint& displayPos);

private:
    QVTKOpenGLNativeWidget* m_vtkWidget = nullptr;

    vtkSmartPointer<vtkGenericOpenGLRenderWindow> m_renderWindow;
    vtkSmartPointer<vtkRenderer> m_renderer;
    vtkSmartPointer<vtkPolyDataMapper> m_mapper;
    vtkSmartPointer<vtkActor> m_actor;

    vtkSmartPointer<vtkPolyDataMapper> m_selectionMapper;
    vtkSmartPointer<vtkActor> m_selectionActor;

    vtkSmartPointer<vtkRegularPolygonSource> m_brushCursorSource;
    vtkSmartPointer<vtkPolyDataMapper> m_brushCursorMapper;
    vtkSmartPointer<vtkActor> m_brushCursorActor;

    Layer m_highlight;
    Layer m_floor;
    Layer m_grid;
    Layer m_axisX;
    Layer m_axisY;

    vtkSmartPointer<vtkCellPicker> m_picker;
    vtkSmartPointer<vtkAlgorithm> m_pipeline;
    vtkSmartPointer<vtkLookupTable> m_partLut;

    // Full mesh as loaded (with "PartId" cell array). Edits are recorded as
    // per-cell flags so hidden parts can be restored.
    vtkSmartPointer<vtkPolyData> m_fullPolyData;
    std::vector<char> m_cellDeleted;
    std::vector<vtkIdType> m_partCellCounts;
    std::vector<char> m_partVisible;

    // Visible subset of the full mesh: this is what is displayed and brushed.
    vtkSmartPointer<vtkPolyData> m_editablePolyData;
    std::vector<vtkIdType> m_editableToFull;

    int m_highlightedPart = -1;
    bool m_meshOnlyView = false;   // wireframe / surface with edges
    ColorMode m_colorMode = ColorMode::Material;
    QStringList m_partNames;
    bool m_floorVisible = true;

    double m_fullBounds[6] = {-2.5, 2.5, -2.5, 2.5, 0.0, 1.5};
    double m_sceneSize = 5.0;

    std::unique_ptr<RenderEffects> m_effects;
    RenderSettings m_renderSettings;
    QVector<MaterialInfo> m_materials;
    bool m_renderMode = false;
    QTimer m_rtTimer;
    int m_rtFrames = 0;
    double m_rtCamera[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    bool m_navEnabled = true;

    BrushSelector* m_brush = nullptr;
    bool m_brushMode = false;
    bool m_leftButtonDown = false;

    QPoint m_pressPos;
    bool m_pressValid = false;

    bool m_flying = false;
    QPoint m_lastFlyPos;
    QSet<int> m_flyKeys;
    QTimer m_flyTimer;
    QElapsedTimer m_flyClock;
    double m_flySpeedScale = 1.0;
};
