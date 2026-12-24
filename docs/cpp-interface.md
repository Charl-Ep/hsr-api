# C++ interface

HksrApi uses a Windows x64 C++ DLL interface. Consumers use C++17+, compatible MSVC tools, default structure packing, exceptions and the shared CRT.

## Package contract

```cmake
find_package(HksrApi 4.8.1 CONFIG REQUIRED COMPONENTS abi6)
target_link_libraries(MyMod PRIVATE Hksr::Api)
```

Build with headers and import libraries from the same package. The imported target includes generated `hksr/CppAbi.hpp`, which checks architecture, CRT and STL iterator settings.

| SDK package | Consumer |
|---|---|
| Release | `/MD`, `_ITERATOR_DEBUG_LEVEL=0` |
| Debug | `/MDd`, `_ITERATOR_DEBUG_LEVEL=2` |

RelWithDebInfo and MinSizeRel can use a Release package. Use separate install directories for CRT variants. Non-CMake consumers must include the generated contract and link the matching import library explicitly.

## Ownership

STL values and callbacks cross the DLL boundary under this toolchain contract. Returned references are borrowed unless documented otherwise. Retain game objects explicitly when keeping them across managed calls.

Copyable call handles such as `EntityAccess`, `AnimationControl` and `MeshAccess` share immutable SDK binding storage managed by the DLL. `ActorControl::BindMono` replaces only that handle's bindings.

Resource owners and sessions require explicit cleanup on the official thread. Keep owners, callbacks and their modules alive until cleanup finishes. DLL hot-unloading is unsupported.

## Versioning

SDK versions use `game-major.game-minor.sdk-revision`. The current SDK is 4.8.1 for game 4.8.0.

The SDK uses namespace `hksr::api`. Interface generation 6 is identified by the CMake component `abi6`. Revisions within a generation preserve public value layouts, signatures and ownership; moving across generations requires rebuilding consumers.

Development builds are distinguished via `HKSR_VERSION_PRERELEASE` and `HKSR_BUILD_ID` in DLL version resources, `sdk-package.json`, `CppAbi.hpp`, and reciprocal build-ID matching between `HksrApi` and `HksrApiNative`.

Ordinary clients obtain capabilities from `PresentationContext`. Explicit binding tables, method-table constructors and `Hksr::NativeSupport` require the exact SDK package used at runtime and stay outside the capability-level replacement contract.

### Migration to generation 6

Consumers upgrading from ABI 5 must rebuild against `abi6`:

- `ArtAssembly` adds independent model/material/avatar assembly alongside `SegmentContact` updates.
- `EntityCreationSession` and `OfficialCatalog` add official monster creation and rank catalog metadata.
- `RuntimeHost` adds engine frame callbacks (`WorldFrames`); `unity` adds `PlayerLoop`, `CameraAccess`, and `RenderTargets`; `rendering` adds `GraphicsOverrides`.
- Packages include `api-manifest.json` for `Hksr.ModHost` compatibility and update discovery.

## Consumer checks

Build the independent installed-package consumer:

```powershell
cmake -S tests/package -B out/package-test -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/sdk"
cmake --build out/package-test
out/package-test/consumer.exe
```

Negative compile options are `HKSR_TEST_CRT=MultiThreaded`, `HKSR_TEST_CRT=MultiThreadedDebugDLL` against Release, and `HKSR_TEST_ITERATOR_LEVEL=1`.

## Binary consumer checks

Packages built with testing enabled include a compiled consumer and runners in `checks/abi6`. Preserve the released consumer DLL. Test upgrades within the same generation using the new package's runner and SDK with the unchanged consumer:

```powershell
$env:PATH = "C:/new-sdk/bin;$env:PATH"
& C:/new-sdk/checks/abi6/AbiCapabilitiesTests.exe C:/baseline-sdk/checks/abi6/AbiConsumer.dll
& C:/new-sdk/checks/abi6/AbiLoadTests.exe C:/baseline-sdk/checks/abi6/AbiConsumer.dll C:/new-sdk/bin/Hksr.Api.dll
```

The capability runner supplies synthetic bindings and checks copied handles, model/resource reads, factory lifetime and independent session cleanup. The loader checks symbol compatibility. Game integration is tested separately.
