# Jobs

Every kind of work that the engine does a little at a time, before anything needs it: assets sent to the graphics card, light baked, ground built. Each place in the frame that has such work keeps its jobs in one list, called a lane, and the lanes share one budget a frame. Look here for a job's name as the profiler shows it, and for what goes before what.

<!-- Made from the code by tests/docs/reference.py. Do not edit this page: change the code it reads, then run the script again. -->

A lane runs its jobs from the lowest priority number to the highest. Jobs with the same number take turns at going first. The last column is the first sentence of the code's own comment.

## Editor: m_lane

Added in `src/backend/opengl/editor/gl_studio.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `Editor/Studio` | The painting of the room, once its image is read, then the next step of its convolution. |

## Render: m_programLane

Added in `src/backend/opengl/gl_backend.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `Render/Programs` | A program to start or to check. |

## Render: m_imageLane

Added in `src/backend/opengl/gl_backend.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `Render/Images` | The next piece of an image the splash or the loading screen draws (GLNamedImage::next()). |

## Render: m_assetLane

Added in `src/backend/opengl/gl_backend.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `Render/Spent` | The oldest texture out of use that is due to be freed, in its texels; none where this frame freed one. |
| 2 | `Render/Fills` | The fills job's next piece: of a layered material's arrays or the decal arrays, the one whose layer was filled longest ago (nextFill()). |
| 2 | `Render/Uploads` | The uploads job's next piece: of a page that is due (growth()), else of the asset first in the queue, a mesh, a texture, a material or a font. |

## Render: m_lane

Added in `src/backend/opengl/gl_backend.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `Render/Columns` | One column of object copies past FILL_MARK to make room for ahead (GLObjectBuffer::grow()). |
| 1 | `Render/Clouds` | The next piece: a slice of the noise that the clouds are made of, or a tile of the dome under way; none while the sky shows them as they are. |
| 1 | `Render/Sky` | The next step of the sky's bake under way; none while none is. |
| 1 | `Render/Snow` | The next piece, in tiles, of the ground under the snow (GLSnow::next()). |
| 3 | `Render/Objects` | The next piece, in objects, of what the world's copies lack (GLObjectBuffer::written()). |
| 3 | `Render/Places` | The next piece, in objects, of what the world's lightmaps have not placed (GLLightmaps::written()). |
| 3 | `Render/StandIns` | The stand-ins' next slice while they are owed (GLStandIns::slice()). |
| 3 | `Render/Warming` | The warming's next slice (GLWarming::slice()), in its stage. |

## Render: m_bakeLane

Added in `src/backend/opengl/gl_backend.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `Render/Lightmaps` | The lightmaps' next piece (GLLightmapBaker::next()). |
| 0 | `Render/Probes` | The probes' next piece (GLProbeManager::next()), once the volume is done (volumeDue()). |
| 0 | `Render/Volume` | The irradiance volume's next piece (GLIrradianceBaker::next()). |

## PreviewCache: m_lane

Added in `src/editor/preview/preview_cache.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `PreviewCache/Pictures` | The piece that spend() offers: a thumbnail asked of the disk, uploaded, drawn or painted, or the picture that plays. |

## SceneChange: m_lane

Added in `src/engine/core/frame/arrival/scene_change.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `SceneChange/Build` | The build job's next piece: a step of the load's scene, while one is left. |

## TerrainSystem: m_lane

Added in `src/engine/system/terrain/terrain_system.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `TerrainSystem/Pages` | The pages job's next piece: a page of the plants' space, while one is wanted. |
| 1 | `TerrainSystem/Chunks` | The chunks job's next piece: its oldest task to publish, else a due chunk to begin while it has room (hasRoom). |
| 2 | `TerrainSystem/Tiles` | The tiles job's next piece: its oldest task to publish, else tiles to look at while it has room and the plants' space has its pages. |

## VisibilitySystem: m_lane

Added in `src/engine/system/visibility/visibility_system.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `VisibilitySystem/Columns` | The columns job's next piece: a page of a column with room for fewer than m_ahead objects. |

## Net: m_spawnLane

Added in `app/engine.cpp`.

| Priority | Job | Its next piece |
|---|---|---|
| 0 | `Net/Spawns` | The next prefab that the server spawned and this client has to build, as a piece of the frame's work. |
