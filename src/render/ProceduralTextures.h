#pragma once

#include <vtkSmartPointer.h>

class vtkImageData;

namespace ProceduralTextures
{
// Equirectangular HDR environment (float RGB, linear, +Z up).
// studio == false: daylight sky with a sun, studio == true: plain dim showroom (its soft boxes are real geometry, see RenderEffects).
// pathTracing: the sun disc is made large and very bright so that it casts real shadows when
// the environment is used as a light source (the raster pipeline only needs a mild highlight).
vtkSmartPointer<vtkImageData> environmentImage(double sunAzimuthDeg, double sunElevationDeg, bool studio, bool pathTracing = false,
                                               double dome = 1.0);

// dome: brightness of the studio's soft overhead glow (only reflections / fill light).

}
