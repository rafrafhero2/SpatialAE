# \# CLAUDE.md

# \# SpatialAe Development Instructions

# 

# \## 1. Project Identity

# 

# SpatialAe is a professional native 3D editor designed specifically for Adobe After Effects workflows.

# 

# It provides a dedicated 3D workspace where editors can build, manipulate, animate, and control 3D scenes, especially cameras, before synchronizing supported changes back to After Effects.

# 

# SpatialAe is not intended to be a general-purpose Blender replacement.

# 

# Its purpose is to make 3D scene and camera workflows significantly easier for After Effects editors.

# 

# \### Product priorities

# 

# 1\. Accurate After Effects integration.

# 2\. Reliable coordinate and camera mathematics.

# 3\. Professional viewport interaction.

# 4\. Intuitive editor interface.

# 5\. Non-destructive animation workflows.

# 6\. Performance and stability.

# 7\. Maintainable architecture.

# 

# Do not sacrifice correctness for visual demonstrations.

# 

# \---

# 

# \## 2. Locked Architecture Decisions

# 

# These decisions have already been made.

# 

# \### Platform

# \- Windows only for the initial release.

# \- Do not introduce macOS or Linux support unless explicitly requested.

# \- Keep the architecture reasonably portable where doing so does not create unnecessary complexity.

# 

# \### Application

# \- Native C++ application.

# \- Qt 6.

# \- Qt Quick.

# \- QML.

# \- CMake.

# \- MSVC toolchain.

# 

# \### 3D viewport

# \- Qt Quick 3D.

# \- Use Qt's rendering infrastructure.

# \- Prefer built-in Qt functionality before implementing custom rendering systems.

# \- Custom C++ rendering extensions are allowed when genuinely necessary.

# 

# Do not replace Qt Quick 3D with Three.js, Electron, Unity, or another renderer without explicit approval.

# 

# \### After Effects integration

# Hybrid integration:

# 

# 1\. Native AEGP plugin is the primary integration.

# 2\. CEP and ExtendScript are fallback integration mechanisms.

# 

# The native application and the AEGP plugin are separate processes.

# 

# \### Prohibited legacy architecture

# The previous Electron architecture is no longer the project architecture.

# 

# Do not introduce:

# \- Electron.

# \- React.

# \- Vite.

# \- Three.js.

# \- Node.js application runtime.

# \- Browser-based application architecture.

# 

# Do not preserve old architectural decisions simply because they existed in previous planning documents.

# 

# \---

# 

# \## 3. Technology Responsibilities

# 

# \### C++ core

# 

# The C++ core owns the application's important logic.

# 

# It is responsible for:

# \- SceneData.

# \- Object hierarchy.

# \- Transform mathematics.

# \- Coordinate conversions.

# \- Camera mathematics.

# \- Animation representation.

# \- Keyframe sampling.

# \- Undo and redo.

# \- Synchronization.

# \- Serialization.

# \- Project state.

# \- IPC protocol.

# \- Validation and error handling.

# 

# Keep this layer independent of QML wherever practical.

# 

# \### Qt Quick and QML

# 

# QML owns presentation and user interaction.

# 

# It is responsible for:

# \- Layout.

# \- Panels.

# \- Toolbars.

# \- Menus.

# \- Inspector presentation.

# \- Timeline presentation.

# \- UI state.

# \- Visual transitions.

# \- User input.

# 

# Do not store authoritative scene data inside individual QML components.

# 

# Use clear C++ interfaces exposed to QML.

# 

# \### Qt Quick 3D

# 

# Qt Quick 3D owns the main viewport rendering foundation.

# 

# It is responsible for:

# \- Rendering scene geometry.

# \- Displaying cameras and lights.

# \- Rendering materials.

# \- Displaying the scene.

# \- Viewport camera visualization.

# \- Supporting custom geometry and scene items.

# 

# Editor-specific systems may require additional C++ logic:

# \- Selection.

# \- Picking.

# \- Transform gizmos.

# \- Overlays.

# \- Spline editing.

# \- Camera controls.

# \- Custom visualization.

# 

# Do not assume that a feature is supported just because a similar feature exists in Blender.

# 

# Investigate the Qt API and implement a tested solution.

# 

# \### After Effects AEGP plugin

# 

# The AEGP plugin is responsible for:

# \- Communicating with After Effects through supported SDK APIs.

# \- Reading relevant project and composition information.

