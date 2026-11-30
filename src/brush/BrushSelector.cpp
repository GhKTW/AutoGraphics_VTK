#include "brush/BrushSelector.h"

#include "utils/VtkUtils.h"

#include <vtkCell.h>
#include <vtkCellPicker.h>
#include <vtkIdList.h>
#include <vtkMath.h>
#include <vtkNew.h>
#include <vtkPolyData.h>
#include <vtkRegularPolygonSource.h>
#include <vtkRenderer.h>
#include <vtkStaticCellLocator.h>

BrushSelector::BrushSelector()
{
    m_locator = vtkSmartPointer<vtkStaticCellLocator>::New();
}

void BrushSelector::setMesh(vtkPolyData* mesh)
{
    m_mesh = mesh;
    rebuildLocator();
    clearSelection();
}

void BrushSelector::clearSelection()
{
    m_selected.clear();
}

double BrushSelector::brushRadiusDisplayPixels(double dpr) const
{
    return m_brushRadiusLogicalPixels * dpr;
}

QPoint BrushSelector::toVtkDisplayPos(int widgetHeightLogical, const QPointF& qtPos, double dpr) const
{
    const int x = static_cast<int>(qtPos.x() * dpr);
    const int yQt = static_cast<int>(qtPos.y() * dpr);
    const int h = static_cast<int>(widgetHeightLogical * dpr);
    const int yVtk = h - 1 - yQt;
    return QPoint(x, yVtk);
}

void BrushSelector::rebuildLocator()
{
    if (!m_mesh || m_mesh->GetNumberOfCells() == 0)
        return;

    m_locator->SetDataSet(m_mesh);
    m_locator->BuildLocator();
}

bool BrushSelector::pickOnMesh(
    vtkRenderer* renderer,
    vtkCellPicker* picker,
    const QPoint& displayPos,
    double hitPoint[3],
    vtkIdType& cellId) const
{
    if (!renderer || !picker)
        return false;

    if (!picker->Pick(displayPos.x(), displayPos.y(), 0.0, renderer))
        return false;

    picker->GetPickPosition(hitPoint);
    cellId = picker->GetCellId();

    return (cellId >= 0);
}

void BrushSelector::computeCellNormal(vtkIdType cellId, double normal[3]) const
{
    normal[0] = 0.0;
    normal[1] = 0.0;
    normal[2] = 1.0;

    if (!m_mesh)
        return;

    vtkCell* cell = m_mesh->GetCell(cellId);
    if (!cell)
        return;

    vtkIdList* ptIds = cell->GetPointIds();
    if (!ptIds || ptIds->GetNumberOfIds() < 3)
        return;

    double p0[3], p1[3], p2[3];
    m_mesh->GetPoint(ptIds->GetId(0), p0);
    m_mesh->GetPoint(ptIds->GetId(1), p1);
    m_mesh->GetPoint(ptIds->GetId(2), p2);

    double v1[3], v2[3];
    vtkMath::Subtract(p1, p0, v1);
    vtkMath::Subtract(p2, p0, v2);
    vtkMath::Cross(v1, v2, normal);

    if (vtkMath::Norm(normal) < 1e-12)
    {
        normal[0] = 0.0;
        normal[1] = 0.0;
        normal[2] = 1.0;
        return;
    }

    vtkMath::Normalize(normal);
}

void BrushSelector::computeCellCenter(vtkIdType cellId, double center[3]) const
{
    center[0] = center[1] = center[2] = 0.0;

    vtkCell* cell = m_mesh ? m_mesh->GetCell(cellId) : nullptr;
    if (!cell)
        return;

    vtkIdList* ptIds = cell->GetPointIds();
    const vtkIdType n = ptIds ? ptIds->GetNumberOfIds() : 0;
    if (n <= 0)
        return;

    for (vtkIdType i = 0; i < n; ++i)
    {
        double p[3];
        m_mesh->GetPoint(ptIds->GetId(i), p);
        center[0] += p[0];
        center[1] += p[1];
        center[2] += p[2];
    }

    center[0] /= static_cast<double>(n);
    center[1] /= static_cast<double>(n);
    center[2] /= static_cast<double>(n);
}

