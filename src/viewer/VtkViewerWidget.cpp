#include "viewer/VtkViewerWidget.h"

#include "brush/BrushSelector.h"
#include "mesh/MeshEditUtils.h"
#include "render/RenderEffects.h"

#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <QVTKOpenGLNativeWidget.h>

#include <algorithm>
#include <array>
#include <cmath>

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkCellPicker.h>
#include <vtkDataObject.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkIntArray.h>
#include <vtkLookupTable.h>
#include <vtkMath.h>
#include <vtkPNGWriter.h>
#include <vtkPlaneSource.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRegularPolygonSource.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkObjectFactory.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkWindowToImageFilter.h>

namespace
{
// Blender convention: Z is the world "up" axis. The fly camera keeps it fixed.
constexpr double kUp[3] = {0.0, 0.0, 1.0};

constexpr double kLookDegreesPerPixel = 0.2;
constexpr double kMaxPitchDegrees = 89.0;
constexpr double kBaseSpeedPerSecond = 0.6;   // in scene sizes per second
constexpr double kFastMultiplier = 4.0;       // while Shift is held

// The lit view hides the plain mesh actor, but picking (part click, brush) still runs against
// it: make it visible just for the duration of a pick. Nothing may render inside such a scope.
class PickScope
{
public:
    explicit PickScope(vtkActor* actor) : m_actor(actor), m_visible(actor->GetVisibility())
    {
        m_actor->SetVisibility(true);
    }
    ~PickScope() { m_actor->SetVisibility(m_visible); }

private:
    vtkActor* m_actor;
    int m_visible;
};

// Left-drag orbit that keeps the world up axis upright, like Blender's turntable: horizontal
// drags turn around the vertical axis through the focal point, vertical drags tilt (clamped
// short of the poles). The camera never rolls. Pan and zoom are the trackball defaults.
class TurntableStyle : public vtkInteractorStyleTrackballCamera
{
public:
    static TurntableStyle* New();
    vtkTypeMacro(TurntableStyle, vtkInteractorStyleTrackballCamera);

    void Rotate() override
    {
        if (!this->CurrentRenderer || !this->Interactor)
            return;

        vtkRenderWindowInteractor* rwi = this->Interactor;
        const int dx = rwi->GetEventPosition()[0] - rwi->GetLastEventPosition()[0];
        const int dy = rwi->GetEventPosition()[1] - rwi->GetLastEventPosition()[1];
        const int* size = this->CurrentRenderer->GetRenderWindow()->GetSize();

        // same speed as vtkInteractorStyleTrackballCamera (degrees per pixel)
        const double dAz = -20.0 / size[0] * dx * this->MotionFactor;
        const double dEl = -20.0 / size[1] * dy * this->MotionFactor;

        vtkCamera* cam = this->CurrentRenderer->GetActiveCamera();
        double pos[3], fp[3], v[3];
        cam->GetPosition(pos);
        cam->GetFocalPoint(fp);
        vtkMath::Subtract(pos, fp, v);
        const double r = vtkMath::Norm(v);
        if (r < 1e-12)
            return;

        const double maxEl = vtkMath::RadiansFromDegrees(kMaxPitchDegrees);
        const double az = std::atan2(v[1], v[0]) + vtkMath::RadiansFromDegrees(dAz);
        const double el = std::clamp(std::asin(std::clamp(v[2] / r, -1.0, 1.0)) + vtkMath::RadiansFromDegrees(dEl),
                                     -maxEl, maxEl);

        cam->SetPosition(fp[0] + r * std::cos(el) * std::cos(az),
                         fp[1] + r * std::cos(el) * std::sin(az),
                         fp[2] + r * std::sin(el));
        cam->SetViewUp(kUp[0], kUp[1], kUp[2]);

        if (this->AutoAdjustCameraClippingRange)
            this->CurrentRenderer->ResetCameraClippingRange();
        if (rwi->GetLightFollowCamera())
            this->CurrentRenderer->UpdateLightsGeometryToFollowCamera();
        rwi->Render();
    }

    // Ctrl + left drag would roll the camera around the view direction: not wanted.
    void Spin() override {}
};
vtkStandardNewMacro(TurntableStyle);

bool isCameraEvent(QEvent::Type type)
{
    switch (type)
    {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove:
    case QEvent::Wheel:
        return true;
    default:
        return false;
    }
}

bool isFlyKey(int key)
{
    switch (key)
    {
    case Qt::Key_W:
    case Qt::Key_A:
    case Qt::Key_S:
    case Qt::Key_D:
    case Qt::Key_Q:
    case Qt::Key_E:
        return true;
    default:
        return false;
    }
}

vtkSmartPointer<vtkPolyData> makeLines(const std::vector<std::array<double, 6>>& segments)
{
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    for (const auto& s : segments)
    {
        const vtkIdType a = points->InsertNextPoint(s[0], s[1], s[2]);
        const vtkIdType b = points->InsertNextPoint(s[3], s[4], s[5]);
        const vtkIdType ids[2] = {a, b};
        lines->InsertNextCell(2, ids);
    }
    auto poly = vtkSmartPointer<vtkPolyData>::New();
    poly->SetPoints(points);
    poly->SetLines(lines);
    return poly;
}
}

