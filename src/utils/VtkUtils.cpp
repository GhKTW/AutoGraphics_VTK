#include "utils/VtkUtils.h"

#include <cmath>

#include <vtkRenderer.h>

namespace VtkUtils
{
bool worldToDisplay(vtkRenderer* renderer, const double world[3], double display[3])
{
    if (!renderer)
        return false;

    renderer->SetWorldPoint(world[0], world[1], world[2], 1.0);
    renderer->WorldToDisplay();
    renderer->GetDisplayPoint(display);
    return true;
}

bool displayToWorld(vtkRenderer* renderer, const double display[3], double world[3])
{
    if (!renderer)
        return false;

    renderer->SetDisplayPoint(display[0], display[1], display[2]);
    renderer->DisplayToWorld();

    double tmp[4];
    renderer->GetWorldPoint(tmp);
    if (std::abs(tmp[3]) < 1e-12)
        return false;

    world[0] = tmp[0] / tmp[3];
    world[1] = tmp[1] / tmp[3];
    world[2] = tmp[2] / tmp[3];
    return true;
}
}
