# EnTT bridge (osgVerseScript)

This directory contains the thin C++ bridge that lets osgVerse games use EnTT 3.16.0
without hiding EnTT's own API.

## Layout and build rules

- `3rdparty/entt/include/entt/`: vendored EnTT 3.16.0 headers (MIT, see `3rdparty/entt/LICENSE`).
- EnTT headers are part of the `osgVerseDependency` 3rdparty tree. The root
  `CMakeLists.txt` adds `3rdparty/entt/include` to the global include path only when
  `VERSE_SUPPORT_CPP17=ON`; there is no separate EnTT target.
- `script/EnttBridge.h/.cpp`: reusable components, `EnttWorld` and `EnttScript`.
  Compiled only when `VERSE_SUPPORT_CPP17=ON`.
- `applications/game_tetris`: reference game (`osgVerse_Game_Tetris3D`), also C++17-only.

In a C++14 build (`VERSE_SUPPORT_CPP17=OFF`) the EnTT target, the bridge and the game
are all skipped. Never include `<entt/...>` from a core engine header; put C++17-only
code in a game, an optional module, or behind the same CMake guard.

## What the bridge provides

- `TransformComponent` / `SceneNodeComponent` / `NameComponent`: reusable OSG-facing
  components. `SceneNodeComponent` stores `osg::ref_ptr<osg::Node>`, never a raw pointer.
- `EnttWorld`: wraps `entt::registry` and `entt::dispatcher` without hiding them
  (`world.registry()` returns the real registry). Adds `create/destroy/find/name`,
  `add<T>()`, `get<T>()`, `has<T>()`, `remove<T>()`, `view<Ts...>()`,
  `addSceneNode()` and `syncSceneNodes()`.
- `EnttScript`: a `ScriptBase` adapter so JSON/Python tools can create named entities
  and scene nodes (`create("scene_node", {"name": ..., "position": "x,y,z"})`).
- `syncSceneNodes()` is the only OSG-specific system: it writes `TransformComponent`
  into `osg::MatrixTransform` nodes and attaches orphan nodes to the world root.
  Call it once per frame before `viewer.frame()`.

## Porting workflow for a new game or engine component

1. **Define components next to the game** (e.g. `applications/game_tetris/TetrisComponents.h`).
   Keep them plain aggregates: POD values plus `osg::ref_ptr` for OSG objects. Reusable
   components that more than one game needs belong in `EnttBridge.h`.
2. **Create entities through `EnttWorld`**, not through a private registry copy:
   `Entity e = world.addSceneNode(createMyNode(), "name"); world.add<MyComponent>(e, ...);`
3. **Write systems as free functions or member functions** that take `EnttWorld&` and
   iterate `world.view<...>()`. Systems must not store pointers to components across
   frames: EnTT moves components when pools are compacted. Use entity handles instead.
4. **Bridge to OSG once per frame**: update `TransformComponent` in your systems, then
   call `world.syncSceneNodes()`. Put UI in `HeadUpDisplayCanvas` (or ImGui) and keep it
   outside the registry unless it is really gameplay state.
5. **Expose to scripts only the stable surface**: add a command to `EnttScript::create`
   or subclass it; component structs should not be duplicated in script bindings.
6. **Verify both configurations**: configure with `VERSE_SUPPORT_CPP17=ON` and build the
   game, then configure with `OFF` and confirm the EnTT include path/bridge/game disappear.
   Rendering changes must be checked with `--agent --agent-frames N --agent-size W H`
   screenshots, not only by compiling.

## Compatibility caveats

- If a system needs stable component addresses, use EnTT's `in_place_delete` component
  trait, but do not combine it with `registry.group<>()` (EnTT documents them as
  incompatible). The reference game deliberately uses views only.
- EnTT has no job/system scheduler. Use osgVerse/osg threading (e.g. `marl`) if a game
  needs parallel systems; `registry` is not thread-safe by default (`ENTT_USE_ATOMIC`
  only makes entity IDs atomic).
- EnTT 4.x requires C++20; this tree vendors the 3.x line (C++17). Do not upgrade in
  place without reintroducing the C++14 build guard and re-checking all game code.

## Reference implementation

`applications/game_tetris/` is a complete small example: 6×6×12 board, seven pieces,
gravity / hard drop / three-axis rotation / layer clear / scoring, one entity per cube,
`HeadUpDisplayCanvas` HUD, `StandardPipelineViewer` rendering and agent-mode screenshots.