VtkViewerWidget::VtkViewerWidget(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_vtkWidget = new QVTKOpenGLNativeWidget(this);
    layout->addWidget(m_vtkWidget);

    m_brush = new BrushSelector();

    setupVtk();

    m_vtkWidget->installEventFilter(this);
    m_vtkWidget->setMouseTracking(true);
    m_vtkWidget->setFocusPolicy(Qt::StrongFocus);

    m_rtTimer.setInterval(15);
    connect(&m_rtTimer, &QTimer::timeout, this, &VtkViewerWidget::rtTick);

    m_flyTimer.setInterval(16);
    connect(&m_flyTimer, &QTimer::timeout, this, &VtkViewerWidget::flyTick);

    buildFloor(m_fullBounds);
    resetCamera();
}

VtkViewerWidget::~VtkViewerWidget()
{
    m_vtkWidget->makeCurrent();   // so the render passes can free their GL objects
    m_effects.reset();
    m_vtkWidget->doneCurrent();
    delete m_brush;
}

void VtkViewerWidget::requestRender()
{
    // Rendering before the GL widget is shown would run without a context.
    if (m_vtkWidget->isVisible())
        m_renderWindow->Render();
    else
        m_vtkWidget->update();
}

void VtkViewerWidget::initLayer(Layer& layer)
{
    layer.mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    layer.actor = vtkSmartPointer<vtkActor>::New();
    layer.actor->SetMapper(layer.mapper);
    layer.actor->PickableOff();
}

void VtkViewerWidget::setupVtk()
{
    m_renderWindow = vtkSmartPointer<vtkGenericOpenGLRenderWindow>::New();
    m_renderer = vtkSmartPointer<vtkRenderer>::New();

    m_mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    m_actor = vtkSmartPointer<vtkActor>::New();

    m_selectionMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    m_selectionActor = vtkSmartPointer<vtkActor>::New();

    m_brushCursorSource = vtkSmartPointer<vtkRegularPolygonSource>::New();
    m_brushCursorMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    m_brushCursorActor = vtkSmartPointer<vtkActor>::New();

    m_partLut = vtkSmartPointer<vtkLookupTable>::New();

    m_picker = vtkSmartPointer<vtkCellPicker>::New();
    m_picker->SetTolerance(0.0005);

    m_actor->SetMapper(m_mapper);
    m_actor->GetProperty()->SetInterpolationToPhong();
    m_actor->GetProperty()->SetEdgeColor(0.2, 0.2, 0.2);

    // The selection overlay is coplanar with the main mesh, so pull its depth
    // toward the camera to avoid z-fighting with the original surface.
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();
    m_selectionMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-2.0, -2.0);

    m_selectionActor->SetMapper(m_selectionMapper);
    m_selectionActor->GetProperty()->SetColor(1.0, 0.2, 0.2);
    m_selectionActor->GetProperty()->SetOpacity(0.6);
    m_selectionActor->GetProperty()->SetRepresentationToSurface();
    m_selectionActor->PickableOff();

    // Highlight of the part selected in the parts list (above the selection overlay).
    initLayer(m_highlight);
    m_highlight.mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-4.0, -4.0);
    m_highlight.mapper->ScalarVisibilityOff();
    m_highlight.actor->GetProperty()->SetColor(1.0, 0.6, 0.1);

    // Floor: filled plane + grid lines + coloured X (red) / Y (green) axes.
    initLayer(m_floor);
    m_floor.mapper->ScalarVisibilityOff();
    // Preview floor: an almost clear sheet, so the grid shows where the plane is without
    // hiding anything below it.
    m_floor.actor->GetProperty()->SetColor(0.27, 0.30, 0.35);
    m_floor.actor->GetProperty()->SetAmbient(0.6);
    m_floor.actor->GetProperty()->SetDiffuse(0.4);
    m_floor.actor->GetProperty()->SetSpecular(0.0);
    m_floor.actor->GetProperty()->SetOpacity(0.12);

    initLayer(m_grid);
    m_grid.actor->GetProperty()->SetColor(0.42, 0.46, 0.52);
    m_grid.actor->GetProperty()->SetLineWidth(1.0);
    m_grid.actor->GetProperty()->LightingOff();

    initLayer(m_axisX);
    m_axisX.actor->GetProperty()->SetColor(0.9, 0.2, 0.2);
    m_axisX.actor->GetProperty()->SetLineWidth(2.0);
    m_axisX.actor->GetProperty()->LightingOff();

    initLayer(m_axisY);
    m_axisY.actor->GetProperty()->SetColor(0.3, 0.8, 0.3);
    m_axisY.actor->GetProperty()->SetLineWidth(2.0);
    m_axisY.actor->GetProperty()->LightingOff();

    m_brushCursorSource->SetNumberOfSides(64);
    m_brushCursorSource->GeneratePolygonOff();

    m_brushCursorMapper->SetInputConnection(m_brushCursorSource->GetOutputPort());
    m_brushCursorActor->SetMapper(m_brushCursorMapper);
    m_brushCursorActor->GetProperty()->SetColor(1.0, 1.0, 0.1);
    m_brushCursorActor->GetProperty()->SetLineWidth(2.0);
    m_brushCursorActor->GetProperty()->LightingOff();
    m_brushCursorActor->PickableOff();
    m_brushCursorActor->SetVisibility(false);

    m_renderWindow->AddRenderer(m_renderer);
    m_vtkWidget->setRenderWindow(m_renderWindow);
    if (vtkRenderWindowInteractor* iren = m_vtkWidget->interactor())
    {
        vtkNew<TurntableStyle> style;
        iren->SetInteractorStyle(style);
    }

    m_renderer->AddActor(m_floor.actor);
    m_renderer->AddActor(m_grid.actor);
    m_renderer->AddActor(m_axisX.actor);
    m_renderer->AddActor(m_axisY.actor);
    m_renderer->AddActor(m_actor);
    m_renderer->AddActor(m_selectionActor);
    m_renderer->AddActor(m_highlight.actor);
    m_renderer->AddActor(m_brushCursorActor);
    m_renderer->SetBackground(0.15, 0.18, 0.22);
}

