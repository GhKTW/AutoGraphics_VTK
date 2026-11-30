#pragma once

#include <QString>
#include <vtkSmartPointer.h>

class vtkTexture;

namespace TextureLoader
{
// Reads an image file (png / jpg / bmp / tif ...) as a repeating, mip-mapped texture.
// srgb: true for colour images, false for data images (normal maps).
vtkSmartPointer<vtkTexture> load(const QString& path, bool srgb);

// Builds a glTF-style "ORM" texture (R = occlusion, G = roughness, B = metallic) from a
// grayscale roughness image and a constant metallic value, as VTK's PBR shader expects.
vtkSmartPointer<vtkTexture> makeOrm(const QString& roughnessPath, double metallic);
}
