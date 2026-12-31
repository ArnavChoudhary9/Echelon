# Lights, Shadows and Sky

## Adding lights

Add a **Light** component to any entity (**Add Component → Light**) and pick a
type:

| Type        | Think of it as | Uses position | Uses rotation |
| ----------- | -------------- | ------------- | ------------- |
| Directional | The sun        | no            | yes |
| Point       | A light bulb   | yes           | no  |
| Spot        | A torch / stage light | yes    | yes |

Lights shine along their local **−Z** axis. A Rotation of `-90, 0, 0` points
straight down. Lights inherit their parent's transform, so you can parent a
spot light to a moving object. A light's own **Z** rotation and scale do
not affect where it shines.

Field details are in the [Components Reference](../editor/components.md#light).

Lights are part of the scene, but what they do with it is the renderer's
business. The rest of this page describes **Ray**, the default renderer.

## Shadows

Shadows are on by default (**Casts Shadows**). The renderer draws one shadow
map **per light type**: the first directional, the first spot and the first
point light with *Casts Shadows* ticked. Other lights still light the scene but
cast no shadow. Untick *Casts Shadows* on lights where shadows don't matter,
so the right lights get them.

| Symptom | Fix |
| ------- | --- |
| Striped "acne" on lit surfaces | Increase **Shadow Bias** a little |
| Shadows float away from the object ("peter-panning") | Decrease **Shadow Bias** |
| Point-light shadows look wrong | Point lights use world-distance bias, so start around `0.05` |

## Ambient light and reflections

The renderer builds a procedural sky once at startup and uses it for **image-based
lighting**: soft ambient light from all directions, plus reflections on
smooth and metallic surfaces. This is why a metal sphere with roughness 0.1
looks reflective even with no lights pointing at it.

The sky is used for lighting only and isn't drawn as the background. The
background is the clear colour of the first pass in your
[render pipeline](pipeline.md).

## Exposure, bloom and tone mapping

Lighting is computed in HDR (values above 1 are allowed). The **HDR** preset
then:

1. extracts pixels brighter than ~1.0 into a **bloom** glow,
2. combines the glow with the image and applies a filmic **ACES tone map**,
3. converts the result to sRGB for the screen.

Very bright emissive materials (values above 1) glow because of this. To change
any of these steps, see [The Render Pipeline](pipeline.md).

## Anti-aliasing

The **HDR** preset uses **4× MSAA** on the main scene pass (`samples: 4`).
Lower it to `1` for speed or raise it for smoother edges.