// ---------------------------------------------------------------------------
// Loading / parts
// ---------------------------------------------------------------------------

bool VtkViewerWidget::loadMesh(vtkAlgorithm* pipeline, const QStringList& partNames, const QVector<MaterialInfo>& materials)
{
    if (!pipeline)
        return false;

    m_pipeline = pipeline;
    initializeEditableMeshFromPipeline(m_pipeline, partNames);

    if (!m_fullPolyData || m_fullPolyData->GetNumberOfPoints() == 0)
        return false;

    m_highlightedPart = -1;
    m_materials = materials;
    m_fullPolyData->GetBounds(m_fullBounds);
    rebuildPartLookupTable();
    rebuildEditableMesh();

    buildFloor(m_fullBounds);
    resetCamera();
    updateView();

    emit partsChanged();
    return true;
}

void VtkViewerWidget::initializeEditableMeshFromPipeline(vtkAlgorithm* pipeline, const QStringList& partNames)
{
    if (!pipeline)
        return;

    pipeline->Update();

    vtkDataObject* output = pipeline->GetOutputDataObject(0);
    vtkPolyData* poly = vtkPolyData::SafeDownCast(output);
    if (!poly)
        return;

    m_fullPolyData = vtkSmartPointer<vtkPolyData>::New();
    m_fullPolyData->DeepCopy(poly);
    m_fullPolyData->BuildCells();
    m_fullPolyData->BuildLinks();

    auto* givenIds = vtkIntArray::SafeDownCast(m_fullPolyData->GetCellData()->GetArray("PartId"));
    if (givenIds && !partNames.isEmpty())
    {
        // Parts were defined by the file (e.g. FBX objects merged by name).
        m_partNames = partNames;
        m_partCellCounts.assign(static_cast<size_t>(partNames.size()), 0);
        for (vtkIdType i = 0; i < givenIds->GetNumberOfTuples(); ++i)
        {
            const int part = givenIds->GetValue(i);
            if (part >= 0 && part < partNames.size())
                ++m_partCellCounts[static_cast<size_t>(part)];
        }
    }
    else
    {
        m_partNames.clear();
        m_partCellCounts = MeshEditUtils::assignPartIds(m_fullPolyData);
    }
    m_partVisible.assign(m_partCellCounts.size(), 1);
    m_cellDeleted.assign(static_cast<size_t>(m_fullPolyData->GetNumberOfCells()), 0);
}

void VtkViewerWidget::rebuildEditableMesh()
{
    if (!m_fullPolyData)
        return;

    auto* partIds = vtkIntArray::SafeDownCast(m_fullPolyData->GetCellData()->GetArray("PartId"));

    std::vector<vtkIdType> visibleCells;
    visibleCells.reserve(m_cellDeleted.size());
    for (vtkIdType cid = 0; cid < static_cast<vtkIdType>(m_cellDeleted.size()); ++cid)
    {
        if (m_cellDeleted[cid])
            continue;
        const int part = partIds ? partIds->GetValue(cid) : 0;
        if (part >= 0 && part < static_cast<int>(m_partVisible.size()) && !m_partVisible[part])
            continue;
        visibleCells.push_back(cid);
    }

    m_editablePolyData = MeshEditUtils::extractCellsKeepData(
        m_fullPolyData, visibleCells, &m_editableToFull);

    m_brush->setMesh(m_editablePolyData);
    refreshMainMesh();
    refreshSelectionOverlay();
    refreshPartHighlight();

    if (m_effects && m_effects->enabled())
    {
        m_effects->setScene(m_editablePolyData, m_materials, m_fullBounds);
        restartRayTracing();
        requestRender();
    }
}

long long VtkViewerWidget::partTriangleCount(int part) const
{
    if (part < 0 || part >= partCount())
        return 0;
    return m_partCellCounts[part];
}

QString VtkViewerWidget::partName(int part) const
{
    if (part >= 0 && part < m_partNames.size())
        return m_partNames[part];
    return tr("Part %1").arg(part + 1, 3, 10, QChar('0'));
}

bool VtkViewerWidget::hasMaterialColors() const
{
    return m_fullPolyData && m_fullPolyData->GetCellData()->GetArray("MatColor");
}

bool VtkViewerWidget::isPartVisible(int part) const
{
    return part >= 0 && part < static_cast<int>(m_partVisible.size()) && m_partVisible[part];
}

void VtkViewerWidget::setPartVisible(int part, bool visible)
{
    if (part < 0 || part >= static_cast<int>(m_partVisible.size()))
        return;
    if ((m_partVisible[part] != 0) == visible)
        return;

    m_partVisible[part] = visible ? 1 : 0;
    rebuildEditableMesh();
}

