#pragma once

#include <QString>

// Which rendering techniques are active. The normal (move) view is the rasterized scene with
// post-processing; render mode additionally switches on ray tracing and depth of field
// (`raytrace` and `dof` are ignored outside render mode). The raster-only stand-ins
// (mirrored reflection, projected shadow, SSAO, FXAA) apply whenever ray tracing is not used.
struct RenderSettings
{
    bool pbr = true;          // physically based shading (metallic / roughness)
    bool coat = true;         // clear-coat layer on car paint (and polished floor)
    bool ibl = true;          // image based lighting from the environment image
    bool sky = true;          // environment image drawn as the background (skybox)
    bool floor = true;        // polished studio floor
    int floorColor = 0;       // 0 = white, 1 = black (plain colour, no texture)
    bool reflection = true;   // floor reflection (mirrored copy seen through the floor)
    bool shadows = true;      // projected soft shadow + contact shadow on the floor
    bool ssao = true;         // screen space ambient occlusion
    bool tone = true;         // filmic / ACES tone mapping
    bool fxaa = true;         // anti-aliasing
    bool dof = false;         // depth of field
    bool textures = true;     // image textures linked in the model file (colour / normal / roughness)
    bool glass = true;        // see-through glass: tinted windows, clear lamp lenses
    bool lamps = true;        // glowing head / tail lamps
    bool softboxes = true;    // studio: 4 soft boxes at the front / rear corners, aimed at the car
    bool raytrace = true;     // OSPRay path tracer (progressive); forced off when not built in
    int rtFrames = 16;        // frames accumulated by the path tracer
    bool post = true;         // cinematic post-processing: bloom, vignette, chromatic aberration, grade, grain
    double postStrength = 1.3;
    double postContrast = 0.6;   // S-curve of the post-processing grade (1 = old, stronger look)
    bool denoise = true;      // AI denoiser (Intel OIDN) applied to the finished path-traced image

    int env = 1;              // 0 = daylight sky, 1 = studio (corner soft boxes), 2 = HDR file
    double exposure = 1.45;
    // studio ceiling: linear lamp bars and a soft bright dome (seen only in reflections)
    double lampPower = 0.6;        // x reference brightness
    double lampHeight = 0.90;      // above the floor, fraction of the model size
    double dome = 1.0;             // x default dome brightness
    // studio soft boxes; positions are fractions of the model size
    double softboxPower = 0.55;    // x reference brightness
    double softboxDistance = 0.85; // horizontal distance from the car centre
    double softboxAngle = 40.0;    // degrees away from the car's length axis
    double softboxHeight = 0.60;   // above the floor
    double sunAzimuth = 40.0;     // degrees, direction the sun comes from
    double sunElevation = 50.0;   // degrees above the horizon

    // Sets a field by its short key. Returns false for unknown keys.
    bool set(const QString& key, double value);
};