# \- Reading supported layer properties.

# \- Reading supported camera and light information.

# \- Writing supported properties.

# \- Managing supported keyframe operations.

# \- Reporting errors.

# \- Communicating with the standalone SpatialAe application.

# 

# Follow Adobe SDK restrictions exactly.

# 

# \### CEP fallback

# 

# CEP and ExtendScript are only used where they provide capabilities that cannot be reliably achieved through the native AEGP path.

# 

# CEP must:

# \- Use the same protocol concepts.

# \- Use the same command definitions.

# \- Return normalized responses.

# \- Avoid duplicating scene logic.

# \- Be replaceable without rewriting the core.

# 

# Never create two independent integration systems with different data models.

# 

# \---

# 

# \## 4. Repository Architecture

# 

# Use a modular structure similar to:

# 

# ```text

# SpatialAe/

# ├── CLAUDE.md

# ├── CMakeLists.txt

# ├── README.md

# ├── docs/

# │   ├── architecture.md

# │   ├── coordinate-systems.md

# │   ├── ae-integration.md

# │   ├── ipc-protocol.md

# │   ├── scene-data.md

# │   ├── testing.md

# │   └── decisions/

# ├── app/

# │   ├── main.cpp

# │   ├── Application/

# │   └── Resources/

# ├── core/

# │   ├── Scene/

# │   ├── Math/

# │   ├── Camera/

# │   ├── Animation/

# │   ├── Undo/

# │   ├── Sync/

# │   ├── Serialization/

# │   └── Project/

# ├── viewport/

# │   ├── Scene/

# │   ├── Navigation/

# │   ├── Selection/

# │   ├── Gizmos/

# │   ├── Overlays/

# │   └── CameraControls/

# ├── ui/

# │   ├── qml/

# │   ├── Components/

# │   ├── Panels/

# │   ├── Theme/

# │   └── ViewModels/

# ├── integration/

# │   ├── protocol/

# │   ├── native/

# │   └── cep/

# ├── plugins/

# │   └── after-effects/

# │       ├── src/

# │       ├── include/

# │       └── resources/

# ├── tests/

# │   ├── unit/

# │   ├── integration/

# │   └── fixtures/

# └── scripts/

# ```

# 

# This is a suggested organization, not permission to restructure an existing repository blindly.

# 

# Inspect the current repository before making changes.

# 

# Keep modules small and responsibilities clear.

# 

# \---

# 

# \## 5. SceneData Architecture

# 

# SceneData is the authoritative scene representation inside SpatialAe.

# 

# It must support:

# 

# \- Stable object IDs.

# \- Object types.

# \- Cameras.

# \- Lights.

# \- Local transforms.

# \- World transforms.

# \- Parent-child hierarchy.

# \- Visibility.

# \- Lock state.

# \- Selection state.

# \- Animation data.

# \- Keyframe data.

# \- Synchronization metadata.

# \- Serialization.

# 

# Use stable identifiers rather than relying on object names.

# 

# Object names may change.

# 

# Never use display names as the primary identity of an After Effects layer.

# 

# Prevent circular parenting.

# 

# Validate references before modifying the hierarchy.

# 

# Keep scene data independent of the UI and renderer.

# 

# The renderer must consume scene state rather than becoming the source of truth.

# 

# \---

# 

# \## 6. Coordinate Mathematics

# 

# All coordinate conversion must be centralized.

# 

# Maintain documented conversion functions for:

# \- After Effects to SpatialAe.

# \- SpatialAe to After Effects.

# \- Local to world.

# \- World to local.

# \- Camera projection.

# \- Parent-child transformations.

# 

# Potential function names:

# 

# ```cpp

# aeToThreeMatrix()

# threeToAeMatrix()

# aeWorldMatrix()

# threeWorldMatrix()

# ```

# 

# The names can change if the implementation requires it.

# 

# The responsibilities cannot be scattered.

# 

# Document:

# \- Axis directions.

# \- Handedness.

# \- Units.

# \- Matrix conventions.

# \- Matrix multiplication order.

# \- Rotation order.

# \- Camera conventions.

# \- Composition dimensions.

# \- Pixel aspect ratio.

# 

# Write automated tests.

# 

# Required tests include:

# \- Identity.

# \- Translation.

# \- Rotation.

# \- Scale.

# \- Combined transforms.

# \- Nested parenting.

# \- Non-uniform scale.

