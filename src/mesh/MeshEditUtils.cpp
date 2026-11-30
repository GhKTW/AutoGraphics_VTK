#include "mesh/MeshEditUtils.h"

#include <algorithm>
#include <numeric>
#include <unordered_map>

#include <vtkCell.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkIdList.h>
#include <vtkIntArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>

namespace
{
vtkSmartPointer<vtkPolyData> buildPolyDataFromCellSet(
    vtkPolyData* input,
    const CellIdSet& cellSet,
    bool keepCellsInSet)
{
    if (!input)
        return nullptr;

    vtkNew<vtkPoints> newPoints;
    vtkNew<vtkCellArray> newPolys;
    std::unordered_map<vtkIdType, vtkIdType> oldToNewPointId;

    const vtkIdType nCells = input->GetNumberOfCells();
    for (vtkIdType cid = 0; cid < nCells; ++cid)
    {
        const bool inSet = (cellSet.find(cid) != cellSet.end());
        if (keepCellsInSet != inSet)
            continue;

        vtkCell* cell = input ? input->GetCell(cid) : nullptr;
        if (!cell)
            continue;

        vtkIdList* ptIds = cell->GetPointIds();
        if (!ptIds || ptIds->GetNumberOfIds() < 3)
            continue;

        vtkNew<vtkIdList> newCellPtIds;
        for (vtkIdType i = 0; i < ptIds->GetNumberOfIds(); ++i)
        {
            const vtkIdType oldPid = ptIds->GetId(i);
            auto it = oldToNewPointId.find(oldPid);
            vtkIdType newPid = -1;

            if (it == oldToNewPointId.end())
            {
                double p[3];
                input->GetPoint(oldPid, p);
                newPid = newPoints->InsertNextPoint(p);
                oldToNewPointId.emplace(oldPid, newPid);
            }
            else
            {
                newPid = it->second;
            }

            newCellPtIds->InsertNextId(newPid);
        }

        newPolys->InsertNextCell(newCellPtIds);
    }

    vtkNew<vtkPolyData> output;
    output->SetPoints(newPoints);
    output->SetPolys(newPolys);
    output->BuildCells();
    output->BuildLinks();
    return output;
}
}

namespace MeshEditUtils
{
vtkSmartPointer<vtkPolyData> extractCells(
    vtkPolyData* input,
    const CellIdSet& selectedCellIds)
{
    return buildPolyDataFromCellSet(input, selectedCellIds, true);
}

vtkSmartPointer<vtkPolyData> removeCells(
    vtkPolyData* input,
    const CellIdSet& removeSet)
{
    return buildPolyDataFromCellSet(input, removeSet, false);
}

vtkSmartPointer<vtkPolyData> extractCellsKeepData(
    vtkPolyData* input,
    const std::vector<vtkIdType>& cellIds,
    std::vector<vtkIdType>* outSourceIds)
{
    auto output = vtkSmartPointer<vtkPolyData>::New();
    if (outSourceIds)
        outSourceIds->clear();
    if (!input)
        return output;

    vtkPointData* inPd = input->GetPointData();
    vtkCellData* inCd = input->GetCellData();
    output->GetPointData()->CopyAllocate(inPd);
    output->GetCellData()->CopyAllocate(inCd);

    vtkNew<vtkPoints> newPoints;
    vtkNew<vtkCellArray> newPolys;
    std::vector<vtkIdType> oldToNew(static_cast<size_t>(input->GetNumberOfPoints()), -1);

    vtkNew<vtkIdList> ptIds;
    vtkNew<vtkIdList> newIds;
    for (vtkIdType cid : cellIds)
    {
        input->GetCellPoints(cid, ptIds);
        if (ptIds->GetNumberOfIds() < 3)
            continue;

        newIds->Reset();
        for (vtkIdType i = 0; i < ptIds->GetNumberOfIds(); ++i)
        {
            const vtkIdType oldPid = ptIds->GetId(i);
            vtkIdType& mapped = oldToNew[static_cast<size_t>(oldPid)];
            if (mapped < 0)
            {
                double p[3];
                input->GetPoint(oldPid, p);
                mapped = newPoints->InsertNextPoint(p);
                output->GetPointData()->CopyData(inPd, oldPid, mapped);
            }
            newIds->InsertNextId(mapped);
        }

        newPolys->InsertNextCell(newIds);
        const vtkIdType newCid = newPolys->GetNumberOfCells() - 1;
        output->GetCellData()->CopyData(inCd, cid, newCid);
        if (outSourceIds)
            outSourceIds->push_back(cid);
    }

    output->SetPoints(newPoints);
    output->SetPolys(newPolys);
    output->BuildCells();
    output->BuildLinks();
    return output;
}

std::vector<vtkIdType> assignPartIds(vtkPolyData* mesh)
{
    std::vector<vtkIdType> partCounts;
    if (!mesh)
        return partCounts;

    const vtkIdType nPoints = mesh->GetNumberOfPoints();
    const vtkIdType nCells = mesh->GetNumberOfCells();

    std::vector<vtkIdType> parent(static_cast<size_t>(nPoints));
    std::iota(parent.begin(), parent.end(), 0);
    auto find = [&](vtkIdType x)
    {
        while (parent[x] != x)
        {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };

    vtkNew<vtkIdList> ids;
    for (vtkIdType cid = 0; cid < nCells; ++cid)
    {
        mesh->GetCellPoints(cid, ids);
        for (vtkIdType i = 1; i < ids->GetNumberOfIds(); ++i)
        {
            const vtkIdType a = find(ids->GetId(0));
            const vtkIdType b = find(ids->GetId(i));
            if (a != b)
                parent[b] = a;
        }
    }

    std::unordered_map<vtkIdType, vtkIdType> rootCellCount;
    std::vector<vtkIdType> cellRoot(static_cast<size_t>(nCells), -1);
    for (vtkIdType cid = 0; cid < nCells; ++cid)
    {
        mesh->GetCellPoints(cid, ids);
        if (ids->GetNumberOfIds() == 0)
            continue;
        const vtkIdType r = find(ids->GetId(0));
        cellRoot[cid] = r;
        ++rootCellCount[r];
    }

    std::vector<std::pair<vtkIdType, vtkIdType>> roots(rootCellCount.begin(), rootCellCount.end());
    std::sort(roots.begin(), roots.end(), [](const auto& a, const auto& b)
    {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });

    std::unordered_map<vtkIdType, int> rootToPart;
    for (size_t i = 0; i < roots.size(); ++i)
    {
        rootToPart[roots[i].first] = static_cast<int>(i);
        partCounts.push_back(roots[i].second);
    }

    vtkNew<vtkIntArray> partIds;
    partIds->SetName("PartId");
    partIds->SetNumberOfComponents(1);
    partIds->SetNumberOfTuples(nCells);
    for (vtkIdType cid = 0; cid < nCells; ++cid)
        partIds->SetValue(cid, cellRoot[cid] < 0 ? 0 : rootToPart[cellRoot[cid]]);

    mesh->GetCellData()->AddArray(partIds);
    return partCounts;
}
}