void VtkViewerWidget::setAllPartsVisible(bool visible)
{
    std::fill(m_partVisible.begin(), m_partVisible.end(), visible ? 1 : 0);
    rebuildEditableMesh();
}

void VtkViewerWidget::isolatePart(int part)
{
    if (part < 0 || part >= static_cast<int>(m_partVisible.size()))
        return;

    std::fill(m_partVisible.begin(), m_partVisible.end(), 0);
    m_partVisible[part] = 1;
    rebuildEditableMesh();
}

void VtkViewerWidget::highlightPart(int part)
{
    if (part == m_highlightedPart)
        return;
    m_highlightedPart = part;
    refreshPartHighlight();
    requestRender();
}

void VtkViewerWidget::setColorMode(ColorMode mode)
{
    m_colorMode = mode;
    applyColorMode();
    updateView();
}

void VtkViewerWidget::rebuildPartLookupTable()
{
    const int n = std::max(1, partCount());
    m_partLut->SetNumberOfTableValues(n);
    m_partLut->SetRange(0.0, static_cast<double>(n));
    for (int i = 0; i < n; ++i)
    {
        const double hue = std::fmod(i * 0.61803398875, 1.0);
        const double sat = 0.55 + 0.15 * (i % 3);
        const double val = 0.95 - 0.08 * (i % 2);
        double rgb[3];
        vtkMath::HSVToRGB(hue, sat, val, &rgb[0], &rgb[1], &rgb[2]);
        m_partLut->SetTableValue(i, rgb[0], rgb[1], rgb[2], 1.0);
    }
    m_partLut->Build();
}

void VtkViewerWidget::applyColorMode()
{
    const bool material = m_colorMode == ColorMode::Material && hasMaterialColors();

    if (material)
    {
        m_mapper->SetScalarModeToUseCellFieldData();
        m_mapper->SelectColorArray("MatColor");
        m_mapper->SetColorModeToDirectScalars();
        m_mapper->ScalarVisibilityOn();
    }
    else if (m_colorMode == ColorMode::ByPart)
    {
        m_mapper->SetLookupTable(m_partLut);
        m_mapper->SetScalarModeToUseCellFieldData();
        m_mapper->SelectColorArray("PartId");
        m_mapper->SetColorModeToMapScalars();
        m_mapper->UseLookupTableScalarRangeOn();
        m_mapper->ScalarVisibilityOn();
    }
    else
    {
        m_mapper->ScalarVisibilityOff();
    }
}

int VtkViewerWidget::pickPartAt(const QPoint& displayPos)
{
    if (!m_editablePolyData || m_editablePolyData->GetNumberOfCells() == 0)
        return -1;

    const PickScope pickable(m_actor);
    if (!m_picker->Pick(displayPos.x(), displayPos.y(), 0.0, m_renderer))
        return -1;

    const vtkIdType cellId = m_picker->GetCellId();
    if (cellId < 0)
        return -1;

    auto* partIds = vtkIntArray::SafeDownCast(m_editablePolyData->GetCellData()->GetArray("PartId"));
    if (!partIds || cellId >= partIds->GetNumberOfTuples())
        return -1;

    return partIds->GetValue(cellId);
}

// ---------------------------------------------------------------------------
// Rendering helpers
// ---------------------------------------------------------------------------

void VtkViewerWidget::refreshMainMesh()
{
    m_mapper->SetInputData(m_editablePolyData);
    applyColorMode();
    m_mapper->Update();

    requestRender();
}

void VtkViewerWidget::refreshSelectionOverlay()
{
    auto selectedPoly = MeshEditUtils::extractCells(
        m_editablePolyData, m_brush->selectedCellIds());

    m_selectionMapper->SetInputData(selectedPoly);
    m_selectionMapper->ScalarVisibilityOff();
    m_selectionMapper->Update();

    requestRender();
}

void VtkViewerWidget::refreshPartHighlight()
{
    std::vector<vtkIdType> cells;
    if (m_highlightedPart >= 0 && m_editablePolyData)
    {
        auto* partIds = vtkIntArray::SafeDownCast(m_editablePolyData->GetCellData()->GetArray("PartId"));
        if (partIds)
        {
            for (vtkIdType cid = 0; cid < partIds->GetNumberOfTuples(); ++cid)
            {
                if (partIds->GetValue(cid) == m_highlightedPart)
                    cells.push_back(cid);
            }
        }
    }

    // Keep point normals so the highlight is shaded like the main mesh.
    auto poly = MeshEditUtils::extractCellsKeepData(m_editablePolyData, cells);
    m_highlight.mapper->SetInputData(poly);
    m_highlight.mapper->Update();
    m_highlight.actor->SetVisibility(!cells.empty() && !m_renderMode);

    requestRender();
}

void VtkViewerWidget::setBrushCursorVisible(bool visible)
{
    m_brushCursorActor->SetVisibility(visible);
    requestRender();
}

