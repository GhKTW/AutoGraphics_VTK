#pragma once

#include <QString>

// One material read from the model file, converted to PBR parameters.
struct MaterialInfo
{
    QString name;
    double baseColor[3] = {0.8, 0.8, 0.8};   // linear RGB, 0..1
    double metallic = 0.0;
    double roughness = 0.5;
    double opacity = 1.0;
    double emissive[3] = {0.0, 0.0, 0.0};
    bool carPaint = false;                   // gets a clear-coat layer in render mode
    bool glass = false;                      // window glass: very dark tint, mirror-glossy
    // Image files linked to the material (absolute paths, empty when none)
    QString texBase;        // base colour (sRGB)
    QString texNormal;      // tangent space normal map
    QString texRoughness;   // grayscale roughness map

    bool glassTinted = false;                // see-through glass with a privacy tint (side / rear windows)
    bool lamp = false;                       // head / tail lamp: glows in render mode
};