bool BrushSelector::estimateWorldRadiusAtDepth(
    vtkRenderer* renderer,
    const double worldCenter[3],
    const double worldNormal[3],
    double brushRadiusDisplayPixelsValue,
    double& worldRadius) const
{
    worldRadius = 0.0;

    if (!renderer || brushRadiusDisplayPixelsValue <= 0.0)
        return false;

    double displayCenter[3];
    if (!VtkUtils::worldToDisplay(renderer, worldCenter, displayCenter))
        return false;

    (void)worldNormal;

    double displayOffset[3] = {
        displayCenter[0] + brushRadiusDisplayPixelsValue,
        displayCenter[1],
        displayCenter[2]
    };

    double worldOffset[3];
    if (!VtkUtils::displayToWorld(renderer, displayOffset, worldOffset))
        return false;

    double diff[3];
    vtkMath::Subtract(worldOffset, worldCenter, diff);
    worldRadius = vtkMath::Norm(diff);

    if (worldRadius <= 1e-12)
        worldRadius = 1e-3;

    return true;
}

bool BrushSelector::updateHover(
    vtkRenderer* renderer,
    vtkCellPicker* picker,
    vtkRegularPolygonSource* brushCursorSource,
    const QPoint& displayPos,
    double dpr)
{
    if (!m_mesh || !renderer || !picker || !brushCursorSource)
        return false;

    double hitPoint[3];
    vtkIdType cellId = -1;
    if (!pickOnMesh(renderer, picker, displayPos, hitPoint, cellId))
        return false;

    double hitNormal[3];
    computeCellNormal(cellId, hitNormal);

    double worldRadius = 0.0;
    if (!estimateWorldRadiusAtDepth(
            renderer, hitPoint, hitNormal, brushRadiusDisplayPixels(dpr), worldRadius))
    {
        return false;
    }

    brushCursorSource->SetCenter(hitPoint);
    brushCursorSource->SetNormal(hitNormal);
    brushCursorSource->SetRadius(worldRadius);
    brushCursorSource->Update();

    return true;
}

bool BrushSelector::applyBrush(
    vtkRenderer* renderer,
    vtkCellPicker* picker,
    const QPoint& displayPos,
    double dpr,
    bool appendSelection)
{
    if (!m_mesh || !renderer || !picker || !m_locator)
        return false;

    double hitPoint[3];
    vtkIdType pickedCellId = -1;
    if (!pickOnMesh(renderer, picker, displayPos, hitPoint, pickedCellId))
        return false;

    double hitNormal[3];
    computeCellNormal(pickedCellId, hitNormal);

    const double brushRadiusDisplay = brushRadiusDisplayPixels(dpr);

    double worldRadius = 0.0;
    if (!estimateWorldRadiusAtDepth(
            renderer, hitPoint, hitNormal, brushRadiusDisplay, worldRadius))
    {
        return false;
    }

    if (!appendSelection)
        m_selected.clear();

    double bounds[6] = {
        hitPoint[0] - worldRadius, hitPoint[0] + worldRadius,
        hitPoint[1] - worldRadius, hitPoint[1] + worldRadius,
        hitPoint[2] - worldRadius, hitPoint[2] + worldRadius
    };

    vtkNew<vtkIdList> candidateIds;
    m_locator->FindCellsWithinBounds(bounds, candidateIds);

    for (vtkIdType i = 0; i < candidateIds->GetNumberOfIds(); ++i)
    {
        const vtkIdType cid = candidateIds->GetId(i);

        double center[3];
        computeCellCenter(cid, center);

        double display[3];
        if (!VtkUtils::worldToDisplay(renderer, center, display))
            continue;

        const double dx = display[0] - static_cast<double>(displayPos.x());
        const double dy = display[1] - static_cast<double>(displayPos.y());
        const double d2 = dx * dx + dy * dy;

        if (d2 > brushRadiusDisplay * brushRadiusDisplay)
            continue;

        m_selected.insert(cid);
    }

    return true;
}