void VtkViewerWidget::buildFloor(const double b[6])
{
    const double cx = 0.5 * (b[0] + b[1]);
    const double cy = 0.5 * (b[2] + b[3]);
    const double extent = std::max({b[1] - b[0], b[3] - b[2], b[5] - b[4], 1e-6});
    m_sceneSize = extent;

    const double half = extent * 4.0;
    const double z0 = b[4];
    const double eps = extent * 0.002;
    const double zPlane = z0 - eps;
    const double zLines = z0 - eps * 0.4;

    // Filled plane.
    vtkNew<vtkPlaneSource> plane;
    plane->SetOrigin(cx - half, cy - half, zPlane);
    plane->SetPoint1(cx + half, cy - half, zPlane);
    plane->SetPoint2(cx - half, cy + half, zPlane);
    plane->Update();
    m_floor.mapper->SetInputData(plane->GetOutput());

    // Grid lines every power-of-ten step that gives a few lines across the model.
    const double step = std::pow(10.0, std::floor(std::log10(extent / 2.0)));
    std::vector<std::array<double, 6>> grid;
    const long long ix0 = static_cast<long long>(std::ceil((cx - half) / step));
    const long long ix1 = static_cast<long long>(std::floor((cx + half) / step));
    for (long long i = ix0; i <= ix1; ++i)
    {
        if (i == 0)
            continue;
        const double x = static_cast<double>(i) * step;
        grid.push_back({x, cy - half, zLines, x, cy + half, zLines});
    }
    const long long iy0 = static_cast<long long>(std::ceil((cy - half) / step));
    const long long iy1 = static_cast<long long>(std::floor((cy + half) / step));
    for (long long i = iy0; i <= iy1; ++i)
    {
        if (i == 0)
            continue;
        const double y = static_cast<double>(i) * step;
        grid.push_back({cx - half, y, zLines, cx + half, y, zLines});
    }
    m_grid.mapper->SetInputData(makeLines(grid));

    // World axes through the origin, when the origin lies on the floor area.
    std::vector<std::array<double, 6>> axisX, axisY;
    if (cy - half <= 0.0 && 0.0 <= cy + half)
        axisX.push_back({cx - half, 0.0, zLines, cx + half, 0.0, zLines});
    if (cx - half <= 0.0 && 0.0 <= cx + half)
        axisY.push_back({0.0, cy - half, zLines, 0.0, cy + half, zLines});
    m_axisX.mapper->SetInputData(makeLines(axisX));
    m_axisY.mapper->SetInputData(makeLines(axisY));

    setFloorVisible(m_floorVisible);
}

void VtkViewerWidget::updateFloorLayerVisibility()
{
    // Grid and axes help while editing ; render mode shows
    // the picture only. The tinted sheet under the grid belongs to the plain preview.
    const bool v = m_floorVisible && !m_renderMode;
    m_floor.actor->SetVisibility(v && !litView());
    m_grid.actor->SetVisibility(v && !litView());
    m_axisX.actor->SetVisibility(v && !litView());
    m_axisY.actor->SetVisibility(v && !litView());
}

void VtkViewerWidget::setFloorVisible(bool visible)
{
    m_floorVisible = visible;
    updateFloorLayerVisibility();
    requestRender();
}

void VtkViewerWidget::ensureEffects()
{
    if (!m_effects)
        m_effects = std::make_unique<RenderEffects>(m_renderer, m_renderWindow);
}

void VtkViewerWidget::setNavigationEnabled(bool enabled)
{
    m_navEnabled = enabled;
    if (!enabled && m_flying)
        stopFly();
}

void VtkViewerWidget::setRenderSettings(const RenderSettings& settings)
{
    m_renderSettings = settings;
    if (!RenderEffects::rayTracingAvailable())
        m_renderSettings.raytrace = false;
    updateView();
}

bool VtkViewerWidget::litView() const
{
    if (!m_editablePolyData)
        return false;
    return m_renderMode || (m_colorMode == ColorMode::Material && !m_meshOnlyView);
}

// What the effects get: ray tracing and depth of field exist in render mode only.
RenderSettings VtkViewerWidget::activeSettings() const
{
    RenderSettings s = m_renderSettings;
    if (!m_renderMode)
    {
        s.raytrace = false;
        s.dof = false;
    }
    return s;
}

// Switches between the lit scene and the plain preview and applies the current settings.
void VtkViewerWidget::updateView()
{
    const bool lit = litView();
    if (lit)
    {
        ensureEffects();
        if (!m_effects->enabled())
            m_effects->setScene(m_editablePolyData, m_materials, m_fullBounds);
        m_effects->setSettings(activeSettings());
        m_effects->setEnabled(true);
        m_renderSettings.env = m_effects->settings().env;   // fallback, e.g. no HDR loaded
    }
    else if (m_effects && m_effects->enabled())
    {
        m_effects->setEnabled(false);
    }

    m_actor->SetVisibility(!lit);
    m_selectionActor->SetVisibility(!m_renderMode);
    if (m_renderMode)
        m_brushCursorActor->SetVisibility(false);
    // The overlays are drawn flat in the lit view, whose lights would leave them nearly black.
    m_selectionActor->GetProperty()->SetLighting(!lit);
    m_highlight.actor->GetProperty()->SetLighting(!lit);
    updateFloorLayerVisibility();
    refreshPartHighlight();
    restartRayTracing();
    requestRender();
}

bool VtkViewerWidget::rayTracingAvailable() const
{
    return RenderEffects::rayTracingAvailable();
}

void VtkViewerWidget::restartRayTracing()
{
    m_rtFrames = 0;
    if (m_renderMode && m_renderSettings.raytrace && RenderEffects::rayTracingAvailable())
    {
        m_rtCamera[0] = m_rtCamera[1] = m_rtCamera[2] = 1e300;   // force a camera "change" on the next tick
        m_rtTimer.start();
    }
    else
    {
        m_rtTimer.stop();
        emit rayTracingProgress(0, 0);
    }
}

