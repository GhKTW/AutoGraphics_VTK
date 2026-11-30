#include "render/ProceduralTextures.h"

#include <algorithm>
#include <cmath>

#include <vtkFloatArray.h>
#include <vtkImageData.h>
#include <vtkPointData.h>

namespace
{
constexpr double kPi = 3.14159265358979323846;

double clamp01(double x) { return std::min(1.0, std::max(0.0, x)); }
double smoothstep(double a, double b, double x)
{
    const double t = clamp01((x - a) / (b - a));
    return t * t * (3.0 - 2.0 * t);
}
double mix(double a, double b, double t) { return a + (b - a) * t; }

struct Vec3
{
    double x, y, z;
};
double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
}

namespace ProceduralTextures
{
vtkSmartPointer<vtkImageData> environmentImage(double sunAzimuthDeg, double sunElevationDeg, bool studio, bool pathTracing, double dome)
{
    const int W = 1024, H = 512;
    auto image = vtkSmartPointer<vtkImageData>::New();
    image->SetDimensions(W, H, 1);

    auto scalars = vtkSmartPointer<vtkFloatArray>::New();
    scalars->SetNumberOfComponents(3);
    scalars->SetNumberOfTuples(static_cast<vtkIdType>(W) * H);
    scalars->SetName("RGB");

    const double sunAz = sunAzimuthDeg * kPi / 180.0;
    const double sunEl = sunElevationDeg * kPi / 180.0;
    const Vec3 sunDir{std::cos(sunEl) * std::cos(sunAz), std::cos(sunEl) * std::sin(sunAz), std::sin(sunEl)};

    for (int j = 0; j < H; ++j)
    {
        // row 0 is the bottom of the image (VTK convention) -> looking down
        const double el = (static_cast<double>(j) + 0.5) / H * kPi - kPi / 2.0;
        for (int i = 0; i < W; ++i)
        {
            const double az = (static_cast<double>(i) + 0.5) / W * 2.0 * kPi - kPi;
            const Vec3 dir{std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)};

            double r, g, b;
            if (studio)
            {
                // dark showroom: dim walls with a faint glow around the horizon
                const double t = (el + kPi / 2.0) / kPi;
                const double horizon = std::exp(-std::pow(el / 0.22, 2.0)) * 0.05;
                r = mix(0.035, 0.055, t) + horizon;
                g = mix(0.035, 0.055, t) + horizon;
                b = mix(0.040, 0.065, t) + horizon * 1.15;
                // soft overhead dome: gives glossy paint and black trim something to mirror
                const double d = dome * 0.55 * smoothstep(0.05, 1.1, el);
                r += d;
                g += d * 0.99;
                b += d * 0.97;
            }
            else
            {
                if (el >= 0.0)
                {
                    const double t = std::pow(clamp01(el / (kPi / 2.0)), 0.55);
                    r = mix(0.80, 0.30, t);
                    g = mix(0.85, 0.46, t);
                    b = mix(0.92, 0.74, t);
                }
                else
                {
                    const double t = clamp01(-el / (kPi / 5.0));
                    const double k = std::pow(t, 0.6);
                    r = mix(0.78, 0.60, k);
                    g = mix(0.84, 0.64, k);
                    b = mix(0.93, 0.70, k);
                }

                const double c = std::max(0.0, dot(dir, sunDir));
                const double outer = (pathTracing ? 2.6 : 1.2) * kPi / 180.0;
                const double inner = (pathTracing ? 1.7 : 0.5) * kPi / 180.0;
                const double disc = smoothstep(std::cos(outer), std::cos(inner), c);
                const double glow = std::pow(c, 64.0) * 2.0 + std::pow(c, 8.0) * 0.25;
                const double power = pathTracing ? 520.0 : 30.0;
                r += disc * power + glow * 1.0;
                g += disc * power * 0.93 + glow * 0.95;
                b += disc * power * 0.80 + glow * 0.8;
            }

            const vtkIdType idx = static_cast<vtkIdType>(j) * W + i;
            scalars->SetTuple3(idx, r, g, b);
        }
    }

    image->GetPointData()->SetScalars(scalars);
    return image;
}
}
