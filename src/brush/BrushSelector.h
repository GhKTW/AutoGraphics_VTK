#pragma once

#include "mesh/MeshEditUtils.h"

#include <QPoint>

#include <vtkSmartPointer.h>

class vtkCellPicker;
class vtkPolyData;
class vtkRegularPolygonSource;
class vtkRenderer;
class vtkStaticCellLocator;

class BrushSelector
{
public:
    BrushSelector();

    void setMesh(vtkPolyData* mesh);
    void clearSelection();

    const CellIdSet& selectedCellIds() const { return m_selected; }

    void setBrushRadiusLogicalPixels(double logicalPixels) { m_brushRadiusLogicalPixels = logicalPixels; }
    double brushRadiusLogicalPixels() const { return m_brushRadiusLogicalPixels; }

    double brushRadiusDisplayPixels(double dpr) const;
    QPoint toVtkDisplayPos(int widgetHeightLogical, const QPointF& qtPos, double dpr) const;

    bool updateHover(
        vtkRenderer* renderer,
        vtkCellPicker* picker,
        vtkRegularPolygonSource* brushCursorSource,
        const QPoint& displayPos,
        double dpr);

    bool applyBrush(
        vtkRenderer* renderer,
        vtkCellPicker* picker,
        const QPoint& displayPos,
        double dpr,
        bool appendSelection = true);

private:
    bool pickOnMesh(
        vtkRenderer* renderer,
        vtkCellPicker* picker,
        const QPoint& displayPos,
        double hitPoint[3],
        vtkIdType& cellId) const;

    void rebuildLocator();
    void computeCellNormal(vtkIdType cellId, double normal[3]) const;
    void computeCellCenter(vtkIdType cellId, double center[3]) const;

    bool estimateWorldRadiusAtDepth(
        vtkRenderer* renderer,
        const double worldCenter[3],
        const double worldNormal[3],
        double brushRadiusDisplayPixels,
        double& worldRadius) const;

private:
    vtkPolyData* m_mesh = nullptr;
    vtkSmartPointer<vtkStaticCellLocator> m_locator;
    CellIdSet m_selected;
    double m_brushRadiusLogicalPixels = 20.0;
};