// Progressive path tracing: every Render() adds one sample per pixel while the scene and
// camera stay the same, so a locked view keeps getting cleaner until the target is reached.
void VtkViewerWidget::rtTick()
{
    if (!m_renderMode || !m_renderSettings.raytrace)
    {
        m_rtTimer.stop();
        return;
    }

    vtkCamera* cam = m_renderer->GetActiveCamera();
    double now[9];
    cam->GetPosition(now);
    cam->GetFocalPoint(now + 3);
    cam->GetViewUp(now + 6);
    bool moved = false;
    for (int i = 0; i < 9; ++i)
    {
        if (now[i] != m_rtCamera[i])
            moved = true;
        m_rtCamera[i] = now[i];
    }
    if (moved)
        m_rtFrames = 0;

    const int total = m_renderSettings.rtFrames;
    if (m_rtFrames >= total)
        return;

    m_renderWindow->Render();
    ++m_rtFrames;
    emit rayTracingProgress(m_rtFrames, total);
}

bool VtkViewerWidget::loadEnvironmentHdr(const QString& path, QString& errorMessage)
{
    ensureEffects();
    if (!m_effects->loadHdr(path, errorMessage))
        return false;
    m_renderSettings.env = 2;
    updateView();
    return true;
}

void VtkViewerWidget::setRenderMode(bool enabled)
{
    if (enabled == m_renderMode)
        return;

    m_renderMode = enabled;
    updateView();
}

bool VtkViewerWidget::saveImage(const QString& path, int scale, QString& errorMessage)
{
    errorMessage.clear();

    // A path-traced image is only worth saving once the accumulation has finished.
    if (m_renderMode && m_renderSettings.raytrace && RenderEffects::rayTracingAvailable())
    {
        scale = 1;   // tiled capture would restart the accumulation for every tile
        while (m_rtFrames < m_renderSettings.rtFrames)
        {
            m_renderWindow->Render();
            ++m_rtFrames;
        }
        emit rayTracingProgress(m_rtFrames, m_renderSettings.rtFrames);
    }

    requestRender();
    m_renderWindow->Render();

    vtkNew<vtkWindowToImageFilter> filter;
    filter->SetInput(m_renderWindow);
    filter->SetScale(std::max(1, scale));
    filter->SetInputBufferTypeToRGB();
    filter->ReadFrontBufferOff();
    filter->Update();

    vtkNew<vtkPNGWriter> writer;
    const QByteArray utf8 = path.toUtf8();
    writer->SetFileName(utf8.constData());
    writer->SetInputConnection(filter->GetOutputPort());
    writer->Write();

    if (writer->GetErrorCode() != 0)
    {
        errorMessage = QStringLiteral("Could not write the image: %1").arg(path);
        return false;
    }

    requestRender();
    return true;
}

void VtkViewerWidget::resetCamera()
{
    vtkCamera* cam = m_renderer->GetActiveCamera();

    const double cx = 0.5 * (m_fullBounds[0] + m_fullBounds[1]);
    const double cy = 0.5 * (m_fullBounds[2] + m_fullBounds[3]);
    const double cz = 0.5 * (m_fullBounds[4] + m_fullBounds[5]);

    cam->SetFocalPoint(cx, cy, cz);
    cam->SetViewUp(kUp[0], kUp[1], kUp[2]);
    // front three-quarter view, between the studio's corner soft boxes
    cam->SetPosition(cx + 0.31 * m_sceneSize, cy - 0.95 * m_sceneSize, cz + 0.25 * m_sceneSize);

    m_renderer->ResetCamera(m_fullBounds);
    m_renderer->ResetCameraClippingRange();
    requestRender();
}

void VtkViewerWidget::setCameraAngles(double azimuthDeg, double elevationDeg, double zoom)
{
    vtkCamera* cam = m_renderer->GetActiveCamera();

    const double cx = 0.5 * (m_fullBounds[0] + m_fullBounds[1]);
    const double cy = 0.5 * (m_fullBounds[2] + m_fullBounds[3]);
    const double cz = 0.5 * (m_fullBounds[4] + m_fullBounds[5]);
    const double az = vtkMath::RadiansFromDegrees(azimuthDeg);
    const double el = vtkMath::RadiansFromDegrees(elevationDeg);

    cam->SetFocalPoint(cx, cy, cz);
    cam->SetViewUp(kUp[0], kUp[1], kUp[2]);
    cam->SetPosition(cx + m_sceneSize * std::cos(el) * std::cos(az),
                     cy + m_sceneSize * std::cos(el) * std::sin(az),
                     cz + m_sceneSize * std::sin(el));

    m_renderer->ResetCamera(m_fullBounds);
    if (zoom > 0.0 && zoom != 1.0)
        cam->Dolly(zoom);   // > 1 moves the camera closer
    m_renderer->ResetCameraClippingRange();
    requestRender();
}

void VtkViewerWidget::setWireframeMode()
{
    m_actor->GetProperty()->SetRepresentationToWireframe();
    m_actor->GetProperty()->SetEdgeVisibility(false);
    m_meshOnlyView = true;   // mesh views are shown unlit by the effects
    updateView();
}

