# Textures

Supported formats: `.png`, `.jpg`/`.jpeg`, `.tga`, `.bmp`, `.psd`, `.gif`,
`.hdr`. Textures get mipmaps automatically.

Images can be up to 16384 pixels per side and 512 MiB once decoded (4 bytes per
pixel, 16 for `.hdr`), for example 16384×8192, or 8192×4096 for `.hdr`. All
textures loaded in one session can together take half of the computer's memory
decoded, but always at least 4 GiB, which is 64 images of 4096×4096.
Images over a limit are not loaded, and the Console names the file.

## Putting a texture on an object

1. Copy the image under `Assets/`, for example `Assets/Images/Wood.png`.
2. Select the object and look at its **Material** component in the Inspector.
3. Drag `Wood.png` from the Content Browser onto the **u_Albedo** texture slot.
4. Set the **UseAlbedoMap** parameter to `1`.
5. Click **Save Material**.

Each texture slot of Ray's PBR material has a matching *Use…Map* switch. The
switch is what tells the shader to read the slot, so it must be `1`:

| Slot           | Switch             | Contents |
| -------------- | ------------------ | -------- |
| `u_Albedo`     | `UseAlbedoMap`     | Base colour (RGB) |
| `u_Normal`     | `UseNormalMap`     | Tangent-space normal map |
| `u_MetalRough` | `UseMetalRoughMap` | glTF-style ORM: R = occlusion, G = roughness, B = metallic |
| `u_Emissive`   | `UseEmissiveMap`   | Emitted light (RGB) |

## Colour vs. data textures

Colour images (albedo, emissive) must be decoded from sRGB, while data images
(normals, roughness, masks) must not. Echelon decides **from the file name**.
A file is treated as linear **data** if its name contains any of:

`normal`, `_norm`, `_nrm`, `_n.`, `roughness`, `_rough`, `_r.`, `metallic`,
`metalness`, `_metal`, `_m.`, `specular`, `_spec`, `_ao`, `occlusion`, `height`,
`_disp`, `displacement`, `bump`, `mask`, `_data`, `_linear`, `_orm`

Everything else is treated as **sRGB colour**. Name your files accordingly, for
example `Brick_Albedo.png`, `Brick_Normal.png` and `Brick_ORM.png`. If a normal
map makes lighting look odd, check that its name matches one of these.
