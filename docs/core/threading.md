# Threads

One thread runs the frame, and the systems run on it one after another. The other cores help in two ways: they take a share of a long loop, and they do slow work beside the game, such as reading a file. Read this page before you write code that runs on another thread.

The engine has one thread pool, which is vkmPlatform's. How it cuts a loop, how many workers it starts and how an exception comes back are told there (`modules/vkmPlatform/docs/how-it-works.md`, Threads). In which order the systems run is [Stages](frame.md#stages).

## The pool

These are free functions in `vkm_platform/threading/thread_pool.h`. Engine code writes them with `Platform::` in front:

```cpp
parallelFor(entities.size(), [&](size_t i) {
    cull(entities[i]);
});
```

- **`parallelFor(count, fn)`** runs a loop, and returns when the whole loop is done. The calling thread starts alone and times the items, and shares the rest with the other cores once that outlasts waking them. A loop of one or two items it runs alone. `parallelFor(count, grain, fn)` hands out pieces of `grain` items at once, for items known to be heavy, such as a row of a texture.
- **`addBatch(batch, count)`** starts such a loop early, and **`waitForBatch(batch)`** waits for it later. The frame does something else in between. A batch holds one of the pool's slots from the first call to the second, even when its work is over. A batch that finds no free slot runs only on the thread that waits for it. So wait for every batch that you are done with. One that nobody waited for waits as it is destroyed.
- **`addTask(task)`** starts work that nobody waits for, so the task must report its own errors. It holds everything it reads, as a copy or shared. It touches nothing that the frame owns: not the `ResourceManager`, not the `EventBus`, not the storage of a `Scene`. It may still run when its `Engine` is gone. Where the system starts no thread, it runs before `addTask` returns, so it may wait neither for its caller nor for a lock that its caller holds.
- **`runQueued()`** runs one piece of what the pool has queued, on the thread that calls it. It is for a thread that would otherwise sleep while it waits. The frame's thread never calls it, as a task takes as long as it takes.
- **`startPool(workers)`** sets the size of the pool, before its first use. `vkm_cook` calls it, as it has the whole machine for one job: it starts a worker for each logical CPU but one, as its own thread works too. The other programs keep the default, one worker fewer than the processor has cores, and at least one. `startPool(0)` makes the pool without workers: every loop and batch runs on the thread that calls it, in the order of its indices, and the tasks on one thread of their own. `workerCount()` counts only the threads that share loops.
- **`shutdownPool()`** ends the pool, once, as the program ends. `runProgram` and `runCaught` (`app/host_boot.h`) call it when the program's work is over and its `Engine` is gone, and a program that loaded a gameplay module unloads it only after that (`runHost`).

## The rules

- **The body of a parallel loop writes only what belongs to its own index**, or scratch memory of its thread that was made large enough before. What the threads made is merged after the loop, in the order of the index. So the result is the same on any number of threads.
- **The body of a parallel loop never changes the scene's structure, and sends no event.** It creates and destroys no entity, and adds and removes no component. It collects what to do, and the frame's thread does it after the loop. A build with asserts stops at such a call on a thread of the pool, but not in the share of the loop that the calling thread runs itself.
- **Only the main thread calls OpenGL.** The workers decode, and the frame uploads.
- **What a task made comes back to the main thread before the game sees it.** A decoded asset goes into the `AsyncLoadQueue`, and `AsyncLoaderSystem` puts it into the assets. One whose asset was replaced meanwhile is dropped.
- **A game gives the pool a batch, and never a task.** It waits for the batch when the work is done, and the batch waits by itself as its behavior goes ([Work beside the frame](../script/using.md#work-beside-the-frame)). A reload unloads the game's module while the pool runs on. When either wait returns, every worker has left the batch's code. A task gives no such promise: the worker destroys the task after it has run, and is still in the module's code then. When a program ends, the pool ends before the module goes, so a task that is running there is waited for.
- **`thread_local` scratch memory stands in a `.cpp`, in an anonymous namespace**, and never in an engine header. A gameplay module that includes such a header gets a copy of it. If that copy has a destructor, the system keeps the module in memory, and every script reload leaks the old one.

## Who uses it

| What runs on it | How |
|---|---|
| The loops of `VisibilitySystem`, `HierarchySystem`, `AnimationSystem`, `SkeletalAnimationSystem` and `ParticleSystem`, the physics' search for contacts (its narrowphase) and its islands, the bodies drawn between ticks (`DrawnAhead`), each emitter's billboards (`RenderView::build`), the decals compared with the scene (`DecalTable`), the keys the opaque draws are sorted by (`GLInstanceBatcher`), and in the cook a font's glyphs, a texture's blocks and the meshes unwrapped for baked light | `parallelFor` |
| The shadow casters that each shadow tile sees | a batch: `GLShadowPlan::cullCasters` starts it, and `GLShadowPlan::finishCull` waits for it as the shadow pass begins |
| The particles' order, one blend per index | a batch: `GLParticlePass::prepare` starts it as the backend begins to draw the world, and the frame's first draw of particles waits for it |
| The reading of assets and scenes, the triangles of mesh colliders, a terrain's chunks and plants, the waves of the next tick, a screenshot's file, the previews that the editor keeps on disk, a saved file on its way from the system's memory to the disk | tasks |
| The loads that a program waits for, as `vkm_cook` does | `awaitAsyncLoads` runs queued tasks with `runQueued` while it waits |

A terrain's chunks and plants are work ahead of need. The frame's thread copies what such a task reads, and publishes what it made, a little in each frame ([Work ahead of need](work-ahead-of-need.md)).