void VtkViewerWidget::setSurfaceMode()
{
    m_actor->GetProperty()->SetRepresentationToSurface();
    m_actor->GetProperty()->SetEdgeVisibility(false);
    m_meshOnlyView = false;   // mesh views are shown unlit by the effects
    updateView();
}

void VtkViewerWidget::setSurfaceWithEdgesMode()
{
    m_actor->GetProperty()->SetRepresentationToSurface();
    m_actor->GetProperty()->SetEdgeVisibility(true);
    m_meshOnlyView = true;   // mesh views are shown unlit by the effects
    updateView();
}

// ---------------------------------------------------------------------------
// Brush
// ---------------------------------------------------------------------------

void VtkViewerWidget::setBrushMode(bool enabled)
{
    m_brushMode = enabled;
    if (!enabled)
        setBrushCursorVisible(false);
}

void VtkViewerWidget::setBrushRadiusPixels(double radiusPixels)
{
    m_brush->setBrushRadiusLogicalPixels(radiusPixels);
}

void VtkViewerWidget::clearBrushSelection()
{
    m_brush->clearSelection();
    refreshSelectionOverlay();
}

void VtkViewerWidget::deleteBrushSelection()
{
    if (!m_fullPolyData || !m_editablePolyData)
        return;

    const CellIdSet& selected = m_brush->selectedCellIds();
    if (selected.empty())
        return;

    for (vtkIdType cid : selected)
    {
        if (cid >= 0 && cid < static_cast<vtkIdType>(m_editableToFull.size()))
            m_cellDeleted[static_cast<size_t>(m_editableToFull[cid])] = 1;
    }

    // Rebuilds the visible mesh without the deleted cells (also clears the selection).
    rebuildEditableMesh();
}

// ---------------------------------------------------------------------------
// Fly camera
// ---------------------------------------------------------------------------

void VtkViewerWidget::startFly(const QPoint& pos)
{
    m_flying = true;
    m_lastFlyPos = pos;
    m_flyKeys.clear();
    m_flyClock.start();
    m_flyTimer.start();

    m_vtkWidget->setFocus(Qt::MouseFocusReason);
    m_vtkWidget->setCursor(Qt::BlankCursor);

    // Remove any roll left over from orbiting and keep the pitch off the poles.
    lookAround(0.0, 0.0);
}

void VtkViewerWidget::stopFly()
{
    m_flying = false;
    m_flyKeys.clear();
    m_flyTimer.stop();
    m_vtkWidget->unsetCursor();
}

void VtkViewerWidget::lookAround(double dxPixels, double dyPixels)
{
    vtkCamera* cam = m_renderer->GetActiveCamera();

    double pos[3], fp[3], f[3];
    cam->GetPosition(pos);
    cam->GetFocalPoint(fp);
    vtkMath::Subtract(fp, pos, f);

    double dist = vtkMath::Norm(f);
    if (dist < 1e-9)
    {
        dist = m_sceneSize;
        f[0] = 0.0; f[1] = 1.0; f[2] = 0.0;
    }
    else
    {
        vtkMath::Normalize(f);
    }

    const double sens = vtkMath::RadiansFromDegrees(kLookDegreesPerPixel);
    const double maxPitch = vtkMath::RadiansFromDegrees(kMaxPitchDegrees);

    double heading = std::atan2(f[1], f[0]);
    double pitch = std::asin(std::clamp(f[2], -1.0, 1.0));

    heading -= dxPixels * sens;              // mouse right -> turn right
    pitch = std::clamp(pitch - dyPixels * sens, -maxPitch, maxPitch);  // mouse up -> look up

    const double nf[3] = {std::cos(pitch) * std::cos(heading),
                          std::cos(pitch) * std::sin(heading),
                          std::sin(pitch)};

    cam->SetFocalPoint(pos[0] + dist * nf[0], pos[1] + dist * nf[1], pos[2] + dist * nf[2]);
    cam->SetViewUp(kUp[0], kUp[1], kUp[2]);
    m_renderer->ResetCameraClippingRange();
    requestRender();
}

void VtkViewerWidget::flyTick()
{
    if (!m_flying)
        return;

    const double dt = std::min(0.1, m_flyClock.restart() / 1000.0);

    const int forward = m_flyKeys.contains(Qt::Key_W) - m_flyKeys.contains(Qt::Key_S);
    const int right = m_flyKeys.contains(Qt::Key_D) - m_flyKeys.contains(Qt::Key_A);
    const int vertical = m_flyKeys.contains(Qt::Key_E) - m_flyKeys.contains(Qt::Key_Q);
    if (!forward && !right && !vertical)
        return;

    vtkCamera* cam = m_renderer->GetActiveCamera();
    double pos[3], fp[3], f[3];
    cam->GetPosition(pos);
    cam->GetFocalPoint(fp);
    vtkMath::Subtract(fp, pos, f);
    if (vtkMath::Norm(f) < 1e-12)
        return;
    vtkMath::Normalize(f);

    double r[3];
    vtkMath::Cross(f, kUp, r);
    if (vtkMath::Norm(r) < 1e-9)
    {
        r[0] = r[1] = r[2] = 0.0;   // looking straight along the up axis: no strafe
    }
    else
    {
        vtkMath::Normalize(r);
    }

    double move[3];
    for (int i = 0; i < 3; ++i)
        move[i] = f[i] * forward + r[i] * right + kUp[i] * vertical;

    const double len = vtkMath::Norm(move);
    if (len < 1e-12)
        return;

    const bool fast = QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier);
    const double speed = m_sceneSize * kBaseSpeedPerSecond * m_flySpeedScale
                         * (fast ? kFastMultiplier : 1.0);
    const double scale = speed * dt / len;

    double newPos[3], newFp[3];
    for (int i = 0; i < 3; ++i)
    {
        newPos[i] = pos[i] + move[i] * scale;
        newFp[i] = fp[i] + move[i] * scale;
    }

    cam->SetPosition(newPos);
    cam->SetFocalPoint(newFp);
    cam->SetViewUp(kUp[0], kUp[1], kUp[2]);
    m_renderer->ResetCameraClippingRange();
    requestRender();
}

