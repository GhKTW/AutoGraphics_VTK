#include "io/MeshLoader.h"

#include <QFileInfo>

#include <vtkAlgorithm.h>
#include <vtkCleanPolyData.h>
#include <vtkDataObject.h>
#include <vtkNew.h>
#include <vtkOBJReader.h>
#include <vtkPolyData.h>
#include <vtkPolyDataNormals.h>
#include <vtkSTLReader.h>
#include <vtkTriangleFilter.h>

namespace
{
vtkSmartPointer<vtkAlgorithm> buildSurfacePipeline(vtkAlgorithm* sourceAlgorithm, bool generateNormals)
{
    if (!sourceAlgorithm)
        return nullptr;

    vtkNew<vtkTriangleFilter> triangleFilter;
    triangleFilter->SetInputConnection(sourceAlgorithm->GetOutputPort());

    vtkNew<vtkCleanPolyData> cleanFilter;
    cleanFilter->SetInputConnection(triangleFilter->GetOutputPort());

    if (!generateNormals)
    {
        cleanFilter->Update();
        return cleanFilter;
    }

    vtkNew<vtkPolyDataNormals> normalsFilter;
    normalsFilter->SetInputConnection(cleanFilter->GetOutputPort());
    normalsFilter->SplittingOn();
    normalsFilter->ConsistencyOn();
    normalsFilter->AutoOrientNormalsOn();
    normalsFilter->ComputePointNormalsOn();
    normalsFilter->ComputeCellNormalsOff();
    normalsFilter->Update();

    return normalsFilter;
}

bool validatePipelineOutput(vtkAlgorithm* pipeline, QString& errorMessage)
{
    if (!pipeline)
    {
        errorMessage = "Pipeline is null.";
        return false;
    }

    pipeline->Update();

    vtkDataObject* output = pipeline->GetOutputDataObject(0);
    vtkPolyData* poly = vtkPolyData::SafeDownCast(output);
    if (!poly)
    {
        errorMessage = "Pipeline output is not vtkPolyData.";
        return false;
    }

    if (poly->GetNumberOfPoints() == 0)
    {
        errorMessage = "Loaded mesh contains no points.";
        return false;
    }

    return true;
}
}

namespace MeshLoader
{
vtkSmartPointer<vtkAlgorithm> loadPipelineFromFile(const QString& filePath, QString& errorMessage)
{
    return loadPipelineFromFile(filePath, true, errorMessage);
}

vtkSmartPointer<vtkAlgorithm> loadPipelineFromFile(
    const QString& filePath,
    bool generateNormals,
    QString& errorMessage)
{
    errorMessage.clear();

    QFileInfo info(filePath);
    const QString suffix = info.suffix().toLower();

    if (suffix == "stl")
    {
        vtkNew<vtkSTLReader> reader;
        reader->SetFileName(filePath.toStdString().c_str());

        auto pipeline = buildSurfacePipeline(reader, generateNormals);
        if (!validatePipelineOutput(pipeline, errorMessage))
            return nullptr;

        return pipeline;
    }

    if (suffix == "obj")
    {
        vtkNew<vtkOBJReader> reader;
        reader->SetFileName(filePath.toStdString().c_str());

        auto pipeline = buildSurfacePipeline(reader, generateNormals);
        if (!validatePipelineOutput(pipeline, errorMessage))
            return nullptr;

        return pipeline;
    }

    errorMessage = "Unsupported file type. Please select an STL or OBJ file.";
    return nullptr;
}
}