# \- Round-trip conversion.

# \- Camera transforms.

# 

# Never fix coordinate problems with arbitrary visual offsets.

# 

# \---

# 

# \## 7. After Effects Integration

# 

# After Effects is the source of truth for the actual project.

# 

# SpatialAe maintains a synchronized representation.

# 

# \### AEGP

# 

# Use the official installed After Effects SDK.

# 

# Do not guess function names, suite availability, callback rules, or SDK compatibility.

# 

# Verify all APIs against the actual SDK headers and documentation.

# 

# Before implementing a capability:

# 1\. Find the relevant SDK API.

# 2\. Confirm it is available in the target SDK.

# 3\. Understand its threading and callback restrictions.

# 4\. Create a minimal test.

# 5\. Document the result.

# 

# Do not assume all properties can be read or written in the same way.

# 

# \### Capability tracking

# 

# Maintain a capability matrix for native and fallback integration.

# 

# Possible categories:

# \- Composition information.

# \- Layer enumeration.

# \- Layer identity.

# \- Transform properties.

# \- Parenting.

# \- Cameras.

# \- Lights.

# \- Keyframes.

# \- Interpolation.

# \- Expressions.

# \- Separated dimensions.

# \- Project changes.

# \- Undo behavior.

# 

# Each capability must be marked:

# \- Verified.

# \- Partially supported.

# \- Unsupported.

# \- Not tested.

# 

# Never describe an untested capability as implemented.

# 

# \### Data preservation

# 

# Never silently discard unsupported AE properties.

# 

# Never overwrite properties that SpatialAe did not intentionally modify.

# 

# Preserve expressions and existing animation whenever possible.

# 

# When an operation cannot preserve an original property, clearly explain the limitation before committing.

# 

# \### Transactions

# 

# Every write operation must:

# 1\. Validate the target.

# 2\. Validate the requested values.

# 3\. Check whether the target still exists.

# 4\. Apply the change through the correct integration adapter.

# 5\. Confirm the result.

# 6\. Update local synchronization state.

# 7\. Report failures.

# 

# A successful IPC response is not proof that After Effects successfully changed the project.

# 

# \---

# 

# \## 8. IPC Protocol

# 

# The standalone application and AEGP plugin communicate through local IPC.

# 

# Use Windows Named Pipes as the initial transport unless a technical requirement justifies another transport.

# 

# The protocol must include:

# \- Protocol version.

# \- Message type.

# \- Request ID.

# \- Response ID.

# \- Payload.

# \- Error information.

# \- Connection state.

# 

# Implement:

# \- Handshake.

# \- Validation.

# \- Timeouts.

# \- Heartbeats.

# \- Reconnection.

# \- Graceful shutdown.

# \- Version compatibility.

# \- Error reporting.

# 

# Use a transport abstraction.

# 

# The core must not depend directly on Windows Named Pipe implementation details.

# 

# Do not expose an unauthenticated network listener.

# 

# Do not block After Effects callbacks while waiting for the standalone application.

# 

# Do not perform AE API calls from arbitrary background threads.

# 

# Keep communication and AE API execution responsibilities separate.

# 

# \---

# 

# \## 9. Synchronization

# 

# Implement synchronization deliberately.

# 

# Handle:

# \- Layer creation.

# \- Layer deletion.

# \- Layer renaming.

# \- Parenting changes.

# \- Transform changes.

# \- Camera changes.

# \- Composition changes.

# \- Project changes.

# \- AE closing.

# \- AE restarting.

# \- SpatialAe reconnecting.

# 

# Avoid unnecessary full-scene refreshes.

# 

# Use stable IDs and versioning where possible.

# 

# Prevent synchronization loops.

# 

# Detect stale references.

# 

# Define conflict behavior.

# 

# Never overwrite an external AE change without a deliberate conflict policy.

# 

# \---

# 

# \## 10. Animation System

# 

# Animation support must be part of the core architecture from the beginning.

# 

# Represent:

# \- Keyframe time.

# \- Keyframe value.

# \- Interpolation.

# \- Temporal easing.

# \- Spatial interpolation.

# \- Hold keyframes.

# \- Separated dimensions.

# \- Animation sampling.

# \- Expression state.

# 

# Do not claim arbitrary expression evaluation unless an actual implementation exists.

# 

# Do not flatten complex AE animation into simple linear keyframes without explicit user consent.

# 

