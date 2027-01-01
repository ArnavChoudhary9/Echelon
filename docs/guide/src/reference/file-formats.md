# File Format Cheat Sheet

All Echelon files are YAML. Paths inside them are relative to the project's
`Assets/` folder unless noted.

## `Version:`

Saved files carry a top-level `Version: 1`, the number of the file format (not
of the engine; the examples below leave it out). A file without it is from
0.1.0 and loads as before. A file with a higher number, from a newer Echelon,
loads with a warning, and is copied to `<name>.bak` before being saved over,
because saving drops what this version doesn't know. A scene with scripts is
`Version: 2`, so that 0.1.x warns and keeps a copy instead of dropping them.

## `.ehproj`

```yaml
Project:
  Name: MyGame
  StartScene: Default.ehscene     # relative to Scenes/
  Renderer: Ray                   # optional: a folder name in Renderers/
```

## `.ehinput`

`Assets/Input.ehinput`, the project's [input actions](../editor/input-actions.md), where every key is
described. The Input panel writes this file, and does not keep comments.

```yaml
Version: 1
Actions:
  - Name: Jump
    Type: Button                  # Button, Axis1 or Axis2
    Bindings:
      - {Input: Space}            # As, DeadZone, Sensitivity, Invert, Trigger, Time are optional
      - {Input: GamepadA}
```

## `.ehscene`

```yaml
Scene: Level 1
Entities:
  - IDComponent:        { ID: <uuid> }
    TagComponent:       { Tag: Player }
    TransformComponent: { Position: [0, 0, 0], Rotation: [0, 0, 0], Scale: [1, 1, 1] }
    RelationshipComponent: { Parent: ~, Children: [] }
    MeshComponent:      { MeshSource: Meshes/Player.obj }
    MaterialComponent:  { MaterialSource: Materials/Player.ehmaterial }
    CameraComponent:
      Primary: true
      FixedAspect: false
      ProjectionType: 0            # 0 perspective, 1 orthographic
      FOV: 55
      NearClip: 0.1
      FarClip: 1000
      OrthoSize: 10
      OrthoNear: -1
      OrthoFar: 1
    LightComponent:
      Type: 0                      # 0 directional, 1 point, 2 spot
      Color: [1, 1, 1]
      Intensity: 2.5
      Range: 10
      InnerAngle: 25
      OuterAngle: 35
      CastsShadows: true
      ShadowBias: 0.0015
      Enabled: true
    ScriptComponent:               # makes the scene Version: 2
      Scripts:
        - ScriptHandle: ""         # the asset's handle; if empty or unknown, ScriptSource is used
          ScriptSource: Scripts/Player.as
          Fields:                  # only the values changed in the Inspector
            - { Name: speed, Type: float, Value: 8 }
            - { Name: target, Type: Entity, Value: <uuid> }
            - { Name: paint, Type: Material, Value: Materials/Gold.ehmaterial }   # or a handle
```

## `.as`

Scripts are plain text [AngelScript](../scripting/writing-scripts.md), one class that runs per
file, anywhere under `Assets/` (the editor makes them in `Assets/Scripts/`).

## `.ehmaterial`

```yaml
Material:
  Renderer: Ray                    # whose material this is; left out means Ray
  Template: PBR.ehmaterialtype
  Transparent: false
  AutoEmissive: true               # optional, written by the editor: Emissive was turned white for an emissive map
  Params:
    BaseColor: { Type: Float4, Value: [1, 1, 1, 1] }
    Roughness: { Type: Float,  Value: [0.5] }
  Textures:
    u_Albedo: Images/Wood.png
```

## `.ehmaterialtype`

```yaml
MaterialTemplate:
  Shader: Shaders/MyShader.slang   # or shader:PBR.slang
  Cull: Back                       # None | Front | Back | FrontAndBack
  Winding: CCW                     # CCW | CW
  DepthTest: true
  DepthWrite: true
  Topology: TriangleList           # TriangleList | TriangleStrip | LineList | LineStrip | PointList
  Params:
    BaseColor: { Type: Float4, Default: [0.8, 0.8, 0.8, 1], Ui: Color }
  Textures:
    u_Albedo: ""
```

Parameter types: `Float`, `Float2`, `Float3`, `Float4`, `Int`, `Mat4`.

## `.ehpipeline`

```yaml
RenderPipeline:
  resources:
    - { name: hdr, format: RGBA16_FLOAT, size: swapchain, scale: 1.0 }
    - { name: small, format: RGBA8_UNORM, size: fixed, width: 640, height: 360 }
  passes:
    - name: forward
      type: graphics                # graphics | fullscreen | compute
      enabled: true
      samples: 4
      shader: ""                    # optional override shader for graphics passes
      color: [ { resource: hdr, load: clear, store: store, clear: [0, 0, 0, 1] } ]
      depth: { resource: depth, load: clear, store: dontcare, clear: { depth: 1.0, stencil: 0 } }
    - name: post
      type: fullscreen
      shader: Tonemap.slang
      inputs: [ { resource: hdr, binding: 0 } ]
      color:  [ { resource: "$backbuffer", load: dontcare, store: store } ]
    - name: blur
      type: compute
      shader: Shaders/Blur.slang
      inputs:
        - { resource: hdr,   binding: 0 }
        - { resource: small, binding: 1, storage: true }
      groups: [80, 45, 1]
```

## `.meta`

Written automatically next to every asset. Commit these; don't edit them.

```yaml
Handle: 6ef0fa11-5a10-4d58-991b-63778d628988
Type: Material
```
