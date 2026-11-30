#pragma once

#include <unordered_set>
#include <vector>

#include <vtkSmartPointer.h>

class vtkPolyData;
using CellIdSet = std::unordered_set<vtkIdType>;

namespace MeshEditUtils
{
vtkSmartPointer<vtkPolyData> extractCells(
    vtkPolyData* input,
    const CellIdSet& selectedCellIds);

vtkSmartPointer<vtkPolyData> removeCells(
    vtkPolyData* input,
    const CellIdSet& removeSet);

// Copies the given cells (and their point/cell attributes, e.g. normals and
// "PartId") into a new mesh. outSourceIds[newCellId] = id of the cell in input.
vtkSmartPointer<vtkPolyData> extractCellsKeepData(
    vtkPolyData* input,
    const std::vector<vtkIdType>& cellIds,
    std::vector<vtkIdType>* outSourceIds = nullptr);

// Splits the mesh into connected components ("parts"), largest first, and
// stores the part index per cell in an int cell array named "PartId".
// Returns the number of cells in each part (index == part id).
std::vector<vtkIdType> assignPartIds(vtkPolyData* mesh);
}
