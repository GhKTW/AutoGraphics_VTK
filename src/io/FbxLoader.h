#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include "render/MaterialInfo.h"
#include <vtkSmartPointer.h>

class vtkAlgorithm;

// Loads an FBX file through Assimp (optional dependency).
//
// All meshes whose names only differ by a Blender-style ".001" suffix are merged
// into one part. The resulting polydata carries
//   - cell array "PartId"   (int, index into partNames)
//   - cell array "MatColor" (unsigned char x3, material diffuse colour, sRGB)
//   - cell array "MatId"    (int, index into the returned material table)
//   - point normals and texture coordinates ("TCoords")
namespace FbxLoader
{
// False when the application was built without Assimp.
bool isAvailable();

// Textures referenced by the file are looked up next to it (also in sub folders whose name
// contains "tex"), by file name; a close name match is used when the exact one is missing.
// notes (optional) receives short human readable remarks about that lookup.
vtkSmartPointer<vtkAlgorithm> load(
    const QString& filePath,
    QStringList& partNames,
    QVector<MaterialInfo>& materials,
    QString& errorMessage,
    QStringList* notes = nullptr);
}
