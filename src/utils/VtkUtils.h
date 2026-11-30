#pragma once

class vtkRenderer;

namespace VtkUtils
{
bool worldToDisplay(vtkRenderer* renderer, const double world[3], double display[3]);
bool displayToWorld(vtkRenderer* renderer, const double display[3], double world[3]);
}
