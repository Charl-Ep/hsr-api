# Model rendering

`hksr/unity/VisualObjects.hpp` provides standalone GameObject construction, activation, cloning, naming (`SetName`), hierarchy parenting (`ParentTransform`), typed Unity object resolution (`VisualObjectType`, `ResolveVisualObjectType`, `AllocateVisualObject`), and component access. `LocalAssetBundle::Bind` prepares local bundle loading once and returns independent lease owners. Model adoption is provided through `hksr/model/ArtAdmission.hpp`.

`PresentationContext::Resources()` exposes `ObjectResources()` for independent GC roots, asset leases and Unity instance ownership, and `Renderers()` for renderer reference updates. Check `CanOverrideMesh`, `CanOverrideMaterials` or `CanOverrideBones` for the specific read/write pair used.

## Actor rendering

`PresentationContext::CreateActorRendering` binds a current owned actor, world, model and Art. Prepare the presentation context once, use the client on its engine thread, and call `Close` before releasing it.

| Operation | Contract |
|---|---|
| `Renderers(node)` | Current descendant renderer masks. An empty node selects the model root; a named node uses `AttachPointMapping`. |
| `Mask(snapshot, value)` | Writes the exact observed renderer in the same model epoch. |
| `Outline()` | Captures the current `CharacterEffect` extra add/remove lists. |
| `NamedRenderer(name)` | Resolves the official model renderer cache. |
| `SetOutline(snapshot, add, remove)` | Replaces both extra-target lists through the official setter. |
| `Visible(key, false)` | Adds a private rendering-only hide request. |
| `Visible(key, true)` | Removes that key only. |

Missing components return an empty observation; native observation failures throw. Writes distinguish `Applied`, `Retired` and `Failed` (a failed write may be partial). Mask and outline setters mutate shared model state, so consumers coordinate overlapping contributions and restore them before model replacement. Visibility keys affect rendering only; `Close` withdraws remaining keys and releases managed references.

## Private material consumers

`ModelServices::CreateMaterialConsumerDrain()` creates an independent drain observer for one model incarnation. `Arm` roots the exact Art, renderer and owned material/texture inputs. When both `owned_materials` and `owned_texture_uses` are empty (for example, template materials reused unmodified), `Observe` completes immediately as `Clear`.

When private materials or textures are owned, capture current consumers synchronously before restoring renderer references at model release, then call `Observe` after that callback returns. The adapter inspects the entity's material caches and shader-transition subtree without mutating global shader caches or refcounts. `Clear` permits native retirement; `Retained` and `Unknown` keep owners alive with diagnostics. `CloseUnsubmitted` is valid only when private inputs were never offered to official consumers. Call `Close` until complete; destructors perform no engine calls.

## Secondary motion and segment contact

`ModelServices::CreateSecondaryMotion` supplies a single-use `ArtSecondaryMotion` builder for an inactive private Art hierarchy before supply:

- `Prepare(private_art, input)` creates authored transform nodes, colliders, linear `SpringBone` chains and `SpringManager` table rows. When chains reference existing profiles or collider anchors, original manager entries are preserved; when all chains and colliders are self-contained authored definitions, existing template spring arrays are replaced cleanly.
- `ConfigureSimulation(options)` enables optional post-activation behavior (`always_enabled`, `detach_look_at_hair`, `use_authored_pose`, and `SecondaryMotionMode::Coupled` or `Standalone`).
- `ResetAfterPlacement()` restores authored rest rotations and rebuilds native spring history after world placement or teleportation.
- `BindPostUpdate(targets, callback, report)` and `ClearPostUpdate()` attach an optional post-update pose hook for downstream bone adjustments.

On failure during preparation, retire the entire unsupplied Art and finish `Close()` before discarding the builder. Modifying an already active official Art is unsupported, and failure of this optional service does not disable independent model services.

`hksr/model/SegmentContact.hpp` provides pure-math capsule-segment contact solving (`SolveSegmentContact`) usable inside post-update hooks to keep bone segments outside body capsules.
