# Materials

Every value and every map that the file of a material may hold. Look here when you write one by hand. The editor makes one with **New** in the Assets window, and shows the same values.

<!-- Made from the code by tests/docs/reference.py. Do not edit this page: change the code it reads, then run the script again. -->

A material is a `.material` file under `assets/`: a JSON object with the values below by name. A value that it leaves out has its default. So this is a whole material:

```json
{"albedo": [0.8, 0.1, 0.1, 1.0], "roughness": 0.3, "textures": {"normal": "assets/dents.png"}}
```

The colors are linear, as in glTF: the middle gray of a picture, 128 of 255, is about 0.22 here. The code has the same values in `MaterialAsset` (`resource/asset/material_asset.h`).

## Values

| Name | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `type` | `MaterialType` | `MaterialType::Opaque` | Opaque, Transparent, Unlit, AlphaMask | Transparent blends by the albedo's alpha, AlphaMask cuts holes by it, and Unlit shows the color without any light on it |
| `alphaCutoff` | `float` | `0.5` | 0 to 1 | Fragments with albedo alpha below it are dropped: foliage, leaves |
| `doubleSided` | `bool` | `false` |  | A back face draws too, lit as its own: cloth, leaves, single-plane cards |
| `albedo` | `glm::vec4` | `{1,1,1,1}` |  | Base color, and opacity in alpha, which a Transparent one blends by |
| `metallic` | `float` | `0` | 0 to 1 | Metalness, 0 dielectric to 1 metal, multiplying its map |
| `roughness` | `float` | `0.5` | 0 to 1 | Roughness, 0 smooth to 1 rough, multiplying its map |
| `ior` | `float` | `1.5` | 1 to 3 | How strongly it reflects head-on: 1.0 air, 1.33 water, 1.5 glass, 2.4 diamond |
| `ao` | `float` | `1` | 0 to 1 | Occlusion over the whole material, 0 occluded to 1 open: it dims indirect light, and direct at grazing angles |
| `normalScale` | `float` | `1` | 0 to 5 | How far the normal map bends the surface: 0 flat, 1 as authored |
| `emission` | `glm::vec3` | `{0,0,0}` |  | Light the material gives off on its own |
| `emissiveStrength` | `float` | `1` | 0 to 64 | HDR multiplier on the emission color; this is what drives bloom |
| `clearcoat` | `float` | `0` | 0 to 1 | How much of a gloss layer lies over the base, dimming it: 0 none, 1 full |
| `clearcoatRoughness` | `float` | `0` | 0 to 1 | Roughness of the coat alone; the layer under it keeps its own |
| `sheenColor` | `glm::vec3` | `{0,0,0}` |  | A soft sheen's tint, for cloth and velvet; black is none |
| `sheenRoughness` | `float` | `0.3` | 0 to 1 | How far round from the rim the sheen spreads |
| `subsurface` | `float` | `0` | 0 to 1 | How much light enters and leaves somewhere else: skin, wax, leaves |
| `subsurfaceColor` | `glm::vec3` | `{1,1,1}` |  | Color light picks up on its way back out |
| `transmission` | `float` | `0` | 0 to 1 | How much light passes through instead of scattering off: 0 none, 1 glass. Only a Transparent material is seen through |
| `thicknessFactor` | `float` | `0` | 0 to 100 | Volume thickness, meters; 0 is thin-walled, and neither bends nor absorbs light |
| `attenuationDistance` | `float` | `1` | 0.0001 to 1000 | Meters in which white light turns the absorption color |
| `attenuationColor` | `glm::vec3` | `{1,1,1}` |  | What white light turns into over one absorption distance (white = clear) |
| `uvScale` | `glm::vec2` | `{1, 1}` | -10000 to 10000 | Repeats of the maps across the UVs, per axis; the texture must wrap |
| `uvOffset` | `glm::vec2` | `{0, 0}` | -10000 to 10000 | How far the maps slide, in repeats |
| `boxMapping` | `float` | `0` | 0 to 1000 | Meters one repeat spans off the object's drawn box, counted from the world's origin where it never moves; 0 reads the UVs |
| `sway` | `float` | `0` | 0 to 2 | How far the wind bends what stands on its own foot: 0 not at all, 0.04 a tree, 0.8 grass. Every part of one plant takes the same |

## Maps

`textures` names the images, each by its path in the project. A value above multiplies its map.

| Name | The image holds |
|---|---|
| `albedo` | colors |
| `normal` | the direction of the surface |
| `metallicRoughness` | numbers |
| `metallic` | numbers |
| `roughness` | numbers |
| `ao` | numbers |
| `aoMetallicRoughness` | numbers |
| `emission` | colors |
| `clearcoat` | numbers |
| `transmission` | numbers |

A `metallicRoughness` map has the roughness in green and the metalness in blue, as in glTF, and an `aoMetallicRoughness` map has the occlusion in red as well. Each other map of numbers is read from its red channel.