bool VtkViewerWidget::handleFlyEvent(QEvent* event)
{
    switch (event->type())
    {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    {
        auto* me = static_cast<QMouseEvent*>(event);
        if (!m_navEnabled || me->button() != Qt::RightButton)
            return false;
        startFly(me->position().toPoint());
        return true;
    }

    case QEvent::MouseMove:
    {
        if (!m_flying)
            return false;
        auto* me = static_cast<QMouseEvent*>(event);
        const QPoint p = me->position().toPoint();
        const QPoint d = p - m_lastFlyPos;
        m_lastFlyPos = p;
        if (!d.isNull())
            lookAround(d.x(), d.y());
        return true;
    }

    case QEvent::MouseButtonRelease:
    {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::RightButton)
            return false;
        stopFly();
        return true;
    }

    case QEvent::Wheel:
    {
        // While flying, the wheel changes the flying speed instead of zooming.
        if (!m_navEnabled || !m_flying)
            return false;
        auto* we = static_cast<QWheelEvent*>(event);
        const double steps = we->angleDelta().y() / 120.0;
        m_flySpeedScale = std::clamp(m_flySpeedScale * std::pow(1.25, steps), 0.05, 50.0);
        return true;
    }

    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (!isFlyKey(ke->key()))
            return false;

        // Always swallow W/A/S/D/Q/E so VTK's built-in hotkeys (w = wireframe,
        // s = surface, q/e = exit) don't fire while navigating.
        if (!ke->isAutoRepeat())
        {
            if (event->type() == QEvent::KeyPress && m_flying)
                m_flyKeys.insert(ke->key());
            else if (event->type() == QEvent::KeyRelease)
                m_flyKeys.remove(ke->key());
        }
        return true;
    }

    case QEvent::FocusOut:
        m_flyKeys.clear();
        return false;

    default:
        return false;
    }
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------

bool VtkViewerWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_vtkWidget)
        return QWidget::eventFilter(watched, event);

    if (handleFlyEvent(event))
        return true;

    const double dpr = m_vtkWidget->devicePixelRatioF();

    if (!m_brushMode)
    {
        // A left click without dragging selects the clicked part in the parts list.
        if (event->type() == QEvent::MouseButtonPress)
        {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton)
            {
                m_pressPos = me->position().toPoint();
                m_pressValid = true;
            }
        }
        else if (event->type() == QEvent::MouseButtonRelease)
        {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton && m_pressValid)
            {
                m_pressValid = false;
                if ((me->position().toPoint() - m_pressPos).manhattanLength() <= 3)
                {
                    const QPoint p = m_brush->toVtkDisplayPos(
                        m_vtkWidget->height(), me->position(), dpr);
                    const int part = pickPartAt(p);
                    if (part >= 0)
                    {
                        highlightPart(part);
                        emit partPicked(part);
                    }
                }
            }
        }

        if (!m_navEnabled && isCameraEvent(event->type()))
            return true;   // view is locked: keep the event away from VTK's camera style
        return QWidget::eventFilter(watched, event);
    }

    switch (event->type())
    {
    case QEvent::MouseButtonPress:
    {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton)
        {
            const QPoint p = m_brush->toVtkDisplayPos(
                m_vtkWidget->height(), me->position(), dpr);

            m_leftButtonDown = true;
            {
                const PickScope pickable(m_actor);
                m_brush->applyBrush(m_renderer, m_picker, p, dpr, true);
            }
            refreshSelectionOverlay();
            return true;
        }
        break;
    }

    case QEvent::MouseMove:
    {
        auto* me = static_cast<QMouseEvent*>(event);
        const QPoint p = m_brush->toVtkDisplayPos(
            m_vtkWidget->height(), me->position(), dpr);
        const auto hover = [&]()
        {
            const PickScope pickable(m_actor);
            return m_brush->updateHover(m_renderer, m_picker, m_brushCursorSource, p, dpr);
        };

        if (m_leftButtonDown)
        {
            const bool hoverOk = hover();
            setBrushCursorVisible(hoverOk);

            bool changed = false;
            {
                const PickScope pickable(m_actor);
                changed = m_brush->applyBrush(m_renderer, m_picker, p, dpr, true);
            }
            if (changed)
                refreshSelectionOverlay();
            return true;
        }
        else
        {
            const bool ok = hover();
            setBrushCursorVisible(ok);
        }
        break;
    }

    case QEvent::MouseButtonRelease:
    {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton)
        {
            m_leftButtonDown = false;
            return true;
        }
        break;
    }

    default:
        break;
    }

    if (!m_navEnabled && isCameraEvent(event->type()))
        return true;
    return QWidget::eventFilter(watched, event);
}