# Preview-before-commit is mandatory for:

# \- Camera recordings.

# \- Animation presets.

# \- Spline animations.

# \- Complex transformations.

# 

# A preview must not modify the real AE project.

# 

# \---

# 

# \## 11. Camera System

# 

# The camera system is a major product feature.

# 

# Support:

# \- Free camera.

# \- Orbit camera.

# \- Advanced camera.

# \- Camera targets.

# \- Look-at controls.

# \- Multiple cameras.

# \- Camera bookmarks.

# \- Camera switching.

# \- Camera visualization.

# \- Camera recording.

# 

# Distinguish clearly between:

# \- Viewport navigation camera.

# \- SpatialAe camera rig.

# \- Actual After Effects camera.

# 

# Moving around the viewport must not accidentally animate or modify an AE camera.

# 

# \### AE camera matching

# 

# Account for:

# \- Composition dimensions.

# \- Pixel aspect ratio.

# \- Zoom.

# \- Field of view conversion.

# \- One-node cameras.

# \- Two-node cameras.

# \- Point of interest.

# \- Orientation.

# \- Rotation order.

# \- Parent transforms.

# 

# Verify against reference compositions in After Effects.

# 

# Do not rely only on visual approximation.

# 

# \---

# 

# \## 12. Viewport Architecture

# 

# Qt Quick 3D is the selected rendering framework.

# 

# Prefer its supported APIs.

# 

# Use custom C++ implementations when needed for editor-specific functionality.

# 

# The viewport should support:

# \- Perspective view.

# \- Orthographic views.

# \- Grid.

# \- Axes.

# \- Object selection.

# \- Multi-selection.

# \- Transform gizmos.

# \- Parent-child visualization.

# \- Camera visualization.

# \- Orbit.

# \- Pan.

# \- Zoom.

# \- Focus selection.

# \- Frame all.

# \- View presets.

# \- Spline editing.

# \- Custom overlays.

# 

# Keep rendering, interaction, and scene state separate.

# 

# Do not place important scene logic directly inside QML.

# 

# Do not prematurely implement a custom rendering engine.

# 

# If Qt Quick 3D has a proven limitation:

# 1\. Document the limitation.

# 2\. Identify the affected features.

# 3\. Test possible workarounds.

# 4\. Present alternatives.

# 5\. Ask for approval before changing the rendering architecture.

# 

# \---

# 

# \## 13. UI and UX

# 

# The interface should feel like a professional creative application.

# 

# Visual direction:

# \- Modern.

# \- Clean.

# \- Dark theme initially.

# \- Minimal visual clutter.

# \- Smooth transitions.

# \- Consistent spacing.

# \- Clear typography.

# \- Strong hierarchy.

# \- Responsive panels.

# \- Polished controls.

# 

# The layout should include:

# \- Toolbar.

# \- Scene hierarchy.

# \- Viewport.

# \- Inspector.

# \- Timeline.

# \- Status bar.

# \- Connection state.

# 

# Avoid excessive borders and unnecessary decoration.

# 

# Animations must feel responsive and purposeful.

# 

# Do not sacrifice usability for visual effects.

# 

# Use reusable QML components.

# 

# Keep design tokens centralized.

# 

# \---

# 

# \## 14. Performance

# 

# Profile before optimizing.

# 

# Use GPU rendering for the viewport through Qt's graphics infrastructure.

# 

# Keep most scene management, transform calculations, hierarchy operations, and keyframe logic on the CPU unless profiling identifies a bottleneck.

# 

# Avoid:

# \- Unnecessary allocations.

# \- Repeated full-scene rebuilds.

# \- Expensive work on the UI thread.

# \- Unnecessary QML-to-C++ calls.

# \- Repeated IPC requests.

# \- Blocking operations during interaction.

# 

# The application must remain responsive during:

# \- Viewport navigation.

# \- Transform manipulation.

# \- Selection.

# \- Timeline scrubbing.

# \- Scene synchronization.

# 

# Test realistic scene sizes.

# 

# Do not invent performance claims without benchmarks.

# 

# \---

# 

# \## 15. Undo and Redo

# 

# Keep local SpatialAe history separate from After Effects history.

# 

# A committed AE operation should be undoable in After Effects wherever the API permits.

# 

# Use meaningful transactions.

# 

# Do not report an AE operation as undoable unless it actually is.

# 

