# Working with Scenes in C++

## Getting the scene

```cpp
auto project = Application::Get().GetProject();
Ref<Scene> scene = project->GetCurrentScene();
```

| Project call | Does |
| ------------ | ---- |
| `OpenScene("Level2.ehscene")` | Load a scene from `Scenes/` and make it current |
| `NewScene("Name")` | Start a new empty scene (written on first save) |
| `SaveScene()` | Write the current scene to its file |
| `SaveSceneAs("Levels/Boss.ehscene")` | Write it to a new path under `Scenes/` |

## Entities and components

```cpp
Entity ball = scene->AddEntity("Ball");          // has ID, Tag, Transform, Relationship

auto& tc = ball.GetComponent<TransformComponent>();
tc.Position = { 0.0f, 2.0f, 0.0f };
tc.Scale    = glm::vec3(0.5f);

ball.AddComponent<MeshComponent>().MeshSource = "Sphere";
ball.AddComponent<MaterialComponent>().MaterialSource = "Materials/Gold.ehmaterial";

auto& light = scene->AddEntity("Lamp").AddComponent<LightComponent>();
light.Type      = LightType::Point;
light.Intensity = 40.0f;

if (ball.HasComponent<MeshComponent>())
    ball.RemoveComponent<MeshComponent>();

scene->DestroyEntity(ball);                     // also destroys children
```

`AddComponent` asserts if the component already exists; `GetComponent` asserts
if it doesn't. Check with `HasComponent` first when you're not sure.

## Iterating

Scenes use [EnTT](https://github.com/skypjack/entt) underneath. To loop over all
entities with certain components:

```cpp
if (auto reg = scene->GetEntityRegistry().lock()) {
    for (auto [e, tc, mesh] : reg->view<TransformComponent, MeshComponent>().each()) {
        tc.Rotation.y += 45.0f * dt;             // spin every mesh
    }
}
```

Don't add or destroy entities **while iterating** a view. Collect them first,
then change them after the loop.

## Hierarchy and world transforms

`TransformComponent` is **local** (relative to the parent).

| Call | Does |
| ---- | ---- |
| `scene->SetParent(child, parent)` | Parent (keeps the *local* transform); returns `false` on a cycle |
| `scene->ReparentKeepingWorldTransform(child, parent)` | Parent without moving it visually |
| `scene->DetachFromParent(e)` | Move to the root |
| `scene->GetWorldTransform(e)` | World matrix |
| `scene->GetWorldTRS(e, pos, rotDeg, scale)` | World position / rotation / scale |
| `scene->IsAncestorOf(a, b)` | Is `a` above `b` in the tree? |
| `scene->FindEntityByUUID(id)` | Look up by permanent ID |

## Changing assets at runtime

Changing `MeshSource` or `MaterialSource` on a component after it has loaded
needs the component to re-resolve. Clear the old handle, reset `ResolveEpoch`
and call `Invalidate()`, as the editor does (for a mesh, also set `RuntimeMesh`
to `nullptr`):

```cpp
auto& mc = e.GetComponent<MaterialComponent>();
mc.MaterialSource = "Materials/Red.ehmaterial";
mc.MaterialHandle = UUID::Null();
mc.ResolveEpoch   = UINT64_MAX;
mc.Invalidate();
```
