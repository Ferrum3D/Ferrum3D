# Lighting, shadows and transparency

How to place and configure lights is described in [Graphics components](../game-framework/graphics.md#lights). This page
explains how they are rendered.

## Units and exposure

Light uses physical units: lux for the sun, candela or lumen for local lights. Shading multiplies by the exposure of the view, so
that values fit in the color format. Shaders must apply the pre-exposure to everything that emits light, and passes that need
absolute luminance must divide by it.

Exposure is `2^(compensation - EV100) / 1.2`. Automatic exposure measures the scene color with a 64-bin histogram, before any
effect changes it. It ignores black pixels and a percentile at each end. The result is read back without blocking and
adapted over time on the CPU.

## Sun and sky

The sky follows the Hosek-Wilkie model. `Graphics::GlobalLightingSceneModule` computes its coefficients on the CPU when the
settings change, together with the color of the sun after its way through the atmosphere. At 120,000 lux the sun has its
physical brightness. Lower values dim both the sun and the sky.

Below the horizon both turn off. There is no night sky, no aerial perspective and no indirect light from the sky on
geometry.

## Local lights

`Graphics::LocalLightingSceneModule` keeps lights in a GPU table and uploads only the ones that changed. For each view it divides
the frustum into clusters: tiles of 32 by 32 pixels and 24 depth slices. Each cluster has a bit mask of the lights that
may reach it.

Deferred and forward shading use the same masks. Clusters cover the full depth, not just the visible surface, so
transparent surfaces can find their lights.

## Shadows

All shadowed lights share one atlas of virtual shadow pages. Pages are rendered when a visible surface requests them, and kept
while neither the light nor the geometry changes.

| Light | Maps |
|---|---|
| Sun | Eight clip levels around the camera by default, each covering twice the size of the previous |
| Spot light | One perspective map |
| Point light | Six, one for each cube face |

A view has at most 16 maps for local lights. If the lights need more, those that cover the most screen area win.

Shading traces a few short rays through the shadow map towards the light. The size of the light determines the width
of the penumbra, and temporal upscaling averages the noise. A screen space pass adds contact shadows of the sun
that are finer than a shadow texel.

The options are in `Graphics::Shadows::Settings`. The debug modes `shadow-level`, `shadow-page`, `shadow-factor` and
`local-shadow` show the result.

Pages of moving objects are drawn again every frame. That is why moving entities need the
[dynamic tag](../game-framework/transforms.md#using-transforms).

## Transparency

Transparent materials are drawn after deferred shading with weighted blended order-independent transparency. Objects
don't have to be sorted and may intersect, but the result for several layers is an approximation.

- They are culled against the opaque depth and don't write depth.
- They receive shadows, because their `ShadowPageMark` technique requests pages.
- They don't cast shadows. There is no refraction or transmission.
- They write a reactive mask that tells FSR3 to rely less on earlier frames.

## Upscaling

FSR3 renders at two thirds of the output resolution by default and runs before tonemapping. A render scale of 1 gives
antialiasing only. It is skipped for orthographic views and debug modes. Frame generation is not used.