# If an operation requires multiple AE actions and cannot be grouped into a single undo step, document that limitation.

# 

# Local preview operations must never modify the real project.

# 

# \---

# 

# \## 16. Security and Stability

# 

# Validate all IPC messages.

# 

# Validate all data received from After Effects.

# 

# Use safe resource ownership and disposal.

# 

# Avoid dangling references.

# 

# Handle:

# \- AE shutdown.

# \- Application shutdown.

# \- IPC disconnection.

# \- Invalid project state.

# \- Missing layers.

# \- Invalid handles.

# \- Unsupported API versions.

# \- Plugin load failures.

# \- Failed writes.

# 

# Do not allow an integration failure to corrupt the local scene.

# 

# Use logging that can help diagnose real user problems.

# 

# Never silently swallow critical errors.

# 

# \---

# 

# \## 17. Testing Requirements

# 

# Write tests for core logic.

# 

# \### Unit tests

# \- SceneData.

# \- Parenting.

# \- Matrix conversions.

# \- Camera math.

# \- Animation sampling.

# \- Serialization.

# \- Protocol validation.

# \- Undo behavior.

# 

# \### Integration tests

# \- AEGP loading.

# \- IPC connection.

# \- Project reading.

# \- Layer reading.

# \- Transform writing.

# \- Keyframe writing.

# \- Synchronization.

# \- Reconnection.

# 

# \### Manual validation

# Test with real After Effects projects.

# 

# Include:

# \- One-node cameras.

# \- Two-node cameras.

# \- Parent chains.

# \- 3D layers.

# \- Lights.

# \- Separated dimensions.

# \- Existing keyframes.

# \- Expressions.

# \- Different frame rates.

# \- Different composition dimensions.

# 

# Do not mark a feature complete because it compiles.

# 

# \---

# 

# \## 18. Development Workflow

# 

# Before every task:

# 

# 1\. Inspect the repository.

# 2\. Read relevant documentation.

# 3\. Identify existing implementations.

# 4\. Explain the intended changes.

# 5\. Identify potential architectural risks.

# 

# During implementation:

# 

# 1\. Work in small steps.

# 2\. Keep changes focused.

# 3\. Build frequently.

# 4\. Run relevant tests.

# 5\. Fix regressions immediately.

# 6\. Update documentation.

# 

# After implementation:

# 

# 1\. Report changed files.

# 2\. Explain important decisions.

# 3\. Report build status.

# 4\. Report tests performed.

# 5\. List limitations.

# 6\. Confirm acceptance criteria.

# 

# Do not move to the next major stage if the current stage is broken.

# 

# Do not replace working code with a completely new implementation without a clear reason.

# 

# Do not add unnecessary dependencies.

# 

# Do not add placeholder features and call them complete.

# 

# Do not make major architecture changes without approval.

# 

# \---

# 

# \## 19. Milestones

# 

# Track these milestones.

# 

# \### Milestone 1: Native application

# A working Qt application with a tested Qt Quick 3D viewport.

# 

# \### Milestone 2: Core engine

# A reliable SceneData model, coordinate mathematics, and animation representation.

# 

# \### Milestone 3: Real After Effects connection

# A working AEGP plugin and reliable IPC connection.

# 

# \### Milestone 4: Real scene editing

# SpatialAe can read a real AE composition and commit supported edits.

# 

# \### Milestone 5: Professional viewport

# Selection, navigation, transforms, cameras, and editor interaction work reliably.

# 

# \### Milestone 6: Camera workflow

# Camera rigs, matching, recording, preview, and commit work.

# 

# \### Milestone 7: Animation and focus tools

# Spline editing, presets, focus plane, and rack focus work.

# 

# \### Milestone 8: Production release

# Stable Windows installer, plugin installation, diagnostics, and update strategy.

# 

# \---

# 

# \## 20. Final Rules

# 

# \- Correctness before speed.

# \- Real integration before fake demonstrations.

# \- SceneData before UI complexity.

# \- Tested mathematics before camera features.

# \- Preview before commit.

# \- Native AEGP first, CEP fallback.

# \- Qt Quick 3D is the selected viewport.

# \- No Electron or Three.js architecture.

# \- No undocumented assumptions about Adobe's SDK.

# \- No destructive project modifications without validation.

# \- No claiming unfinished features are complete.

# 

# SpatialAe must become a reliable professional tool for After Effects editors.

# 

# Every architectural decision should serve that goal.

