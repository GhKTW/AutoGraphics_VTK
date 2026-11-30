#pragma once

#include <QString>
#include <vtkSmartPointer.h>

class vtkAlgorithm;

namespace MeshLoader
{
vtkSmartPointer<vtkAlgorithm> loadPipelineFromFile(
    const QString& filePath,
    QString& errorMessage);

vtkSmartPointer<vtkAlgorithm> loadPipelineFromFile(
    const QString& filePath,
    bool generateNormals,
    QString& errorMessage);
}
