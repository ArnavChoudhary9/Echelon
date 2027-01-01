# The Sample Game

The [sample project](../getting-started/launching.md) is a small game: you are the monkey, and the
five spheres are yours to collect.

1. Open the sample project and press **Play**.
2. **Click the viewport** so it gets the keyboard.
3. Move with **W A S D** or a controller's left stick.

The spot light follows you, flashes in the colour of each sphere you pick up, and puts on a show
when you have all five. The Console counts for you. Press **Stop** (`Ctrl+P`) to put it all back.

In [the runner](../shipping/runner.md):

```bash
./bin/Release-linux-x86_64/EchelonRunner/EchelonRunner DefaultProject
```

## The scripts

All in `Assets/Scripts/`:

| File | On | Does |
| ---- | -- | ---- |
| `Player.as` | Monkey | Movement, and counting from events |
| `Collectible.as` | each sphere | Bobs, and is picked up when the monkey is near |
| `Lamp.as` | Spot | Follows the monkey and reacts to events |

`Player.as` moves by the `Move` [action](../editor/input-actions.md), from `Assets/Input.ehinput`: add
your own keys in [the Input panel](../editor/input-actions.md#the-input-panel).

Try changing `speed` in the Inspector, or edit `Lamp.as` while the game runs.
